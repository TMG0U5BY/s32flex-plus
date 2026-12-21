// AES3 (IEC 60958-4 professional stereo): Byte 0 = 0x91 (Pro, PCM, No Emphasis, Locked, 48 kHz),
// Byte 1 = 0x02 (2ch stereo), Byte 2 = 0x2C (24-bit max & sample length).
module aes_tx(
 input clk,
 input [9:0] phase,
 input [23:0] word_in,
 output reg line
);
 initial begin line = 0; end

 function automatic [7:0] crcc(input [183:0] payload);
  integer i;
  reg [7:0] v;
  begin
   v = 8'hff;
   for (i = 0; i < 184; i = i + 1)
    v = (v >> 1) ^ ((v[0] ^ payload[i]) ? 8'hb8 : 8'h00);
   crcc = v;
  end
 endfunction

 localparam [183:0] STAT = 184'h2c0291;
 localparam [191:0] CS   = {crcc(STAT), STAT};
 reg [7:0] frame = 0, pre = 0;
 reg [27:0] body = 0;
 wire [5:0] h = phase[8:3];
 wire [7:0] pattern = phase[9] ? 8'he4 : ((frame == 8'd0) ? 8'he8 : 8'he2);
 wire c = CS[frame];

 always @(posedge clk) if (phase[2:0] == 3'd0) begin
  if (h == 6'd0) begin
   line <= ~line;
   pre  <= (pattern ^ {8{line}}) << 1;
   body <= {^word_in ^ c, c, 2'b00, word_in};
  end else if (h < 6'd8) begin
   line <= pre[7];
   pre  <= pre << 1;
  end else if (!h[0]) begin
   line <= ~line;
  end else begin
   line <= line ^ body[0];
   body <= body >> 1;
   if (h == 6'd63 && phase[9]) frame <= (frame == 8'd191) ? 8'd0 : (frame + 8'd1);
  end
 end
endmodule

module outputs(
 input clk,
 input [9:0] phase,
 input bank,
 input we,
 input [4:0] ch,
 input [23:0] sample,
 output reg [1:0] da,
 output reg adat,
 output aes_a,
 output aes_b
);
 initial begin da = 0; adat = 0; end
 reg [23:0] ram[0:63];
 integer i;
 initial for (i = 0; i < 64; i = i + 1) ram[i] = 0;

 wire [23:0] left  = ram[{~bank, 2'b00, phase[9:7]}];
 wire [23:0] right = ram[{~bank, 2'b01, phase[9:7]}];
 reg [23:0] lo = 0, hi = 0;
 reg [2:0] chan = 0, group_no = 0, sub = 0;
 reg [23:0] bits = 0;
 wire [7:0] bitno = phase[9:2];

 aes_tx a(clk, phase, ram[{~bank, 4'b1100, phase[9]}], aes_a);
 aes_tx b(clk, phase, ram[{~bank, 4'b1101, phase[9]}], aes_b);

 always @(posedge clk) begin
  if (we) ram[{bank, ch}] <= sample;
  if (phase[1:0] == 2'd0) begin
   if (phase[6:2] == 5'd0) begin
    da <= {right[23], left[23]};
    lo <= left << 1;
    hi <= right << 1;
   end else begin
    da <= {hi[23], lo[23]};
    lo <= lo << 1;
    hi <= hi << 1;
   end
   // ADAT1_TX carries RX 16..23 (DSPro AES/EBU OUT 1..8)
   if (bitno < 8'd16) begin
    chan <= 0; group_no <= 0; sub <= 0;
    if (bitno == 8'd10 || bitno == 8'd15) adat <= ~adat;
    bits <= ram[{~bank, 5'd16}];
   end else if (sub == 3'd4) begin
    adat <= ~adat;
    sub  <= 0;
    if (group_no == 3'd5) begin
     group_no <= 0;
     chan     <= chan + 3'd1;
     bits     <= ram[{~bank, 2'b10, chan + 3'd1}];
    end else begin
     group_no <= group_no + 3'd1;
    end
   end else begin
    adat <= adat ^ bits[23];
    bits <= bits << 1;
    sub  <= sub + 3'd1;
   end
  end
 end
endmodule
