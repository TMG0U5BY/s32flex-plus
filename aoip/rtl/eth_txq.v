// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// S32 copy of third_party/atsb-aoip/base/sd16/rtl/eth/eth_txq.v: no_rw_check added for ECP5 timing,
// and the next-word prefetch and registered data dibit for the 100 MHz clk100 / 50 MHz RMII timing.
// SD16 port: Rieger Gergő
// Ethernet RMII transmission of a frame prepared by the processor.
//
// Processor side (cclk): write the frame (Ethernet header included, without FCS) in 32-bit words, first byte in
// the least significant byte, then give its length with `send`. `busy` stays at 1 until the end of the
// transmission. Frames that are too short are padded with zeros to 60 bytes; the FCS is added.
//
// Time stamp at departure: if `stamp[9]` is 1 at the request, the 32-bit word of index `stamp[8:0]` of the frame
// is replaced by the master counter (`mt`, copied from the c16 domain at each toggle of `mtt`) taken at the start
// of the preamble: word 0 of a beacon, t3 of a synchronisation reply. The firmware cannot do it: the frame
// sometimes waits behind the audio.
//
// RMII side (clk = 100 MHz, `en` once per 20 ns period): the outputs change when `en` is 1, that is on the falling
// edge of the RMII clock supplied to the PHY.
module eth_txq(
    input cclk, input we, input [8:0] waddr, input [31:0] wdata,
    input send, input [10:0] len, input [9:0] stamp, output busy,
    input [31:0] mt, input mtt,
    input clk, input en,
    input hold, output idle,             // the audio goes first; idle = neither a frame nor a gap in progress
    output reg txen = 0, output reg [1:0] txd = 0, output reg [15:0] n_sent = 0);

    function [31:0] crc2b(input [31:0] c, input [1:0] b);
        reg [31:0] x;
        begin
            x = c;
            x = (x >> 1) ^ ((x[0] ^ b[0]) ? 32'hEDB88320 : 32'h0);
            x = (x >> 1) ^ ((x[0] ^ b[1]) ? 32'hEDB88320 : 32'h0);
            crc2b = x;
        end
    endfunction

    (* no_rw_check *) reg [31:0] mem [0:511];   // S32: allow ECP5 block RAM for the two clock domains
    integer q;
    initial for (q = 0; q < 512; q = q + 1) mem[q] = 0;

    // ---------------------------------------------------------------- processor side
    reg req = 0;                         // toggles at each request
    reg ack = 0;                         // toggles at each frame sent (RMII side)
    reg [10:0] lenr = 0;
    reg [9:0] stampr = 0;
    reg [1:0] ack_s = 0;
    assign busy = req != ack_s[1];
    always @(posedge cclk) begin
        if (we) mem[waddr] <= wdata;
        if (send && !busy) begin req <= ~req; lenr <= len; stampr <= stamp; end
        ack_s <= {ack_s[0], ack};
    end

    // ---------------------------------------------------------------- RMII side
    reg [2:0] req_s = 0;
    reg [13:0] k = 0;                    // current dibit
    reg act = 0;
    reg [5:0] gap = 0;
    reg [31:0] crc = 0;
    reg [10:0] L = 0;                    // data bytes, padding included
    reg [10:0] lr = 0;                   // length given
    wire [13:0] kd = k - 14'd32;
    wire [10:0] bidx = kd[12:2];
    // S32 timing: prefetch the next word and register the dibit on the idle
    // clk100 cycle between RMII strobes (en is high every other cycle).
    wire [13:0] kn = k + 14'd1;
    wire [13:0] kdn = kn - 14'd32;
    wire [10:0] bidxn = kdn[12:2];
    reg [31:0] word = 0;
    always @(posedge clk) word <= mem[bidxn[10:2]];
    // master counter in this domain, then as taken when the frame leaves
    reg [2:0] mts = 0; reg [31:0] tnow = 0, tsl = 0; reg [9:0] sr = 0; reg hit = 0;
    always @(posedge clk) begin
        mts <= {mts[1:0], mtt};
        if (mts[2] != mts[1]) tnow <= mt;               // mt has been stable for at least one c16 cycle
        hit <= sr[9] && bidxn[10:2] == sr[8:0];         // aligned with prefetched `word`
    end
    wire [31:0] wv = hit ? tsl : word;
    assign idle = !act && gap == 0;
    wire [7:0] b = (bidx < lr) ? (wv >> {bidx[1:0], 3'b000}) : 8'h00;
    wire [1:0] dd = b >> {kd[1:0], 1'b0};
    reg [1:0] dd_r = 0;
    always @(posedge clk) if (!en) dd_r <= dd;
    wire [13:0] kf = 14'd32 + {1'b0, L, 2'b00};          // start of the FCS
    wire [13:0] kfo = k - kf;
    wire [31:0] ncrc = ~crc;
    wire [1:0] df = ncrc >> {kfo[3:0], 1'b0};

    always @(posedge clk) begin
        req_s <= {req_s[1:0], req};
        if (en) begin
            if (!act) begin
                txen <= 0; txd <= 0;
                if (gap != 0) gap <= gap - 1'b1;         // gap of 12 bytes between frames
                else if (req_s[2] != ack && !hold) begin
                    act <= 1; k <= 0; crc <= 32'hFFFFFFFF;
                    lr <= lenr; L <= (lenr < 11'd60) ? 11'd60 : lenr;
                    sr <= stampr; tsl <= tnow;
                end
            end else begin
                k <= k + 1'b1;
                txen <= 1;
                if (k < 31) txd <= 2'b01;
                else if (k == 31) txd <= 2'b11;
                else if (k < kf) begin txd <= dd_r; crc <= crc2b(crc, dd_r); end
                else if (k < kf + 14'd16) txd <= df;
                else begin
                    txen <= 0; txd <= 0; act <= 0; gap <= 6'd48;
                    ack <= ~ack; n_sent <= n_sent + 1'b1;
                end
            end
        end
    end
endmodule
