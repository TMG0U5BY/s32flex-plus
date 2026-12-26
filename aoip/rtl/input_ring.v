// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
// Copyright (c) 2026 S32 AoIP port contributors
// Adapted from ATSB AoIP rtl/audio/input_ring.v (PolyForm Noncommercial
// 1.0.0) for ECP5 DP16KD: the 32-bit true dual-port word is split into a
// 24-bit sample memory and an 8-bit settings memory (simple dual port).
// 1024 places hold 32 samples of 32 inputs. The double read on the `clk`
// side is kept as described upstream.
module input_ring (
    input c16,
    input s_we, input [9:0] s_a, input [23:0] s_d,
    input h_we, input [9:0] h_a, input [7:0] h_d,
    input clk, input [9:0] ra,
    output reg [7:0] h = 0, output reg [23:0] s = 0);

    reg [23:0] smem [0:1023];
    reg [7:0]  hmem [0:1023];
    integer i;
    initial for (i = 0; i < 1024; i = i + 1) begin smem[i] = 0; hmem[i] = 0; end

    always @(posedge c16) begin
        if (s_we) smem[s_a] <= s_d;
        if (h_we) hmem[h_a] <= h_d;
    end

    reg [23:0] qs = 0, qs1 = 0;
    reg [7:0]  qh = 0, qh1 = 0;
    always @(posedge clk) begin
        qs1 <= qs; qh1 <= qh;
        if (qs == qs1) s <= qs;
        if (qh == qh1) h <= qh;
    end
`ifdef SIM
    realtime tws = -100, twh = -100, tr = -100;
    reg [9:0] was = 0, wah = 0, rr = 0;
    integer hits = 0;
    always @(posedge c16) begin
        if (s_we) begin
            tws = $realtime; was = s_a;
            if ($realtime - tr < 5.0 && rr == s_a) begin qs = $random; hits = hits + 1; end
        end
        if (h_we) begin
            twh = $realtime; wah = h_a;
            if ($realtime - tr < 5.0 && rr == h_a) begin qh = $random; hits = hits + 1; end
        end
    end
    always @(posedge clk) begin
        tr = $realtime; rr = ra;
        if ($realtime - tws < 5.0 && was == ra) begin qs <= $random; hits = hits + 1; end
        else qs <= smem[ra];
        if ($realtime - twh < 5.0 && wah == ra) begin qh <= $random; hits = hits + 1; end
        else qh <= hmem[ra];
    end
`else
    always @(posedge clk) begin
        qs <= smem[ra];
        qh <= hmem[ra];
    end
`endif
endmodule
