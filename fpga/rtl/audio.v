// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
// Single-DSP (MULT18X18D) binary32 gain & fade unit:
// Input channels: i24 -> exact binary32 * Q4.20 linear gain (24-sample ramp).
// Output channels: network binary32 * fade(0..256)/256 -> saturated PCM24.
module fp_gain(
 input clk,
 input [3:0] slot,
 input [23:0] pcm,
 input [23:0] gain,
 input use_float,
 input [31:0] raw,
 output reg [31:0] result
);
 initial begin result = 0; end

 function automatic [4:0] clz(input [23:0] a);
  integer i;
  begin
   clz = 5'd24;
   for (i = 0; i < 24; i = i + 1) if (a[i]) clz = 5'd23 - i[4:0];
  end
 endfunction

 reg [23:0] mag, g, ma, mb;
 reg [4:0] za, zb;
 reg sign, zero;
 reg [7:0] bias;
 wire [7:0] raw_exp = raw[30:23];
 reg [7:0] exp;
 reg [11:0] x, y;
 reg [23:0] p;
 reg [47:0] sum;
 reg [24:0] rounded;
 reg [7:0] en;
 wire [47:0] norm = sum[47] ? sum : (sum << 1);

 always @(posedge clk) begin
  p <= x * y;
  case (slot)
   4'd2: begin
    g <= gain;
    if (use_float) begin
     mag  <= (raw_exp < 8'd103 || raw_exp == 8'd255) ? 24'd0 : {1'b1, raw[22:0]};
     sign <= raw[31];
     bias <= (raw_exp > 8'd150) ? 8'd153 : (raw_exp + 8'd3);
    end else begin
     mag  <= pcm[23] ? -pcm : pcm;
     sign <= pcm[23];
     bias <= 8'd130;
    end
   end
   4'd3:  begin za <= clz(mag); zb <= clz(g); zero <= !mag || !g; end
   4'd4:  begin ma <= mag << za; mb <= g << zb; exp <= bias - za - zb; end
   4'd5:  begin x <= ma[11:0];  y <= mb[11:0]; end
   4'd6:  begin x <= ma[23:12]; y <= mb[11:0]; end
   4'd7:  begin x <= ma[11:0];  y <= mb[23:12]; sum <= p; end
   4'd8:  begin x <= ma[23:12]; y <= mb[23:12]; sum <= sum + {p, 12'd0}; end
   4'd9:  sum <= sum + {p, 12'd0};
   4'd10: sum <= sum + {p, 24'd0};
   4'd11: begin
    rounded <= {1'b0, norm[47:24]} + (norm[23] && (norm[24] || |norm[22:0]));
    en      <= exp + sum[47];
   end
   4'd12: result <= zero ? 32'd0 : {sign, en + {7'd0, rounded[24]}, rounded[22:0]};
  endcase
 end
endmodule

module to_pcm(input [31:0] f, output [23:0] pcm);
 wire [7:0] e = f[30:23];
 wire [24:0] frac = {1'b1, f[22:0], 1'b0} >> (7'd127 - e[6:0]);
 wire [23:0] mag  = frac[24:1] + frac[0];
 assign pcm = (e == 8'd255 || e < 8'd103) ? 24'd0 :
              (e >= 8'd127 || mag[23]) ? (f[31] ? 24'h800000 : 24'h7fffff) :
              (f[31] ? -mag : mag);
endmodule

// TDM8 input: one write side, two read ports (one per engine lane).
// Single rate: sample = 1024 PLL_OUT cycles, BCLK = phase[1].
// Double rate: sample = 512 PLL_OUT cycles, BCLK = phase[0]; still 8 slots x 32 bits/frame.
module tdm_input(
 input clk,
 input [9:0] phase,
 input dbl,
 input bank,
 input [3:0] ad,
 input [4:0] channel0,
 input [4:0] channel1,
 output [23:0] pcm0,
 output [23:0] pcm1
);
 reg [23:0] sr[0:3];
 reg [23:0] frame[0:63];
 integer l;
 initial begin
  for (l = 0; l < 4; l = l + 1) sr[l] = 0;
  for (l = 0; l < 64; l = l + 1) frame[l] = 0;
 end
 wire [4:0] bitin = dbl ? phase[5:1] : phase[6:2];
 wire [2:0] slot  = dbl ? phase[8:6] : phase[9:7];
 wire shift_en = dbl ? phase[0] : (phase[1:0] == 2'd2);
 wire [1:0] wlane = dbl ? {bitin[0], phase[0]} : phase[1:0];
 wire write_lane = dbl ? (bitin == 5'd24 || bitin == 5'd25) : (bitin == 5'd24);
 always @(posedge clk) begin
  if (shift_en && bitin < 5'd24)
   for (l = 0; l < 4; l = l + 1) sr[l] <= {sr[l][22:0], ad[l]};
  if (write_lane)
   frame[{bank, wlane, ~slot}] <= sr[wlane];
 end
 assign pcm0 = frame[{~bank, channel0}];
 assign pcm1 = frame[{~bank, channel1}];
endmodule

// One 16-cycle channel pipeline for the audio engine.
module engine_lane(
 input clk,
 input [3:0] slot,
 input [5:0] id,
 input en,
 input [23:0] src,
 input active,
 input warmed,
 input [31:0] play_float,
 input play_ok,
 input gain_pulse,
 input [4:0] gi,
 input [23:0] goal,
 input [23:0] delta,
 output [4:0] ch,
 output [31:0] fp,
 output tx_we,
 output out_we,
 output [23:0] rendered,
 output miss_inc
);
 reg [23:0] current[0:31], target[0:31], slew[0:31];
 reg [8:0] fade[0:31];
 integer i;
 initial begin
  for (i = 0; i < 32; i = i + 1) begin
   current[i] = 24'd1048576; target[i] = 24'd1048576; slew[i] = 0; fade[i] = 0;
  end
 end

 wire [4:0] c = id[4:0];
 assign ch = c;

 reg [23:0] coeff = 24'd1048576, sample = 0, a = 0, b = 0, d = 0;
 reg [8:0] saved_scale = 0;

 wire [23:0] dist_abs  = (a > b) ? (a - b) : (b - a);
 wire [23:0] next_gain = (dist_abs <= d || !d) ? b : ((a > b) ? (a - d) : (a + d));
 wire [8:0] scale      = !play_ok ? 9'd0 : ((fade[c] == 9'd256) ? 9'd256 : (fade[c] + 9'd1));
 wire [23:0] out_gain  = {3'd0, saved_scale, 12'd0};

 fp_gain multiply(clk, slot, sample, id[5] ? out_gain : coeff, id[5], play_float, fp);
 wire [23:0] rendered_now;
 to_pcm round_out(fp, rendered_now);
 reg [23:0] rendered_r = 0;
 initial rendered_r = 0;
 assign rendered = rendered_r;

 assign tx_we  = (slot == 4'd15) && en && (id < 6'd32);
 assign out_we = (slot == 4'd15) && en && (id >= 6'd32) && (id < 6'd60);
 assign miss_inc = (slot == 4'd1) && en && (id >= 6'd32) && (id < 6'd60)
                   && !play_ok && (fade[c] != 9'd0);

 always @(posedge clk) begin
  if (gain_pulse) begin
   target[gi] <= goal;
   slew[gi]   <= delta;
  end
  if (slot == 4'd0 && en) begin
   a <= current[c]; b <= target[c]; d <= slew[c];
  end
  if (slot == 4'd13) rendered_r <= rendered_now;
  if (slot == 4'd1) begin
   saved_scale <= scale;
   if (en && id < 6'd60) begin
    if (!id[5]) begin
     current[c] <= next_gain;
     coeff      <= next_gain;
     sample     <= (warmed && active) ? src : 24'd0;
    end else begin
     fade[c] <= scale;
    end
   end
  end
 end
endmodule

// Single (1024-cycle, 60 channel slots) and double (512-cycle, two staggered lanes) engine.
module engine(
 input clk,
 input net,
 input [9:0] phase,
 input dbl,
 input [3:0] ad,
 input [31:0] local_st,
 input active,
 input [31:0] play_float,
 input play_ok,
 input gain_toggle,
 input [4:0] gi,
 input [23:0] goal,
 input [23:0] delta,
 input snap_req,
 input [6:0] meter_index,
 output reg [23:0] meter,
 output reg snap_ack,
 output [4:0] ch,
 output [31:0] fp,
 output tx_we,
 output out_we,
 output [23:0] rendered,
 output reg [31:0] misses
);
 initial begin snap_ack = 0; misses = 0; end

 wire [3:0] micro = phase[3:0];
 wire [3:0] slot0 = micro;
 wire [3:0] slot1 = micro + 4'd8;

 // Lane 0: single-rate ids 0..63; double-rate even ids 2m (m = 0..29).
 wire [5:0] id0 = dbl ? {phase[8:4], 1'b0} : phase[9:4];
 // Lane 1 (double rate only): odd ids 2m+1, loaded at the end of the previous lane slot.
 reg [5:0] id1 = 6'd63;
 always @(posedge clk) begin
  if (!dbl) id1 <= 6'd63;
  else if (micro == 4'd7)
   id1 <= (phase[8:4] < 5'd30) ? {phase[8:4], 1'b1} : 6'd63;
 end

 wire valid0 = (id0 < 6'd60) && (!dbl || phase[8:4] < 5'd30);
 wire valid1 = dbl && (id1 < 6'd60);

 wire [23:0] src0, src1;
 tdm_input input_bus(clk, phase, dbl, local_st[0], ad, id0[4:0], id1[4:0], src0, src1);

 (* async_reg="true" *) reg [2:0] gs = 0, ss = 0;
 reg window = 0, warmed = 0;
 always @(posedge clk) begin
  gs <= {gs[1:0], gain_toggle};
  ss <= {ss[1:0], snap_req};
  if (phase == 10'd0) window <= ss[2];
  if (dbl ? (phase[8:0] == 9'h1ff) : (phase == 10'h3ff)) begin
   snap_ack <= window;
   warmed   <= active;
  end
 end
 wire gain_pulse = (gs[1] != gs[2]);
 wire fresh = (window != snap_ack);

 wire [4:0] ch0, ch1;
 wire [31:0] fp0, fp1;
 wire tx_we0, out_we0, tx_we1, out_we1;
 wire [23:0] rendered0, rendered1;
 wire miss0, miss1;

 engine_lane lane0(clk, slot0, id0, valid0, src0, active, warmed, play_float, play_ok,
                   gain_pulse, gi, goal, delta, ch0, fp0, tx_we0, out_we0, rendered0, miss0);
 engine_lane lane1(clk, slot1, id1, valid1, src1, active, warmed, play_float, play_ok,
                   gain_pulse, gi, goal, delta, ch1, fp1, tx_we1, out_we1, rendered1, miss1);

 // In double mode the ring/playback read and sample write addresses alternate lanes:
 // micro 0..1 lane0 (read), 2..9 lane1 (finish + read), 10..15 lane0 (finish).
 assign ch = dbl ? ((micro <= 4'd1 || micro >= 4'd10) ? ch0 : ch1) : ch0;
 wire sel1 = dbl && (tx_we1 || out_we1);
 assign fp       = sel1 ? fp1 : fp0;
 assign rendered = sel1 ? rendered1 : rendered0;
 assign tx_we    = dbl ? (tx_we0 | tx_we1) : tx_we0;
 assign out_we   = dbl ? (out_we0 | out_we1) : out_we0;

 // Shared 68-slot meter peak/snapshot RAM.
 reg [23:0] peak[0:127], snapshot[0:127];
 reg [23:0] old0 = 0, old1 = 0;
 integer k;
 initial begin
  for (k = 0; k < 128; k = k + 1) begin peak[k] = 0; snapshot[k] = 0; end
 end

 function automatic [23:0] abs24(input [23:0] u);
  abs24 = u[23] ? -u : u;
 endfunction
 wire [6:0] idx0 = (id0 < 6'd32) ? {2'b00, id0[4:0]} : (id0 + 7'd8);
 wire [6:0] idx1 = (id1 < 6'd32) ? {2'b00, id1[4:0]} : (id1 + 7'd8);

 always @(posedge clk) begin
  if (slot0 == 4'd13 && valid0) old0 <= peak[idx0];
  if (slot0 == 4'd14 && valid0) begin
   if (fresh) snapshot[idx0] <= old0;
   peak[idx0] <= (fresh || abs24(rendered0) > abs24(old0)) ? rendered0 : old0;
  end
  if (slot1 == 4'd13 && valid1) old1 <= peak[idx1];
  if (slot1 == 4'd14 && valid1) begin
   if (fresh) snapshot[idx1] <= old1;
   peak[idx1] <= (fresh || abs24(rendered1) > abs24(old1)) ? rendered1 : old1;
  end
  if (miss0) misses <= misses + 32'd1;
  else if (miss1) misses <= misses + 32'd1;
 end

 always @(posedge net) meter <= snapshot[meter_index];
endmodule
