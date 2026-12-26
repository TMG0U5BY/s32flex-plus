// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// SD16 port: Rieger Gergő
// Queue of received frames for the processor: at most 2^LG, one after the other in a ring of 2^AW words of 32 bits, so that a
// frame only takes the room it needs. In place of ../../base/sd16/rtl/eth/eth_rxq.v, whose ring this is: the frames come from
// eth_rx.v and rx_filter.v, they may have full length, and the time stamp is that of the START of the frame with a
// fraction of a sample: what PTPv1 needs, where SoundGrid was content with the sample of the end.
//
// The frame is stored from its Ethernet header on, without FCS, first byte in the least significant byte. It is shown once it
// is complete and its CRC right: until then nothing but `wcur` has moved. A wanted frame that finds 2^LG waiting, no room in the ring,
// or is longer than 1,514 bytes is lost and counted. A frame of low priority (`low`) is lost as soon as half of the places or
// of the ring is taken, itself included: a storm of broadcasts leaves the other half to the clock and to the controller. The last quarter
// of the places and the last eighth of the ring are for messages of the clock (`clock`) alone: whoever sends questions to our address faster
// than the processor answers them would otherwise shut them out, and a follower would lose its leader.
//
// Processor side (cclk): `avail`, `len` in bytes; `ts`, `tc`: sample counter and cycles since that sample when the start delimiter
// came; words are read through `raddr`, data on the next cycle; `pop` moves on to the next frame.
//
// Two clocks meet here. How the numbers get across, and why it is safe with ANY two clocks that are not related:
//  - counts of frames (`wp`, `rpb`) cross as Gray code, one bit changes at a time, through two flip-flops;
//  - the data in the ring is read only after its count has crossed, so it has long stood still;
//  - the instant of the SFD crosses as a toggle (`sfd`), and the time is taken on the PROCESSOR side, where the sample counter lives. That costs 2 to 3
//    cycles of `cclk` of delay, one of them uncertain: 62.5 ns at 16 MHz. This is the resolution of the network clock.
//
// Another FPGA:
//  - `mem` is a block RAM with one write port and one read port of different clocks, 32 bits wide: every FPGA has that. `lens` and `stamps` are small LUT RAMs
//    that are read without a clock (ram_style is the word of Xilinx for it). Without LUT RAM: flip-flops, about 830.
//  - A slower or a faster `cclk` works. A faster one makes the time stamps finer: `cyc` then needs more than 9 bits (from 22.5 MHz on at 44.1 kHz), here, in soc.v
//    and in hal_pos() of fw/hal.h.
//  - If the program runs on a microcontroller beside the FPGA, this is the place to cut: put its SPI or bus on `raddr`, `rdata`, `len`, `ts`, `tc` and `pop`. The
//    stamps are taken here already, so a slow bus does no harm to the clock; it only has to empty the queue in time (about 600 frames a second of control).
//  - More block RAM: AW = 11 or 12 gives 8 or 16 KB, LG = 5 gives 32 frames. Both sides follow the parameters.
module eth_rxq #(parameter LG = 4, parameter AW = 10)(
    input clk,
    input sfd, input start, input stb, input [11:0] at, input [7:0] b, input f_end, input f_ok, input [11:0] f_len,   // eth_rx.v
    input want, input low, input clock,                                                                                // rx_filter.v
    output reg [15:0] n_good = 0, output reg [15:0] n_bad = 0, output reg [15:0] n_lost = 0,
    input cclk, input [31:0] st, input [8:0] cyc,
    output avail, output [10:0] len, output [31:0] ts, output [8:0] tc,
    input [8:0] raddr, output reg [31:0] rdata = 0, input pop);

    localparam N = 1 << LG;
    function [LG:0] g2b(input [LG:0] g);     // Gray code to binary
        integer k;
        begin
            g2b[LG] = g[LG];
            for (k = LG - 1; k >= 0; k = k - 1) g2b[k] = g2b[k+1] ^ g[k];
        end
    endfunction

    reg [31:0] mem [0:(1<<AW)-1];
    (* ram_style = "distributed" *) reg [10:0] lens [0:N-1];
    (* ram_style = "distributed" *) reg [40:0] stamps [0:N-1];
