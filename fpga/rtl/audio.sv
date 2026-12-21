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

// TDM8 input: AD_BCLK = phase[1], rising edge at phase[1:0] == 2 (CS5368).
// Hardware AD_REVERSED = 1 corrected via ~phase[9:7] (7 - slot).
module tdm_input(
 input clk,
 input [9:0] phase,
 input bank,
 input [3:0] ad,
 input [4:0] channel,
 output [23:0] pcm
);
 reg [23:0] sr[0:3];
 reg [23:0] frame[0:63];
 integer l;
 always @(posedge clk) begin
  if (phase[1:0] == 2'd2 && phase[6:2] < 5'd24)
   for (l = 0; l < 4; l = l + 1) sr[l] <= {sr[l][22:0], ad[l]};
  if (phase[6:2] == 5'd24)
   frame[{bank, phase[1:0], ~phase[9:7]}] <= sr[phase[1:0]];
 end
 assign pcm = frame[{~bank, channel}];
endmodule

module engine(
 input clk,
 input net,
 input [9:0] phase,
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

 wire [5:0] id   = phase[9:4];
 wire [3:0] slot = phase[3:0];
 assign ch = id[4:0];

 wire [23:0] src, quant;
 tdm_input input_bus(clk, phase, local_st[0], ad, ch, src);

 reg [23:0] current[0:31], target[0:31], slew[0:31];
 reg [8:0] fade[0:31];
 reg [23:0] peak[0:127], snapshot[0:127];
 integer i;
 initial begin
  for (i = 0; i < 32; i = i + 1) begin
   current[i] = 24'd1048576; target[i] = 24'd1048576; slew[i] = 0; fade[i] = 0;
  end
  for (i = 0; i < 128; i = i + 1) begin
   peak[i] = 0; snapshot[i] = 0;
  end
 end

 (* async_reg="true" *) reg [2:0] gs = 0, ss = 0;
 reg window = 0, warmed = 0;
 reg [23:0] coeff = 24'd1048576, sample = 0, a = 0, b = 0, d = 0;
 reg [8:0] saved_scale = 0;

 wire [23:0] dist_abs  = (a > b) ? (a - b) : (b - a);
 wire [23:0] next_gain = (dist_abs <= d || !d) ? b : ((a > b) ? (a - d) : (a + d));
 wire [8:0] scale      = !play_ok ? 9'd0 : ((fade[ch] == 9'd256) ? 9'd256 : (fade[ch] + 9'd1));
 wire [23:0] out_gain  = {3'd0, saved_scale, 12'd0};

 fp_gain multiply(clk, slot, sample, id[5] ? out_gain : coeff, id[5], play_float, fp);
 to_pcm round_out(fp, quant);

 assign rendered = quant;
 assign tx_we    = (slot == 4'd15) && (id < 6'd32);
 assign out_we   = (slot == 4'd15) && (id >= 6'd32) && (id < 6'd60);

 // 68 contiguous DSPro StageGrid 4000 meter slots: 0..31 ADC, 32..39 zero (AES IN), 40..67 outputs.
 wire [6:0] index = (id < 6'd32) ? {2'b00, ch} : (id + 7'd8);
 reg [23:0] old = 0;

 function automatic [23:0] abs24(input [23:0] u);
  abs24 = u[23] ? -u : u;
 endfunction

 always @(posedge net) meter <= snapshot[meter_index];

 always @(posedge clk) begin
  gs <= {gs[1:0], gain_toggle};
  ss <= {ss[1:0], snap_req};
  if (gs[1] != gs[2]) begin target[gi] <= goal; slew[gi] <= delta; end
  if (phase == 10'd0) window <= ss[2];
  if (&phase) begin snap_ack <= window; warmed <= active; end

  if (slot == 4'd0) begin
   a <= current[ch]; b <= target[ch]; d <= slew[ch];
  end
  if (slot == 4'd1) begin
   saved_scale <= scale;
  end
  if (slot == 4'd1 && id < 6'd32) begin
   current[ch] <= next_gain;
   coeff       <= next_gain;
   sample      <= (warmed && active) ? src : 24'd0;
  end else if (slot == 4'd1 && id < 6'd60) begin
   fade[ch] <= scale;
   if (!play_ok && fade[ch] != 9'd0) misses <= misses + 32'd1;
  end

  if (slot == 4'd13) old <= peak[index];
  if (slot == 4'd14 && id < 6'd60) begin
   if (window != snap_ack) snapshot[index] <= old;
   peak[index] <= (window != snap_ack || abs24(quant) > abs24(old)) ? quant : old;
  end
 end
endmodule
