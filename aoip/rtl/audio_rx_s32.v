// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// SD16 port: Rieger Gergő
// Audio packets from the network, into the output rings. In place of the receive half of ../../base/sd16/rtl/audio/audio.v.
//
// A packet is ours if it is UDP to our address and port 14336 + flow, or to port 4321 of the multicast group of a flow, and its
// first byte is 0x02. Its samples wait in `sb` until the CRC of the frame has been checked. Then each output that plays from
// this flow takes its slot out of it. So several outputs may play the same slot, and nobody needs to know how many samples a packet
// has: 64 at most are used.
//
// Time: the packet says the second and the sample in it of its first sample. Its second is compared with the one that net_time.v has: the
// same, one more or one less, and its sample number is the start of our second, plus or minus a second, plus that sample. No
// multiplication, so any rate will do. Every other second is another time (its sender follows another clock), and so is a first sample
// more than 255 ago or 16 ahead. Every sample that is still to be played goes to its place in the ring, whatever the order of arrival.
// Never one that is 256 or more ahead of the output: its place is still taken.
//
// What is still to be played is judged for each sample when it is written, not for the packet when it ends: meanwhile the outputs may have
// gone on, or jumped to another latency. The date that they play is known here 0.1 us after it changes, a write follows its check within
// 0.05 us, and the first place is read 8 us after the change. So no place is ever written while it is read or emptied (output_ring.v).
//
// The copy goes date by date, all 16 outputs for one date before the next one, a cycle each: 10.2 us for 64 dates. The next packet
// begins to overwrite `sb` 5.9 us after the end of this one, but no faster than a date in 0.24 us, and the copy, a date in 0.16 us, stays
// ahead of it. The shortest frame that can follow ends after 6.7 us: it waits, with what the copy will need of it kept apart. One
// place is enough: what is so short has a few samples only, and its own copy is over long before the packet after it ends.
//
// The packet, bytes counted as in rx_filter.v:
//
//   42      02
//   43..46  second of the network clock, high byte first
//   47..50  sample in that second, of the first sample in the packet
//   51..    samples, 24 bits each, high byte first: first all channels of the first date, then all channels of the second one, ...
//           ch1 d0 | ch2 d0 | ... | chN d0 | ch1 d1 | ch2 d1 | ...
//
// N, the channels in a packet, is not in it: the flow was asked for with N, so `flows` knows. The dates in it follow from the UDP length.
//
// The way through the file: 1. collect the samples in `sb` and find the flow, 2. work out the date of the first sample in ours, 3. at the end of the frame decide,
// 4. copy each sample to the outputs that want it. 2 runs all the time, so its result is simply there when the frame ends.
//
// Another FPGA:
//  - Plain logic but for `sb`, a block RAM with one clock, one write and one read port, and four small LUT RAMs that are read without a clock.
//  - It counts on `clk` = 100 MHz with 100 Mbit/s: 24 cycles from sample to sample on the wire, so 24 x N for a date; 16 for the copy of a date, one per
//    output. The copy is always faster than the next packet, even at N = 1: all that is said above about `sb` and the one place that waits rests on it. With more than
//    20 outputs, or another clock, that is no longer sure. Then give `sb` a second half and change over with each packet (one block RAM more), and work the times out again.
//  - More outputs: widen `o`, `outs`, `wa` and `we`; the end of the round is the constant 15 below. More flows: `flows`, `seen`, `sn`, and the 3 bits of the port.
//  - More channels in a packet than 8: `slots` has 4 bits, the slot in `outs` 3. `sb` holds 512 samples: 8 channels of 64 dates.
//  - `now`, `our_sec`, `our_first` and `lat` come from the slower clock without any synchroniser: only the toggle `now_t` has one, and they stand still for
//    a whole sample after it. That is safe as long as a sample is much longer than 3 cycles of `clk`. Tell the timing tool that these paths are no real ones.
module audio_rx (
    input clk,
    input start, input stb, input [11:0] at, input [7:0] b, input f_end, input f_ok, input [11:0] f_len,   // eth_rx.v
    input us, input group, input udp, input [15:0] port,                                                   // rx_filter.v
    input on,                            // at 0 nothing is taken, and a copy under way stops
    input [31:0] now, input now_t,       // sample number of the network, and a toggle at each change (16 MHz)
    input [31:0] our_sec, input [31:0] our_first, input [17:0] rate,    // net_time.v: the current second and its first sample number
    input [7:0] lat,                     // the outputs play the sample `now` - `lat`; it changes with `now` only
    // settings, written at 16 MHz: hal.h, aud_output() and aud_rx_flow()
    input c16, input out_we, input flow_we, input [26:0] wd,
    input [2:0] look, output [41:0] looked,      // of one flow: {samples in the last packet, port of its sender, packets}
    // output rings, bit 0 of `we` outputs 1 to 8, bit 1 outputs 9 to 16: {output, date[7:0]} <= {1, date[9:8], sample}
    output reg [1:0] we = 0, output reg [10:0] wa = 0, output reg [26:0] wq = 0,
    // toggles, one per packet: used; at least partly too late, or of another time; damaged
    output reg kept = 0, output reg late = 0, output reg bad = 0,
    output reg [7:0] spare = 0);         // of the packet used last: samples until its first one is played, 0 to 254

    (* ram_style = "distributed" *) reg [6:0] outs [0:15];       // of each output {on, flow, slot}
    (* ram_style = "distributed" *) reg [20:0] flows [0:7];      // of each flow {multicast, slots, end of the group address}
    (* ram_style = "distributed" *) reg [41:0] seen [0:7];
    reg [23:0] sb [0:511];               // block RAM
