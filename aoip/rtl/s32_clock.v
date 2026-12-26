// Copyright (c) 2026 S32 AoIP port contributors
// S32 clock helpers: CS2000-CP configuration and a 64 x Fs reference clock.
//
// The stock S32 uses the CS2000 with a 3.072 MHz reference (64 x Fs at
// 48 kHz) and a 1024 x Fs output (49.152 MHz). The AoIP gateware needs
// 512 x Fs (24.576 MHz at 48 kHz, 49.152 MHz at 96 kHz), so this version
// keeps the stock reference divider settings and programs ratio 8.0.
// The stock sequence is from the OpenStagebox/OpenAudioFPGA S32 work.

// 24-bit SPI writes to the CS2000-CP. The clock is 50 MHz.
module s32_cs2000 (
    input  clk,
    input  ready,
    output reg cs_n = 1'b1,
    output cclk,
    output cdata,
    output done
);
    reg [13:0] warm = 0;
    reg [4:0]  n = 0;
    reg [5:0]  div = 0;
    reg [5:0]  bitno = 0;
    reg [23:0] sh = 0;
    reg [15:0] cmd;
    always @* case (n)
        5'd0:  cmd = 16'h0307; // AUX = PLL Lock + EnDevCfg1
        5'd1:  cmd = 16'h0509; // Freeze = 1 + EnDevCfg2
        5'd2:  cmd = 16'h1718; // ClkOutUnl = 1 + High-Accuracy
        5'd3:  cmd = 16'h1608; // RefClkDiv = 01, ClkSkip disabled
        5'd4:  cmd = 16'h1e00; // 1 Hz loop bandwidth
        5'd5:  cmd = 16'h0401; // Hybrid-PLL mode
        5'd6:  cmd = 16'h0600; // Ratio 8.0 in 12.20: 0x00800000
        5'd7:  cmd = 16'h0780;
        5'd8:  cmd = 16'h0800;
        5'd9:  cmd = 16'h0900;
        5'd10: cmd = 16'h0200; // Enable CLK_OUT
        5'd11: cmd = 16'h0501; // Unfreeze
        default: cmd = 16'h0501;
    endcase
    assign done  = (n == 5'd12);
    assign cclk  = div[5] && !cs_n;
    assign cdata = sh[23];
    always @(posedge clk) begin
        if (!ready) begin
            warm <= 0; n <= 0; cs_n <= 1'b1; div <= 0; bitno <= 0; sh <= 0;
        end else if (!(&warm)) begin
            warm <= warm + 1'b1;
        end else if (!done) begin
            div <= div + 1'b1;
            if (&div) begin
                if (cs_n) begin
                    cs_n <= 1'b0;
                    sh <= {8'h9e, cmd};
                    bitno <= 0;
                end else begin
                    sh <= sh << 1;
                    bitno <= bitno + 1'b1;
                end
            end
            if (bitno == 6'd24 && !cs_n && div == 6'd15) begin
                cs_n <= 1'b1;
                n <= n + 1'b1;
                bitno <= 0;
            end
        end
    end
endmodule

// 64 x Fs square wave from the 100 MHz system clock. The step is computed in
// the 16 MHz register block (rate and trim change only while muted) and is
// registered again here, so the 100 MHz path is one 56-bit add.
// The output is the MSB of a 56-bit free-running accumulator:
// toggle rate = step * 100 MHz / 2^56.
module s32_refclk (
    input  clk100,
    input  enable,
    input  [55:0] step16,
    output ref64
);
    reg [55:0] step_r = 0;
    reg [55:0] acc = 0;
    always @(posedge clk100) step_r <= step16;
    always @(posedge clk100) begin
        if (!enable) acc <= 0;
        else acc <= acc + step_r;
    end
    assign ref64 = enable ? acc[55] : 1'b0;
endmodule
