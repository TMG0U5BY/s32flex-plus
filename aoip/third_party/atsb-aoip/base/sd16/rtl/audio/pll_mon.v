// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// SD16 port: Rieger Gergő
// Check of the audio PLL: its output (512 times the word clock) is divided by 512 in its own domain, then
// compared with the word clock in the 16 MHz domain.
//
//  - hz: edges of (output / 512) counted over a gate of GATE cycles (1 s on the board), so the recovered sample
//    rate, in Hz;
//  - diff: recovered edges minus edges of the word clock, modulo 256. Constant = PLL locked;
//  - seq: number of the measurement, which only advances if the 16 MHz clock runs (always): a silent PLL shows
//    as `hz` at zero.
module pll_mon #(parameter GATE = 16000000)(
    input clk, input pll_out, input wclk,
    output [31:0] mon);

    reg [8:0] div = 0;
    always @(posedge pll_out) div <= div + 1'b1;

    reg [2:0] s = 0, r = 0;
    always @(posedge clk) begin s <= {s[1:0], div[8]}; r <= {r[1:0], wclk}; end
    wire se = s[1] & ~s[2], re = r[1] & ~r[2];

    reg [23:0] gate = 0;
    reg [17:0] cnt = 0, hz = 0;
    reg [7:0] diff = 0;
    reg [5:0] seq = 0;
    always @(posedge clk) begin
        if (gate == GATE - 1) begin gate <= 0; hz <= cnt + se; cnt <= 0; seq <= seq + 1'b1; end
        else begin gate <= gate + 1'b1; if (se) cnt <= cnt + 1'b1; end
        if (se & ~re) diff <= diff + 1'b1;
        if (re & ~se) diff <= diff - 1'b1;
    end
    assign mon = {seq, diff, hz};
endmodule