`ifdef SIM
    integer q;
    initial begin
        for (q = 0; q < (1 << AW); q = q + 1) mem[q] = 0;
        for (q = 0; q < N; q = q + 1) begin lens[q] = 0; stamps[q] = 0; end
    end
`endif

    // ---------------------------------------------------------------- network side
    reg [LG:0] wp = 0, wpg = 0;          // frames stored (modulo 2N), binary and Gray
    reg [LG:0] rpb = 0, rpg = 0;         // frames read, processor side
    reg [LG:0] rg1 = 0, rg2 = 0, rpq = 0;
    wire [LG:0] used = wp - rpq;
    // Ring pointers in words, with one more bit to tell full from empty. Only the count of frames read crosses the clock
    // domains: each side works out the start of the oldest frame from `lens`. A frame of `len` bytes takes len / 4 + 1 words,
    // what was written of it, so `wcur` is the start of the next one as it stands.
    reg [AW:0] wbase = 0, wcur = 0;      // start of the frame coming in, its next word
    reg [AW:0] tail = 0;                 // start of the oldest frame not yet given back
    reg [LG:0] tp = 0; reg rel = 0; reg [8:0] relw = 0;  // frames given back; one of them on its way into `tail`
    wire [AW:0] fill = wcur - tail;
    // A word takes 32 cycles to arrive: these are up to date whenever one is stored, and at the end of the frame.
    reg nospace = 0, busy = 0, tight = 0;
    reg wp0 = 0;                         // `wbase` follows `wp` one cycle later, long before the next frame
    reg over = 0, room = 0;
    reg [23:0] wsh = 0;
    reg we = 0; reg [AW-1:0] wa = 0; reg [31:0] wd = 0;
    wire fits = f_len >= 64 && !over && room && !(low && busy) && !(tight && !clock);

    always @(posedge clk) begin
        rg1 <= rpg; rg2 <= rg1; rpq <= g2b(rg2);
        rel <= 0;
        if (tp != rpq) begin relw <= lens[tp[LG-1:0]] >> 2; rel <= 1; tp <= tp + 1'b1; end
        if (rel) tail <= tail + relw + 1'b1;
        nospace <= fill[AW]; busy <= used[LG:LG-1] != 0 || fill[AW:AW-1] != 0;
        tight <= used[LG] || &used[LG-1:LG-2] || fill[AW] || &fill[AW-1:AW-3];
        wp0 <= wp[0]; if (wp0 != wp[0]) wbase <= wcur;
        we <= 0;
        if (we) mem[wa] <= wd;
        if (start) begin over <= 0; room <= !used[LG]; wcur <= wbase; end
        if (stb) begin
            wsh <= {b, wsh[23:8]};
            if (at >= 1518) over <= 1;
            if (at[1:0] == 2'b11 && !over && room) begin
                if (nospace) over <= 1;
                else begin we <= 1; wa <= wcur[AW-1:0]; wd <= {b, wsh}; wcur <= wcur + 1'b1; end
            end
        end
        // The 4 bytes of the FCS are the last word or lie across two: the useful bytes left, 3 at most, are in a word
        // already written. Nothing to flush.
        if (f_end) begin
            if (!f_ok) n_bad <= n_bad + 1'b1;
            else if (want && fits) begin
                lens[wp[LG-1:0]] <= f_len[10:0] - 11'd4;
                wp <= wp + 1'b1; wpg <= (wp + 1'b1) ^ ((wp + 1'b1) >> 1);
                n_good <= n_good + 1'b1;
            end else if (want && f_len >= 64) n_lost <= n_lost + 1'b1;
        end
    end

    // ---------------------------------------------------------------- processor side
    reg [LG:0] wg1 = 0, wg2 = 0;
    wire [LG:0] wpc = g2b(wg2);
    reg [LG:0] wpc1 = 0;                 // frames already stamped: only these are shown
    reg [2:0] sf = 0;
    reg [40:0] stamp = 0;                // of the frame coming in; the next one starts 1.6 us after the end of this one at the
                                         // earliest, its end is here within 0.2 us
    reg [AW-1:0] rbase = 0;              // start of the frame being read
    wire [AW-1:0] ra = rbase + raddr;
    assign avail = wpc1 != rpb;
    assign len = lens[rpb[LG-1:0]];
    assign {ts, tc} = stamps[rpb[LG-1:0]];
    always @(posedge cclk) begin
        sf <= {sf[1:0], sfd};
        if (sf[2] != sf[1]) stamp <= {st, cyc};
        wg1 <= wpg; wg2 <= wg1;
        if (wpc != wpc1) begin stamps[wpc1[LG-1:0]] <= stamp; wpc1 <= wpc1 + 1'b1; end
        if (pop && avail) begin
            rpb <= rpb + 1'b1; rpg <= (rpb + 1'b1) ^ ((rpb + 1'b1) >> 1);
            rbase <= rbase + len[10:2] + 1'b1;
        end
        rdata <= mem[ra];
    end
endmodule
