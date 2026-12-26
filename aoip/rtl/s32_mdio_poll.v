// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// Copyright (c) 2026 S32 AoIP port contributors
// Adapted from ATSB AoIP base/sd16/rtl/eth/mdio_poll.v (PolyForm
// Noncommercial 1.0.0). The S32 PHYs answer at MDIO addresses 0 and 3,
// so the second PHY address is 3 instead of 1. Port A uses address 0.
module mdio_poll #(
    parameter [4:0] PHY0_ADDR = 5'd0,
    parameter [4:0] PHY1_ADDR = 5'd3
)(
    input clk, input enable, output reg mdc = 0, output reg mdo = 1, output reg mdoe = 0, input mdi,
    output [255:0] regs, output reg [7:0] rounds = 0,
    output reg [1:0] link = 0);

    reg [15:0] r [0:15];
    integer q;
    initial for (q = 0; q < 16; q = q + 1) r[q] = 0;
    genvar g;
    generate for (g = 0; g < 16; g = g + 1) begin : flat
        assign regs[16*g +: 16] = r[g];
    end endgenerate

    reg [5:0] div = 0;       // MDC = clk / 64
    reg [6:0] bitc = 0;       // 0..31 preamble, 32..45 header, 46..47 turnaround, 48..63 data
    reg [3:0] idx = 0;       // {phy, register selection}, of the round
    reg lnk = 0, lphy = 0;   // this read is for the link, of that PHY
    wire [3:0] sel = lnk ? {lphy, 3'd1} : idx;
    reg [15:0] sh = 0;
    reg [4:0] ra;
    // KSZ8081 speed and duplex are in register 0x1E bits 2:0 (1=10M half,
    // 2=100M half, 5=10M full, 6=100M full).
    always @* case (sel[2:0])
        0: ra = 0; 1: ra = 1; 2: ra = 2; 3: ra = 3; 4: ra = 4; 5: ra = 5; 6: ra = 18; default: ra = 30;
    endcase
    wire [4:0] phy_addr = sel[3] ? PHY1_ADDR : PHY0_ADDR;
    wire [13:0] hdr = {2'b01, 2'b10, phy_addr, ra};   // start, read, PHY, register

    always @(posedge clk) begin
        if (!enable) begin
            div <= 0; bitc <= 0; idx <= 0; lnk <= 0; lphy <= 0; sh <= 0;
            mdc <= 0; mdo <= 1; mdoe <= 0; link <= 0; rounds <= 0;
        end else begin
            div <= div + 1'b1;
            if (div == 0) begin              // falling edge: the output changes
                mdc <= 0;
                if (bitc < 32) begin mdo <= 1; mdoe <= 1; end
                else if (bitc < 46) begin mdo <= hdr[45 - bitc]; mdoe <= 1; end
                else mdoe <= 0;
            end
            if (div == 32) begin             // rising edge: the PHY set this bitc after the previous edge
                mdc <= 1;
                if (bitc >= 48 && bitc < 64) sh <= {sh[14:0], mdi};
            end
            if (div == 60) begin
                if (bitc == 64) begin
                    r[sel] <= sh;
                    if (sel == 4'd1) link[0] <= sh[2] & ~sh[15];
                    if (sel == 4'd9) link[1] <= sh[2] & ~sh[15];
                    lnk <= ~lnk;
                    if (lnk) lphy <= ~lphy;
                    else begin
                        idx <= idx + 1'b1;
                        if (idx == 15) rounds <= rounds + 1'b1;
                    end
                end
                bitc <= (bitc == 71) ? 7'd0 : bitc + 1'b1;
            end
        end
    end
endmodule