`ifdef SIM
    integer i;
    initial begin
        for (i = 0; i < 8; i = i + 1) begin flows[i] = 0; seen[i] = 0; end
        for (i = 0; i < 16; i = i + 1) outs[i] = 0;
        for (i = 0; i < 512; i = i + 1) sb[i] = 0;
    end
`endif
    always @(posedge c16) begin
        if (out_we) outs[wd[11:8]] <= {wd[7:4], wd[2:0]};
        if (flow_we) flows[wd[26:24]] <= wd[20:0];
    end

    // Step 1 of 4.
    // ---------------------------------------------------------------- the packet as it comes
    reg [15:0] from = 0, gr = 0; reg g239 = 0;           // port of the sender; end of the group address, its start right
    reg [31:0] sec = 0, smp = 0;         // its time
    reg [16:0] stop = 0;                 // rank of the first byte after the samples, as UDP has it
    reg [9:0] nw = 0;                    // samples stored
    reg [1:0] three = 0; reg [15:0] w = 0;
    reg sw = 0; reg [8:0] swa = 0; reg [23:0] swd = 0;
    // Which flow: looked for from byte 42 on, long before the samples.
    reg [3:0] sn = 4'd8; reg [2:0] fi = 0; reg fv = 0; reg [20:0] fq = 0;
    reg uni = 0, mul = 0;
    reg known = 0; reg [2:0] flow = 0; reg [3:0] slots = 0;
    always @(posedge clk) begin
        sw <= 0;
        if (stb) case (at)
            12'd30: g239 <= b == 8'd239;
            12'd31: if (b != 8'd255) g239 <= 0;
            12'd32, 12'd33: gr <= {gr[7:0], b};
            12'd34, 12'd35: from <= {from[7:0], b};
            12'd38, 12'd39: stop <= {1'b0, stop[7:0], b};
            12'd40: stop <= stop + 17'd34;
            12'd42: if (udp && b == 8'h02 && on) sn <= 0;
            12'd43, 12'd44, 12'd45, 12'd46: sec <= {sec[23:0], b};
            12'd47, 12'd48, 12'd49, 12'd50: smp <= {smp[23:0], b};
            default: ;
        endcase
        if (!sn[3]) sn <= sn + 1'b1;
        fv <= !sn[3]; fi <= sn[2:0]; fq <= flows[sn[2:0]];
        uni <= us && port[15:3] == 13'd1792; mul <= group && g239 && port == 16'd4321;
        if (fv && fq[19:16] != 0 && (fq[20] ? mul && gr == fq[15:0] : uni && port[2:0] == fi)) begin
            known <= 1; flow <= fi; slots <= fq[19:16];
        end

        if (stb && at >= 12'd51 && {5'd0, at} < stop && known && !nw[9]) begin
            w <= {w[7:0], b};
            if (three == 2'd2) begin three <= 0; sw <= 1; swa <= nw[8:0]; swd <= {w, b}; nw <= nw + 1'b1; end
            else three <= three + 1'b1;
        end
        if (start) begin known <= 0; nw <= 0; three <= 0; end
    end

    // Step 2 of 4. In words: seconds apart = its second - ours; that may be -1, 0 or 1, since both are near a change of second at times. Then
    //   date of its first sample = first sample of OUR second + (-1, 0 or 1) x rate + its sample number,
    //   age = that date - now: negative is the normal case, the sample was taken a moment ago.
    // Everything is modulo 2^32, so the wrap of the sample numbers needs no thought.
    // ---------------------------------------------------------------- its time against ours
    // Worked out anew in every cycle, in steps that all carry the same sample of ours. The last byte of the time comes 56 cycles or more
    // before the end of the frame.
    reg [2:0] nt = 0;
    reg [31:0] nowc = 0, secc = 0, firstc = 0; reg [7:0] latc = 0;       // our time, of one sample
    reg [9:0] play = 0;                  // the date played now
    reg [31:0] ds = 0, back = 0, sum = 0;                // seconds between; start of our second - now; the same + sample
    reg [9:0] low = 0, low1 = 0;                         // start of our second + sample
    reg same = 0, after = 0, before = 0, near = 0, near1 = 0;
    wire [31:0] shift = after ? {14'd0, rate} : before ? ~{14'd0, rate} : 32'd0;    // a second, `before` completes the negative one
    reg [31:0] age = 0, age255 = 0;      // first sample - now; the same + 255
    reg [9:0] date = 0;                  // number of the first sample
    reg in_time = 0; reg [9:0] rel = 0;  // first sample - sample played now
    always @(posedge clk) begin
        nt <= {nt[1:0], now_t};
        if (nt[2] != nt[1]) begin nowc <= now; secc <= our_sec; firstc <= our_first; latc <= lat; end     // these stand still at that moment
        play <= nowc[9:0] - {2'b00, latc};
        ds <= sec - secc; back <= firstc - nowc; low <= firstc[9:0] + smp[9:0];
        same <= ds == 0; after <= ds == 32'd1; before <= &ds; sum <= back + smp; low1 <= low;
        near <= same | after | before; age <= sum + shift + before; date <= low1 + shift[9:0] + before;
        near1 <= near; age255 <= age + 32'd255;
        in_time <= near1 && age255[31:9] == 0 && (!age255[8] || age255[7:4] == 0);
        rel <= age[9:0] + {2'b00, latc};
    end

    // Step 3 of 4. `late` counts packets of which at least the first sample came too late to be played, or that follow another clock.
    // ---------------------------------------------------------------- its end: is it good, and of our time?
    reg e1 = 0, whole = 0;
    // What the copy needs of it, until the copy before is over and the next packet has come in
    reg waits = 0; reg [2:0] wflow = 0; reg [3:0] wslots = 0; reg [9:0] wnw = 0, wdate = 0;
    reg run = 0, r1 = 0;                 // the copy, and its last step on its way
    wire load = waits && !run && !r1;
    wire good = e1 && f_ok && whole && nw != 0;           // f_ok stays until the next end
    assign looked = seen[look];
    always @(posedge clk) begin
        if (load) waits <= 0;
        e1 <= f_end && known && on; whole <= {5'd0, f_len} >= stop + 17'd4;
        if (e1 && !f_ok) bad <= ~bad;
        if (good && (!in_time || rel[9] || rel == 0)) late <= ~late;
        if (good && in_time) begin
            kept <= ~kept; waits <= 1;
            spare <= rel[9] ? 8'd0 : rel[8] || rel[7:0] == 8'hFF ? 8'd254 : rel[7:0];
            seen[flow] <= {nw, from, seen[flow][15:0] + 16'd1};
            wflow <= flow; wslots <= slots; wnw <= nw; wdate <= date;
        end
        if (!on) waits <= 0;
    end

    // Step 4 of 4. Three nested counters: `d` the date, `o` the output, `base` where the samples of this date begin in `sb`. For each output:
    // does it play from this flow, and which slot? Then its sample is sb[base + slot]. It is a pipeline of 4 stages, one output a cycle.
    // ---------------------------------------------------------------- copy
    reg [2:0] cflow = 0; reg [3:0] cslots = 0; reg [9:0] cnw = 0;
    reg [3:0] o = 0;                     // output
    reg [9:0] base = 0, base1 = 0; reg more = 0;          // first sample of this date in `sb`, of the next one; there is a next one
    reg [9:0] d = 0; reg [5:0] k = 0;    // date; dates left
    wire [9:0] ahead = d - play;
    // One cycle later each: the setting of the output, the place of its sample, the sample
    reg [6:0] m = 0; reg [3:0] o1 = 0, o2 = 0, o3 = 0; reg [9:0] b1 = 0, d1 = 0, d2 = 0, d3 = 0, idx = 0;
    reg due = 0, mine = 0, v3 = 0; reg [23:0] sbq = 0;
    always @(posedge clk) begin if (sw) sb[swa] <= swd; sbq <= sb[idx[8:0]]; end
    always @(posedge clk) begin
        base1 <= base + {6'd0, cslots}; more <= base1 < cnw && k != 0;       // right long before the 12th output
        if (run) o <= o + 1'b1;
        if (run && o == 4'd15) begin o <= 0; base <= base1; d <= d + 1'b1; k <= k - 1'b1; run <= more; end
        if (load) begin
            cflow <= wflow; cslots <= wslots; cnw <= wnw; d <= wdate;
            o <= 0; base <= 0; k <= 6'd63; run <= 1;
        end
        if (!on) run <= 0;
        // 1 to 255 samples ahead of the one being played. The rest is too late, or its place in the ring is still taken.
        // S32 has 16 outputs; one output per cycle of `clk` copies a date in 16 cycles, less than the 24 cycles
        // of the smallest packet sample at 100 Mbit/s.
        r1 <= run; m <= outs[o]; o1 <= o; b1 <= base; d1 <= d; due <= ahead[9:8] == 0 && ahead[7:0] != 0;
        mine <= r1 && due && m[6] && m[5:3] == cflow && {1'b0, m[2:0]} < cslots; idx <= b1 + {7'd0, m[2:0]}; o2 <= o1; d2 <= d1;
        v3 <= mine && idx < cnw; o3 <= o2; d3 <= d2;
        we <= v3 && on ? (o3[3] ? 2'b10 : 2'b01) : 2'b00; wa <= {o3[2:0], d3[7:0]}; wq <= {1'b1, d3[9:8], sbq};
    end
endmodule
