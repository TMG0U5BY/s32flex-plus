// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// SD16 port: Rieger Gergő
// Audio packets to the network. In place of the transmit half of ../../base/sd16/rtl/audio/audio.v.
//
// A packet: 43 bytes written by the processor (Ethernet, IPv4 with its checksum, UDP without one, the constant 0x02), the second and
// the sample number of its first sample (4 bytes each), then for each sample time all slots, 24 bits each, all of it high byte
// first. Second and sample are the only bytes of the head that change, and the checksum of IPv4 does not cover them.
//
// Every 8 samples audio.v starts a round. The flows are looked at in turn, and those of 16 samples only every second time: a packet
// ends with a sample whose number, counted through all seconds, plus 1, is a multiple of the size. So the pace is the same at every
// rate. 44,100 is no multiple of 8 and 88,200 none of 16: there a packet may go on into the next second, and what it carries is the
// second and the sample of its first sample. They are noted when that sample comes, one note for every 8 samples and for as long as the
// samples themselves are kept: 32 of them.
//
// Rounds that come while one is under way are counted and wait, 3 at most: they are 8 samples apart, so the number of the last one tells
// which they are. Above 48 kHz two do: a round of packets of 16 samples behind a frame of the processor may last longer than 16 samples.
// There is time for all of them as long as txflow.c keeps to what docs/interfaces.md allows for the flows together at each rate.
//
// The settings of a flow lie in the block RAM of the samples (input_ring.v). Its size is read again right before its packet starts,
// the rest while it leaves: a flow that is switched off ends with its packet, and a header must not be rewritten during
// the 5 us in which it goes out (docs/interfaces.md, order of writing).
//
// The packet as it leaves, bytes after the SFD (the same as in audio_rx.v):
//
//    0..42  written by the processor for each flow (fw/txflow.c): Ethernet 14, IPv4 20, UDP 8, then 02
//   43..46  second       47..50  sample in it       both of the first sample
//   51..    slots x samples x 3 bytes             then 4 bytes FCS and 12 bytes of gap
//
// Four states: FREE waits for a round; LOOK reads the size of flow f and passes over what is not due; WAIT holds the transmitter of the processor back until its frame is
// out; SEND shifts out PRE, DATA, FCS, GAP. Then the next flow, 0 to 7.
//
// Another FPGA:
//  - Plain logic but for `notes`, 4 words of LUT RAM. The pads are in top.v, not here.
//  - The rhythm is the thing to keep: a byte lasts 8 cycles of `clk` (100 MHz, 2 bits every other cycle) and the address, the block RAM and its double read need 6 of
//    them. With RMII from a 50 MHz clock a byte lasts 4 cycles: then read one byte further ahead, or make the double read of input_ring.v unnecessary.
//  - For MII or RGMII keep the preparation of the bytes (`bnext`, `take`, `next`) and replace the last stage, `bcur` shifted out by 2 bits, `dib` counting them.
//  - The line sets the limit of channels, not the FPGA: all flows together may have 32 slots up to 48 kHz and some 20 at 96 (docs/interfaces.md, section 5).
//  - S32 has 32 inputs: `ch` has 5 bits and the address in input_ring.v 10 bits. The slot setting carries the
//    input in 6 bits: bit 5 = on, bits 4:0 = input - 1 (aud_tx_slot() in fw/hal.h).
//  - `date` and `when_` cross from the slower clock like the times in audio_rx.v: `go` is a toggle with a synchroniser, they stand still for 8 samples.
module audio_tx (
    input clk, input en,                 // 100 MHz, one cycle of two: the outputs change with `en` (eth_txq.v)
    input on,                            // no packet starts at 0; one under way ends properly
    input go, input [4:0] date,          // a round (toggle), place of its last sample in the ring; stable until the next one
    input c16, input note, input [1:0] na, input [48:0] when_,         // {second, sample in it} of the first of 8 samples, whose place
                                                                       // in the ring is 8 x na
    output reg [9:0] ra = 0, input [7:0] h, input [23:0] s,            // input_ring.v
    input idle, output reg hold = 0,     // transmitter of the processor: held back, and free
    output reg txen = 0, output reg [1:0] txd = 0,
    output reg sent = 0);                // toggles at the end of each packet

    `include "crc2b_function.v"
    localparam FREE = 0, LOOK = 1, WAIT = 2, SEND = 3;
    localparam PRE = 0, DATA = 1, FCS = 2, GAP = 3;
    localparam [5:0] HEAD = 6'd43, BODY = 6'd51;

    reg [2:0] gos = 0;
    reg [1:0] pend = 0; reg [4:0] ldate = 0;             // rounds that wait, last sample of the last one
    reg [4:0] cdate = 0;                 // last sample of the round under way
    reg [1:0] st = FREE;
    wire come = gos[2] != gos[1], begins = st == FREE && pend != 0 && on;
    reg [2:0] f = 0;                     // its current flow
    reg [2:0] w = 0;                     // time for the ring to answer
    // The packet
    reg [1:0] seg = GAP; reg [3:0] sc = 0; reg [1:0] dib = 0;          // part, byte in it, dibit in that
    reg [31:0] crc = 0;
    reg [7:0] bcur = 0, bnext = 0; reg blast = 0;
    reg size = 0; reg [3:0] slots = 0;   // 16 samples; channels
    reg [5:0] ni = 0;                    // rank of the byte being prepared, BODY from there on
    reg [1:0] ps = 0;                    // its place in the sample
    reg [23:0] scur = 0; reg last = 0;   // that sample; it is the last one
    // The sample after it, prepared: its slot, its place in time, its input
    reg [2:0] sl = 0; reg [3:0] n = 0; reg [4:0] t = 0;
    reg [3:0] pw = 0; reg son = 0; reg [4:0] ch = 0;
    wire due = h[3:0] != 0 && (!h[4] || cdate[3]);        // `h`: the size of flow f
    wire step = en && dib == 2'd3;
    // Decided in the cycle before `en`, since nothing that they look at changes in it: at once, these were the longest path of the audio.
    wire ends = dib == 2'd3 && (seg == PRE ? sc == 4'd7 : seg == DATA && !blast);
    reg next1 = 0, take1 = 0;
    always @(posedge clk) begin next1 <= ends; take1 <= ends && (ni == BODY - 1'b1 || (ni == BODY && ps == 2'd2)); end
    wire next = en && next1;             // the next byte is taken now
    wire take = en && take1;             // and the one after it starts a sample
    wire [3:0] nmax = size ? 4'd15 : 4'd7;

    (* ram_style = "distributed" *) reg [48:0] notes [0:3];
`ifdef SIM
    integer i; initial for (i = 0; i < 4; i = i + 1) notes[i] = 0;
