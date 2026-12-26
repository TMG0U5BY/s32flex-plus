// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// SD16 port: Rieger Gergő
// Sample clock: numerically controlled oscillator at 16 MHz.
//
// `tick` is 1 for one cycle per sample, at the frequency rate + trim / 16384 Hz (signed trim). With trim = 0 the
// frequency is exactly rate, relative to the crystal. The adjustment step is 1/16384 Hz, or 0.0013 ppm at 48 kHz:
// this is how the firmware locks the stagebox to the clock master of the network.
//
// `wclk` is the word clock supplied to the CS2000 PLL (which multiplies it by 512 and filters its jitter, one
// 16 MHz period here). ctl[0] enables it; ctl[1] divides it by 2, so that the PLL gets 44.1 or 48 kHz when the
// network runs at 88.2 or 96 kHz: only in safe mode, which does not carry audio at those rates. In normal mode the
// PLL gets the sample rate itself (rtl/audio/adda.v).
module sample_clock #(parameter CLK_HZ = 16000000)(
    input clk,
    input [17:0] rate, input [23:0] trim, input [1:0] ctl,
    output tick, output reg wclk = 0);

    localparam [39:0] FULL = 40'd16384 * CLK_HZ;
    reg [38:0] acc = 0;
    reg half = 0;
    wire [39:0] accn = {1'b0, acc} + {8'b0, rate, 14'b0} + {{16{trim[23]}}, trim};
    assign tick = accn >= FULL;
    wire [39:0] accw = accn - FULL;
    always @(posedge clk) begin
        acc <= tick ? accw[38:0] : accn[38:0];
        if (tick) half <= ~half;
        wclk <= ctl[0] & (ctl[1] ? half : ({1'b0, acc} < FULL / 2));
    end
endmodule
