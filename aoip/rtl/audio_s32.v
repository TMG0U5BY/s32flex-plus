// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// SD16 port: Rieger Gergő
// Audio path, entirely in hardware: the processor only sets it up. Registers and packet format: docs/interfaces.md, fw/hal.h.
//
//   converters -> level.v -> input_ring.v -> audio_tx.v -> network
//   network -> audio_rx_s32.v -> output rings -> level_s32.v -> converters
//
// In place of ../../base/sd16/rtl/audio/audio.v, from which the sequence of a sample and the use of level.v and meter.v are. The network
// side of both directions has files of its own here, no float numbers exist, and the settings of 8 flows each way are in RAM.
//
// S32 audio clone: 32 inputs (AD_DATA0..3) and 16 outputs (DA_DATA0..1), no AES3 outputs. Output rings: 16 outputs x 256 dates
// (block RAM, 27 bits: the sample, bits 9:8 of its date, 1 = filled). The place says the date modulo 256, the two bits that it is
// the right lap. A place is emptied once played. What never came or came too late is replaced by the previous output fading to
// zero, and what comes after it fades in (level_s32.v). Outputs 1 to 8 (jb) and 9 to 16 (jb9) have a ring each.
//
// Switch (AUD_CTL). Closing it silences the outputs at once, by the same fade, whatever the rings hold. Before it opens again
// they are emptied, 0.24 ms at 48 kHz and 1.5 ms at 96: nothing from before the lock, or from before a jump of the time, is ever
// heard. The first packet leaves once the input ring holds 16 samples with their new numbers. The outputs have no other mute
// than this one and the level: the converters are muted by the original controller too.
//
// Nothing here knows the sample rate but net_time.v. A sample lasts 166 cycles at 96 kHz, and its sequence takes 112.
//
// Written for XST (Spartan-3A): no write with a variable index into a vector, memories after the block RAM templates.
//
// Another FPGA, or another box:
//  - This file has no part of a maker. What it needs from outside: `tick` once a sample with the sample counter `st`, the inputs in `adc` standing still while `busy`,
//    a place that takes `dac` at each tick, the bytes of eth_rx.v, and a processor or a bus that writes the registers.
//  - Two clocks: `c16`, the slow one, does everything per sample; `clk`, 100 MHz, everything per byte. They may be unrelated.
//  - The sequence of a sample is the budget of the slow clock: 2 cycles for each of the 32 inputs, 1 for each of the 16 outputs, 1 more to empty
//    its place, and a few to rest: 112 of the 166 that a sample lasts at 96 kHz with 16 MHz. The numbers are in `ph` and p_in, p_read, p_clr.
//  - The three modules around the memories (input_ring.v, output_ring.v) are where a move to another FPGA really has to be thought about. Read their notes first.
module audio (
    input c16,                           // 16 MHz
    input tick, input [31:0] st,         // one sample; local counter
    input [17:0] rate,                   // samples in a second; changes only while the switch is closed
    input reg_we, input reg_re, input [4:0] reg_a, input [31:0] reg_wd, output reg [31:0] reg_rd = 0,
    input [767:0] adc, output reg [383:0] dac = 0,       // converters: 24 signed bits a channel; 32 inputs, 16 outputs
    output reg [95:0] aes = 0, output reg [1:0] aes_rate = 2'd1,         // S32 has no AES3 outputs: kept at 0
    output busy,                         // the inputs are being read: adc must not change
    input trims,                         // preamps released: the inputs follow their digital trim
    // network, 100 MHz: eth_rx.v, rx_filter.v; transmitter of the processor and RMII outputs
    input clk,
    input rx_start, input rx_stb, input [11:0] rx_at, input [7:0] rx_b, input rx_end, input rx_ok, input [11:0] rx_len,
    input rx_us, input rx_group, input rx_udp, input [15:0] rx_port,
    input tx_en, input txq_idle, output tx_hold, output txen, output [1:0] txd);

    // ---------------------------------------------------------------- registers
    localparam CTL = 5'd0, OFF = 5'd1, LATENCY = 5'd2, SEC_POS = 5'd3, SEC = 5'd4, LOOK = 5'd5, OUTPUT = 5'd6, RX_FLOW = 5'd7,
               TX_FLOW = 5'd8, TX_SLOT = 5'd9, TX_HEAD = 5'd10, LEVEL = 5'd27, AES_RATE = 5'd28, PEAK_SEL = 5'd29;
    reg [1:0] ctl = 0;                   // {send, receive}
    reg [31:0] off = 0; reg [7:0] lat = 8'd96; reg [2:0] look = 0; reg looks = 0; reg peak_bank = 0;
    always @(posedge c16) begin
        looks <= reg_we && reg_a == LOOK;
        if (reg_we) case (reg_a)
            CTL: ctl <= reg_wd[1:0];
            OFF: off <= reg_wd;
            LATENCY: lat <= reg_wd[7:0];
            LOOK: look <= reg_wd[2:0];
            AES_RATE: aes_rate <= reg_wd[1:0];
            PEAK_SEL: peak_bank <= reg_wd[1];
            default: ;
        endcase
    end

    // ---------------------------------------------------------------- the sequence of a sample
    // S32: 64 steps for the 32 inputs (one channel every 2 cycles), 16 to read the outputs from their rings,
    // 16 to empty the places just played, then rest. This fits 96 kHz at 16 MHz.
    localparam [7:0] STORE = 8'd104, REST = 8'd112;
    reg t1 = 0;                          // the cycle after the tick: `st` has its new value
    reg [31:0] now = 0; reg now_t = 0;   // sample number of the network
    reg [7:0] ph = REST;                 // REST: rest
    wire p_in = ph < 8'd64, p_read = ph >= 8'd64 && ph < 8'd80, p_clr = ph >= 8'd80 && ph < 8'd96, rest = ph >= REST;
    wire [3:0] o = (p_read || p_clr) ? ph[3:0] : 4'd0;   // output of this step
    // The latency in use: taken over with `now` only, so that the date played stands still from one tick to the next. The receiver relies on it.
    reg [7:0] lat_now = 8'd96;
    wire [9:0] play = now[9:0] - {2'b00, lat_now};
    assign busy = p_in;
    always @(posedge c16) begin
        t1 <= tick;
        if (t1) begin now <= st + off; lat_now <= lat; now_t <= ~now_t; ph <= 0; end
        else if (!rest) ph <= ph + 1'b1;
    end

    // Opening: 2,048 places emptied, then `rx_on`. 16 samples stored since the pair of net_time.v has caught up, then `tx_on`: what
    // a packet says of its first sample was noted up to 15 samples before it leaves.
    wire timed;                          // the pair has caught up; right from step 5 of a sample on
    reg open = 0;                        // a sample has begun since the switch opened, so `now` has the AUD_OFF of today
    reg [11:0] wiped = 0; reg [4:0] stored = 0;
    wire rx_on = wiped[11], tx_on = stored[4];
    always @(posedge c16) begin
        if (!ctl[0]) wiped <= 0; else if (rest && !t1 && !rx_on) wiped <= wiped + 1'b1;
        if (ctl == 0) open <= 0; else if (t1) open <= 1;
        if (!ctl[1] || (ph == STORE && !timed)) stored <= 0; else if (t1 && !tx_on) stored <= stored + 1'b1;
    end
    reg [1:0] rx_s = 0, tx_s = 0;        // for 100 MHz
    always @(posedge clk) begin rx_s <= {rx_s[0], rx_on & timed}; tx_s <= {tx_s[0], tx_on}; end

    // ---------------------------------------------------------------- reception, output rings
    wire [31:0] sec, first;
    wire [1:0] jwe; wire [10:0] jwa; wire [26:0] jwd;
    wire kept, late, bad; wire [7:0] spare; wire [41:0] looked;
    audio_rx rx (.clk(clk), .start(rx_start), .stb(rx_stb), .at(rx_at), .b(rx_b), .f_end(rx_end), .f_ok(rx_ok), .f_len(rx_len),
        .us(rx_us), .group(rx_group), .udp(rx_udp), .port(rx_port), .on(rx_s[1]), .now(now), .now_t(now_t),
        .our_sec(sec), .our_first(first), .rate(rate), .lat(lat_now),
        .c16(c16), .out_we(reg_we && reg_a == OUTPUT), .flow_we(reg_we && reg_a == RX_FLOW), .wd(reg_wd[26:0]),
        .look(look), .looked(looked), .we(jwe), .wa(jwa), .wq(jwd), .kept(kept), .late(late), .bad(bad), .spare(spare));
    reg [10:0] jra = 0; wire [26:0] jrd1, jrd9; reg jz = 0, jz9 = 0;
    // The place read comes out two cycles after its step (address, then read).
    reg [3:0] c1 = 0, c2 = 0; reg v1 = 0, v2 = 0;
    output_ring #(.AW(11)) jb (.clk(clk), .we(jwe[0]), .wa(jwa), .wd(jwd), .c16(c16), .rd(v1 && !c1[3]), .clr(jz), .a(jra), .q(jrd1));
    output_ring #(.AW(11)) jb9 (.clk(clk), .we(jwe[1]), .wa(jwa), .wd(jwd), .c16(c16), .rd(v1 && c1[3]), .clr(jz9), .a(jra), .q(jrd9));
    always @(posedge c16) begin
        jra <= rest ? wiped[10:0] : {o[2:0], play[7:0]};
        jz <= (p_clr && !o[3]) || (rest && !rx_on); jz9 <= (p_clr && o[3]) || (rest && !rx_on);
        c1 <= o; v1 <= p_read; c2 <= c1; v2 <= v1;
    end
    wire [26:0] jrd = c2[3] ? jrd9 : jrd1;
    wire empty = !rx_on || !jrd[26] || jrd[25:24] != play[9:8];
    // Samples since the last one that was there, counted down from 255: an output is heard until 0, then it is silent.
    (* ram_style = "distributed" *) reg [7:0] alive [0:15];
    wire [7:0] al = alive[c2];
    always @(posedge c16) if (v2) alive[c2] <= !empty ? 8'd255 : al == 0 ? 8'd0 : al - 1'b1;

    // ---------------------------------------------------------------- levels and meters, both directions
    reg [23:0] adc_c;
    always @* case (ph[5:1])             // written out: XST has made wrong logic of variable shifts of wide vectors
        5'd0: adc_c = adc[23:0];
        5'd1: adc_c = adc[47:24];
        5'd2: adc_c = adc[71:48];
        5'd3: adc_c = adc[95:72];
        5'd4: adc_c = adc[119:96];
        5'd5: adc_c = adc[143:120];
        5'd6: adc_c = adc[167:144];
        5'd7: adc_c = adc[191:168];
        5'd8: adc_c = adc[215:192];
        5'd9: adc_c = adc[239:216];
        5'd10: adc_c = adc[263:240];
        5'd11: adc_c = adc[287:264];
        5'd12: adc_c = adc[311:288];
        5'd13: adc_c = adc[335:312];
        5'd14: adc_c = adc[359:336];
        5'd15: adc_c = adc[383:360];
        5'd16: adc_c = adc[407:384];
        5'd17: adc_c = adc[431:408];
        5'd18: adc_c = adc[455:432];
        5'd19: adc_c = adc[479:456];
        5'd20: adc_c = adc[503:480];
        5'd21: adc_c = adc[527:504];
        5'd22: adc_c = adc[551:528];
        5'd23: adc_c = adc[575:552];
        5'd24: adc_c = adc[599:576];
        5'd25: adc_c = adc[623:600];
        5'd26: adc_c = adc[647:624];
        5'd27: adc_c = adc[671:648];
        5'd28: adc_c = adc[695:672];
        5'd29: adc_c = adc[719:696];
        5'd30: adc_c = adc[743:720];
        default: adc_c = adc[767:744];
    endcase
    wire qv; wire [5:0] qch; wire [23:0] qs, qm;         // 3 cycles later; channels 0..31 inputs, 32..47 outputs
    wire in_v = p_in && !ph[0];
    wire [5:0] lv_ch = v2 ? {2'b10, c2} : {1'b0, ph[5:1]};
    level lv (.c16(c16), .we(reg_we && reg_a == LEVEL), .wa(reg_wd[21:16]), .wg(reg_wd[15:0]), .trims(trims),
              .v(in_v || v2), .ch(lv_ch), .x(v2 ? jrd[23:0] : adc_c),
              .live(!empty || al != 0), .hole(empty), .qv(qv), .qch(qch), .q(qs), .qm(qm));
    wire [23:0] peak;
    wire [23:0] qabs = qm[23] ? -qm : qm;
    wire [5:0] peak_a = (peak_bank ? 6'd24 : 6'd0) + {1'b0, reg_a} - 6'd8;
    meter pk (.c16(c16), .v(qv), .ch(qch), .x(qabs), .rd(reg_re && (reg_a[4] || reg_a[3])),
              .a(peak_a), .q(peak));
    reg [383:0] dacn = 0;
    integer q;
    always @(posedge c16) begin
        if (tick) dac <= dacn;
        for (q = 0; q < 16; q = q + 1) if (qv && qch[5:4] == 2'b10 && qch[3:0] == q) dacn[24*q +: 24] <= qs;
    end

    // ---------------------------------------------------------------- transmission
    wire [16:0] smp;
    net_time nett (.c16(c16), .rate(rate), .load_start(reg_we && reg_a == SEC_POS), .load_sec(reg_we && reg_a == SEC), .wd(reg_wd),
                   .run(open), .step(t1), .now(now), .sec(sec), .first(first), .smp(smp), .ok(timed));
    // A round when the last sample of a packet has been stored; the time of its first one is noted when that is stored.
    reg go = 0; reg [4:0] rdate = 0;
    wire store = ph == STORE;
    always @(posedge c16) if (store && tx_on && now[2:0] == 3'd7) begin go <= ~go; rdate <= now[4:0]; end
    // Settings: header bytes, input of each slot, size, at 0, 48 and 56 of each flow.
    wire set_head = reg_a == TX_HEAD, set_slot = reg_a == TX_SLOT, set_flow = reg_a == TX_FLOW;
    wire [9:0] ra; wire [7:0] rh; wire [23:0] rs; wire sent;
    input_ring ring (.c16(c16), .s_we(qv && !qch[5]), .s_a({now[4:0], qch[4:0]}), .s_d(qs),
        .h_we(reg_we && (set_head || set_slot || set_flow)),
        .h_a(set_head ? {1'b0, reg_wd[16:8]} : {1'b0, reg_wd[10:8], set_slot ? {3'b110, reg_wd[7:5]} : 6'd56}),
        .h_d(set_head ? reg_wd[7:0] : set_slot ? {2'b00, reg_wd[11], reg_wd[4:0]} : {3'b000, reg_wd[4:0]}),
        .clk(clk), .ra(ra), .h(rh), .s(rs));
    audio_tx tx (.clk(clk), .en(tx_en), .on(tx_s[1]), .go(go), .date(rdate),
        .c16(c16), .note(store && now[2:0] == 0), .na(now[4:3]), .when_({sec, smp}),
        .ra(ra), .h(rh), .s(rs), .idle(txq_idle), .hold(tx_hold), .txen(txen), .txd(txd), .sent(sent));

    // ---------------------------------------------------------------- counters, and what the processor reads
    // Packets are at least 6 us apart, a toggle each: counted here, no number crosses the clocks.
    reg [2:0] ks = 0, ls = 0, bs = 0, ss = 0;
    wire k_new = ks[2] != ks[1];
    reg [15:0] n_kept = 0, n_late = 0, n_bad = 0, n_sent = 0, n_gap = 0;
    reg [7:0] least = 8'd255; reg [41:0] look_q = 0;
    always @(posedge c16) begin
        ks <= {ks[1:0], kept}; ls <= {ls[1:0], late}; bs <= {bs[1:0], bad}; ss <= {ss[1:0], sent};
        if (k_new) n_kept <= n_kept + 1'b1;
        if (ls[2] != ls[1]) n_late <= n_late + 1'b1;
        if (bs[2] != bs[1]) n_bad <= n_bad + 1'b1;
        if (ss[2] != ss[1]) n_sent <= n_sent + 1'b1;
        if (v2 && !empty && al != 0 && al != 8'd255) n_gap <= n_gap + 1'b1;      // it plays again after a hole
        if (reg_re && reg_a == SEC_POS) least <= k_new ? spare : 8'd255;
        else if (k_new && spare < least) least <= spare;
        if (k_new || looks) look_q <= looked;            // taken when it stands still
        // Hold the value until the next read: the S32 SPI bridge takes several
        // cycles to fetch reg_rd, after the meter has already cleared its peak.
        if (reg_re) reg_rd <= reg_a[4] || reg_a[3] ? {8'd0, peak} : reg_a[2] ? (reg_a[0] ? {22'd0, look_q[41:32]} : look_q[31:0]) : reg_a[1:0] == 2'd3 ? {8'd0, least, n_late}
                : reg_a[1] ? {16'd0, n_gap} : reg_a[0] ? {16'd0, n_bad} : {n_kept, n_sent};
    end
`ifdef SIM
    integer i;
    initial begin for (i = 0; i < 16; i = i + 1) alive[i] = 0; end
`endif
endmodule