`endif
    always @(posedge c16) if (note) notes[na] <= when_;
    wire [31:0] sec; wire [16:0] smp;
    assign {sec, smp} = notes[t[4:3]];   // of this packet: `t` stands at its first sample until byte 50 has been taken

    // A byte lasts 8 cycles. Address, block RAM and its check take 6, the byte is then ready in the seventh.
    reg [7:0] tb = 0;
    always @(posedge clk) begin
        ra <= st != SEND ? {1'b0, f, 6'd56} : ni < HEAD ? {1'b0, f, ni} : pw[3] ? {t, ch} : {1'b0, f, 3'b110, sl};
        case (ni[2:0])                   // 43 to 50
            3'd3: tb <= sec[31:24];
            3'd4: tb <= sec[23:16];
            3'd5: tb <= sec[15:8];
            3'd6: tb <= sec[7:0];
            3'd0: tb <= {7'd0, smp[16]};
            3'd1: tb <= smp[15:8];
            3'd2: tb <= smp[7:0];
            default: tb <= 8'h00;
        endcase
        bnext <= ni < HEAD ? h : ni == BODY ? scur[23:16] : tb;
        // The input of the slot, then its sample: 15 cycles of the 24 that a sample lasts.
        if (pw != 4'd15) pw <= pw + 1'b1;
        if (pw == 4'd7) {son, ch} <= h[5:0];
        if (next) begin
            if (ni != BODY) ni <= ni + 1'b1;
            if (ni == HEAD - 1'b1) pw <= 0;
            ps <= ps + 1'b1; scur <= {scur[15:0], 8'h00};
        end
        if (take) begin
            ps <= 0; scur <= son ? s : 24'h0;
            last <= sl == slots[2:0] - 3'd1 && n == nmax;
            pw <= 0;
            if (sl == slots[2:0] - 3'd1) begin sl <= 0; n <= n + 1'b1; t <= t + 1'b1; end else sl <= sl + 1'b1;
        end
        if (st == WAIT) begin
            ni <= 0; ps <= 0; sl <= 0; n <= 0; last <= 0;
            t <= cdate - {1'b0, h[4] ? 4'd15 : 4'd7};
        end
    end

    always @(posedge clk) begin
        gos <= {gos[1:0], go};
        if (en) begin
            dib <= dib + 1'b1;
            if (dib == 2'd3) sc <= sc + 1'b1;
        end
        case (st)
            FREE: begin
                f <= 0; w <= 0;
                if (begins) begin cdate <= ldate - {pend - 2'd1, 3'b000}; st <= LOOK; end
                else hold <= 0;
            end
            LOOK: begin
                w <= w + 1'b1;
                if (w == 3'd7) begin
                    if (due && on) st <= WAIT;
                    else if (f == 3'd7 || !on) st <= FREE;
                    else f <= f + 1'b1;
                end
            end
            WAIT: if (en) begin
                if (!hold) hold <= 1;    // first hold the other transmitter, then wait for the end of its frame
                else if (idle) begin
                    size <= h[4]; slots <= h[3:0];
                    seg <= PRE; sc <= 0; dib <= 0; crc <= 32'hFFFFFFFF;
                    st <= due && on ? SEND : LOOK;
                end
                w <= 0;
            end
            SEND: if (en) case (seg)
                PRE: begin
                    txen <= 1; txd <= sc == 4'd7 && dib == 2'd3 ? 2'b11 : 2'b01;
                    if (next) seg <= DATA;
                end
                DATA: begin
                    txd <= bcur[1:0]; crc <= crc2b(crc, bcur[1:0]);
                    if (step && blast) begin seg <= FCS; sc <= 0; end
                end
                FCS: begin
                    txd <= ~crc[1:0]; crc <= {2'b00, crc[31:2]};
                    if (step && sc == 4'd3) begin seg <= GAP; sc <= 0; sent <= ~sent; end
                end
                GAP: begin               // 12 bytes
                    txen <= 0; txd <= 0;
                    if (step && sc == 4'd11) begin f <= f + 1'b1; w <= 0; st <= f == 3'd7 ? FREE : LOOK; end
                end
            endcase
        endcase
        if (next) begin bcur <= bnext; blast <= ni == BODY && ps == 2'd2 && last; end
        else if (en) bcur <= {2'b00, bcur[7:2]};
        if (come) ldate <= date;
        if (come != begins) pend <= come ? pend + 1'b1 : pend - 1'b1;
        if (!on) pend <= 0;
    end
endmodule
