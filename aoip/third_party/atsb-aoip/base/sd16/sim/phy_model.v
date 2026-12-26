// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
`timescale 1ns/1ps
// Management side (MDIO) of an Ethernet PHY LAN8720A, reduced to what the gateware reads: register 1 with its link bit, which
// stays at 0 after a loss until it has been read once. Every other register gives its own number. Silent in reset and for
// other addresses, so that the pull-up makes ones.
module phy_model #(parameter [4:0] ADDR = 0)(input nrst, input mdc, inout mdio, input link);
    reg lost = 1;                        // link lost since the last read of register 1
    always @(negedge link) lost = 1;
    reg out = 1, oe = 0;
    assign mdio = oe ? out : 1'bz;
    reg [31:0] pre = 0; reg [5:0] n = 0; reg [13:0] h = 0; reg [15:0] v = 0; reg act = 0;
    wire [13:0] hn = {h[12:0], mdio};
    // The gateware sets its bits on the falling edge of MDC and takes ours on the rising one: they change after the rising edge.
    always @(posedge mdc or negedge nrst)
        if (!nrst) begin act <= 0; oe <= 0; pre <= 0; end
        else if (!act) begin
            pre <= {pre[30:0], mdio}; h <= hn; oe <= 0;
            if (&pre && !mdio) begin act <= 1; n <= 1; h <= 0; end      // 32 ones, then the first bit of the start
        end else begin
            n <= n + 1'b1; h <= hn;
            if (n == 13) begin
                if (hn[12:10] != 3'b110 || hn[9:5] != ADDR) begin act <= 0; pre <= 0; end     // 1 of the start, read, address
                v <= hn[4:0] == 1 ? (link && !lost ? 16'h782D : 16'h7829) : {11'd0, hn[4:0]};
                if (hn[12:5] == {3'b110, ADDR} && hn[4:0] == 1) lost <= !link;
            end
            if (n == 14) begin oe <= #20 1; out <= #20 0; end           // second bit of the turnaround
            if (n >= 15 && n < 31) begin out <= #20 v[15]; v <= v << 1; end
            if (n == 31) begin oe <= #20 0; act <= 0; pre <= 0; end
        end
endmodule
