// Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
// Copyright (c) 2026 S32 AoIP port contributors
// Adapted from ATSB AoIP base/sd16/rtl/eth/rmii_in.v (PolyForm
// Noncommercial 1.0.0). Xilinx IDDR2 is replaced by the ECP5 IDDRX1F.
// RMII inputs of one Ethernet port, taken at the instant chosen by `phase`.
// phase 0,1,2,3 = 10,5,0,15 ns after the internal edge that raises the
// RMII clock of the port.
module rmii_in #(parameter [1:0] PHASE = 1)(
    input clk, input tgl,
    input [3:0] pad,
    input [1:0] phase,
    output reg en = 0, output reg [2:0] s = 0,
    output [3:0] raw);
    wire [3:0] p, n;
    genvar i;
    generate for (i = 0; i < 4; i = i + 1) begin : ddr
        reg rp = 0, rn = 0, sn = 0;
`ifdef SIM
        reg qp = 0, qn = 0;
        always @(posedge clk) qp <= pad[i];
        always @(negedge clk) qn <= pad[i];
`else
        wire qp, qn;
        IDDRX1F d0 (.SCLK(clk), .RST(1'b0), .D(pad[i]), .Q0(qp), .Q1(qn));
`endif
        always @(negedge clk) sn <= qn;
        always @(posedge clk) begin rp <= qp; rn <= sn; end
        assign p[i] = rp; assign n[i] = rn;
    end endgenerate
    assign raw = p;

    reg [1:0] ph1 = PHASE, ph = PHASE;
    always @(posedge clk) begin
        ph1 <= phase; ph <= ph1;
        en <= ph[1] ? ~tgl : tgl;
        s <= ph[0] ? n[2:0] : p[2:0];
    end
endmodule
