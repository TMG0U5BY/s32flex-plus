// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
// Copyright (c) 2026 S32 AoIP port contributors
// Adapted from ATSB AoIP rtl/audio/output_ring.v (PolyForm Noncommercial
// 1.0.0) for ECP5 DP16KD: the 27-bit true dual-port word is split into two
// true dual-port memories of at most 18 bits (low 16 bits, high 11 bits).
// The c16 port reads the old word before clearing it.
module output_ring #(parameter AW = 11) (
    input clk, input we, input [AW-1:0] wa, input [26:0] wd,
    input c16, input rd, input clr, input [AW-1:0] a,
    output reg [26:0] q = 0);

    reg [15:0] lo [0:(1 << AW) - 1];
    reg [10:0] hi [0:(1 << AW) - 1];
    integer i;
    initial for (i = 0; i < (1 << AW); i = i + 1) begin lo[i] = 0; hi[i] = 0; end
    always @(posedge clk) if (we) begin
        lo[wa] <= wd[15:0];
        hi[wa] <= wd[26:16];
    end
    always @(posedge c16) if (rd | clr) begin
        q <= {hi[a], lo[a]};
        if (clr) begin lo[a] <= 0; hi[a] <= 0; end
    end
`ifdef SIM
    realtime tw = -100, tr = -100;
    reg [AW-1:0] w = 0, r = 0;
    reg emptied = 0;
    integer hits = 0;
    always @(posedge clk) if (we) begin
        tw = $realtime; w = wa;
        if ($realtime - tr < 5.0 && r == wa) spoil(emptied);
    end
    always @(posedge c16) if (rd | clr) begin
        tr = $realtime; r = a; emptied = clr;
        if ($realtime - tw < 5.0 && w == a) spoil(clr);
    end
    task spoil(input both); begin
        hits = hits + 1; #1 q = $random;
        if (both) begin lo[r] = $random; hi[r] = $random; end
    end endtask
`endif
endmodule
