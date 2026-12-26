// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
// RMII ingress with per-port RX enable gate, CRS_DV dribble tolerance, post-FCS commit,
// and 64-bit PLL_OUT Gray timestamp latched at SFD.
module ingress(
 input clk,
 input en,
 input [2:0] rx,
 input [63:0] gray64,
 input [10:0] index,
 input pop,
 output [7:0] data,
 output available,
 output [10:0] len,
 output [63:0] mark,
 output reg [31:0] bad,
 output reg [31:0] drops
);
 initial begin bad = 0; drops = 0; end
 `include "common.vh"

 reg [7:0] ram[0:4095];
 reg [7:0] q = 0;
 reg [86:0] fifo[0:15];
 reg [3:0] head = 0, tail = 0;
 wire [11:0] rd;
 assign {mark, len, rd} = fifo[head];
 assign data = q;
 assign available = (head != tail);

 reg [11:0] start = 0;
 reg [10:0] count = 0;
 reg [31:0] crc_hold = 0, crc = 0;
 reg [63:0] sof = 0;
 reg [1:0] part = 0;
 reg [7:0] sh = 0;
 reg frame = 0, over = 0;
 reg [4:0] pre = 0;

 wire [7:0] byte_in = {rx[1:0], sh[7:2]};
 wire [11:0] ptr    = start + {1'b0, count};
 wire full          = available && (ptr == rd);

 always @(posedge clk) begin
  q <= ram[rd + {1'b0, index}];
  if (pop && available) head <= head + 4'd1;
  sh <= byte_in;

  if (!frame) begin
   if (!en) begin
    pre <= 0;
   end else if (rx == 3'b101) begin
    if (pre != 5'd31) pre <= pre + 5'd1;
   end else begin
    pre <= 0;
    if (rx == 3'b111 && pre >= 5'd7) begin
     frame <= 1'b1; count <= 0; part <= 0; over <= 1'b0;
     crc   <= 32'hffffffff;
     sof   <= gray64;
    end
   end
  end else if (part[0] && !rx[2]) begin
   frame <= 1'b0;
   if (!en) begin
    // Port disabled mid-frame: silently discard
   end else if (over) begin
    drops <= drops + 32'd1;
   end else if (part != 2'd1 || count < 11'd64 || crc_hold != 32'hdebb20e3) begin
    bad <= bad + 32'd1;
   end else if (tail + 4'd1 == head) begin
    drops <= drops + 32'd1;
   end else begin
    fifo[tail] <= {sof, count - 11'd4, start};
    tail       <= tail + 4'd1;
    start      <= ptr;
   end
  end else begin
   part <= part + 2'd1;
   crc  <= crc2(crc, rx[1:0]);
   if (part == 2'd3) begin
    crc_hold <= crc2(crc, rx[1:0]);
    if (count >= 11'd1522 || full) over <= 1'b1;
    else if (!over) begin
     ram[ptr] <= byte_in;
     count    <= count + 11'd1;
    end
   end
  end
 end
endmodule

// Dual-port RX classifier with double-buffered 8-stream table, 40-slot per-stream ch_map,
// post-FCS playback commit, valid-flagged RX fill error, and 8-slot control FIFO with 64-bit SFD tick.
module receiver(
 input clk,
 input en_a,
 input en_b,
 input [2:0] ra,
 input [2:0] rb,
 input [63:0] gray64,
 input [31:0] now,
 input [31:0] active_token,
 input active_bank,
 input swap_pulse,
 input [47:0] mac,
 input cfg_wr,
 input [6:0] cfg_addr, // 8 streams x 16 words (0x180..0x1FF -> [6:4]=stream, [3:0]=word)
 input [31:0] cfg_data,
 output reg we,
 output reg [31:0] when_play,
 output reg [4:0] channel,
 output [31:0] play_float,
 output reg fill_valid,
 output reg [15:0] fill_err,
 output [31:0] bad_a,
 output [31:0] bad_b,
 output [31:0] drop_a,
 output [31:0] drop_b,
 output reg [31:0] rejected,
 output reg [31:0] accepted,
 input ctrl_pop,
 input [10:0] ctrl_addr,
 output reg [7:0] ctrl_byte,
 output [15:0] ctrl_status,
 output [31:0] ctrl_ts_lo,
 output [31:0] ctrl_ts_hi,
 output reg [31:0] ctrl_drops
);
 initial begin
  we = 0; when_play = 0; channel = 0;
  fill_valid = 0; fill_err = 0;
  rejected = 0; accepted = 0; ctrl_drops = 0;
 end
 `include "common.vh"

 // Double-buffered stream descriptors (bank 0 / bank 1, 8 streams each)
 reg [31:0] desc[0:15], src_hi[0:15], src_id[0:15];
 // Double-buffered 40-slot channel map packed 4 bytes/word (10 words/stream, 16-word stride = 256 x 32b = 1 DP16KD)
 reg [31:0] rx_map[0:255];
 integer i;
 initial begin
  for (i = 0; i < 16; i = i + 1) begin desc[i] = 0; src_hi[i] = 0; src_id[i] = 0; end
  for (i = 0; i < 256; i = i + 1) rx_map[i] = 32'hffffffff;
 end

 // 8-slot control RX FIFO (8 x 2 KiB + metadata)
 reg [7:0] control[0:16383];
 reg [11:0] size[0:7];
 reg [31:0] ts_lo[0:7], ts_hi[0:7];
 reg [3:0] wr_ptr = 0, rd_ptr = 0;
 wire [3:0] fill = wr_ptr - rd_ptr;
 assign ctrl_status = {fill, (fill == 4'd0) ? 12'd0 : size[rd_ptr[2:0]]};
 assign ctrl_ts_lo  = (fill == 4'd0) ? 32'd0 : ts_lo[rd_ptr[2:0]];
 assign ctrl_ts_hi  = (fill == 4'd0) ? 32'd0 : ts_hi[rd_ptr[2:0]];

 reg port = 0;
 reg [10:0] addr = 0;
 wire [7:0] da, db;
 wire ava, avb;
 wire [10:0] la, lb;
 wire [63:0] ta, tb;

 localparam [3:0] IDLE = 0, PRIME = 1, HEADER = 2, CLASSIFY = 3, MATCH = 4, SEEK = 5, COPY = 6, AUDIO = 7, FIN = 8, REJECT = 9;
 reg [3:0] state = IDLE;

 ingress a(clk, en_a, ra, gray64, addr, (state == FIN) && !port, da, ava, la, ta, bad_a, drop_a);
 ingress b(clk, en_b, rb, gray64, addr, (state == FIN) &&  port, db, avb, lb, tb, bad_b, drop_b);

 wire [7:0]  octet     = port ? db : da;
 wire [10:0] length    = port ? lb : la;
 wire [63:0] timestamp = port ? tb : ta;

 reg [10:0] idx = 0;
 reg [47:0] dst = 0, src = 0;
 reg [15:0] ether = 0, version = 0, sp = 0, dp = 0, sid = 0, span = 0, service = 0;
 reg [7:0]  op = 0;
 reg [31:0] session = 0, st = 0;
 reg [63:0] bin64 = 0;
 reg tag = 0;
 wire [10:0] ix   = idx - (tag ? 11'd4 : 11'd0);
 wire [11:0] plen = {1'b0, length} - (tag ? 12'd4 : 12'd0);

 reg [2:0] scan = 0;
 wire [3:0] act_idx = {active_bank, scan};
 wire [31:0] d      = desc[act_idx];
 wire match_mac     = (src == {src_hi[act_idx], src_id[act_idx][31:16]}) && (sid == src_id[act_idx][15:0]);
 wire [6:0] stream_lat = (d[16:10] == 7'd0) ? 7'd64 : d[16:10];
 wire [31:0] start  = st + {25'd0, stream_lat};
 wire [31:0] ahead  = start - now;

 reg [31:0] base = 0;
 reg [5:0]  si = 0, ch_idx = 0;
 reg [31:0] word_buf = 0;
 reg copy = 0;
 reg [2:0]  fill_stream = 0;
 reg [31:0] map_word = 32'hffffffff;
 wire [7:0] phys_ch  = map_word[ch_idx[1:0] * 8 +: 8];
 wire [5:0] look_ch   = (state == AUDIO && ({10'd0, si} + 16'd1 == span) && (idx[1:0] == 2'd3))
  ? (ch_idx + 6'd1) : ch_idx;
 wire [7:0] map_raddr = (state == MATCH)
  ? {active_bank, scan, 4'd0}
  : {active_bank, scan, look_ch[5:2]};

 assign play_float = word_buf;

 // L2 exceptions: untagged 0x88B5 broadcast probe from our own MAC goes to control FIFO.
 wire probe = (ether == 16'h88b5) && !tag && (&dst) && (src == mac) && (|mac);
 wire sg    = (ether == 16'h8908) && (version == 16'h0501) && ((dst == mac) || (&dst));

 always @(posedge clk) begin
  // Shadow-bank configuration writes (always target ~active_bank)
  if (cfg_wr) begin
   if (cfg_addr[3:0] < 4'd4) begin
    case (cfg_addr[1:0])
     2'd0: desc[{~active_bank, cfg_addr[6:4]}]   <= cfg_data;
     2'd1: src_hi[{~active_bank, cfg_addr[6:4]}] <= cfg_data;
     2'd2: src_id[{~active_bank, cfg_addr[6:4]}] <= cfg_data;
     default: ;
    endcase
   end else if (cfg_addr[3:0] < 4'd14) begin
    rx_map[{~active_bank, cfg_addr[6:4], cfg_addr[3:0] - 4'd4}] <= cfg_data;
   end
  end

  if (swap_pulse) fill_valid <= 1'b0;

  // Synchronous BRAM reads
  map_word  <= rx_map[map_raddr];
  ctrl_byte <= control[{rd_ptr[2:0], ctrl_addr}];
  if (ctrl_pop && (fill != 4'd0)) rd_ptr <= rd_ptr + 4'd1;

  we   <= 1'b0;
  idx  <= addr;
  addr <= addr + 11'd1;

  case (state)
   IDLE: if (ava || avb) begin
    port  <= avb && (!ava || !port);
    addr  <= 0;
    tag   <= 1'b0;
    state <= PRIME;
   end
   PRIME: begin
    state <= HEADER;
    bin64 <= timestamp;
   end
   HEADER: begin
    // 6-cycle parallel-prefix 64-bit Gray -> binary decode
    case (idx)
     11'd0: bin64 <= bin64 ^ (bin64 >> 1);
     11'd1: bin64 <= bin64 ^ (bin64 >> 2);
     11'd2: bin64 <= bin64 ^ (bin64 >> 4);
     11'd3: bin64 <= bin64 ^ (bin64 >> 8);
     11'd4: bin64 <= bin64 ^ (bin64 >> 16);
     11'd5: bin64 <= bin64 ^ (bin64 >> 32);
     default: ;
    endcase
    if (idx < 11'd6) dst <= {dst[39:0], octet};
    else if (idx < 11'd12) src <= {src[39:0], octet};
    else if (idx == 11'd13 && ether[7:0] == 8'h81 && octet == 8'h00) tag <= 1'b1;
    else case (ix)
     11'd12, 11'd13: ether   <= {ether[7:0], octet};
     11'd14, 11'd15: version <= {octet, version[15:8]};
     11'd18, 11'd19: service <= {octet, service[15:8]};
     11'd20, 11'd21: sp      <= {octet, sp[15:8]};
     11'd22, 11'd23: dp      <= {octet, dp[15:8]};
     11'd24:         op      <= octet;
     11'd28, 11'd29, 11'd30, 11'd31: session <= {octet, session[31:8]};
     11'd40, 11'd41, 11'd42, 11'd43: st      <= {octet, st[31:8]};
     11'd44, 11'd45: span    <= {octet, span[15:8]};
     11'd46, 11'd47: sid     <= {octet, sid[15:8]};
     default: ;
    endcase
    if (ix == 11'd47) state <= CLASSIFY;
   end
   CLASSIFY: begin
    scan <= 0;
    if (!sg && !probe) begin
     state <= REJECT;
    end else if (sg && sp == 16'd1 && dp == 16'd1 && op == 8'd0) begin
     if (dst == mac && session == active_token && service == 16'h1001) state <= MATCH;
     else state <= REJECT;
    end else begin
     // All non-audio SoundGrid frames (including every sync.beacon) + 0x88B5 probes -> control FIFO
     if (fill == 4'd8 && !ctrl_pop) begin
      ctrl_drops <= ctrl_drops + 32'd1;
      state      <= FIN;
     end else begin
      addr  <= 0;
      copy  <= 1'b1;
      state <= SEEK;
     end
    end
   end
   MATCH: begin
    if (valid_desc(d) && match_mac && (span == {10'd0, fpp(d[3:2])}) && (plen == frame_len(d[3:2], d[9:4]))) begin
     if (d[9:4] == 6'd0) begin
      state <= FIN; // 0-ch clock stream
     end else if (ahead < 32'd4 || ahead > (32'd126 - {16'd0, span})) begin
      state <= REJECT;
     end else begin
      base   <= start;
      ch_idx <= 0;
      addr   <= tag ? 11'd52 : 11'd48;
      copy   <= 1'b0;
      si     <= 0;
      if (!fill_valid || scan == fill_stream) begin
       fill_valid  <= 1'b1;
       fill_stream <= scan;
       fill_err    <= ahead[15:0] - {9'd0, stream_lat};
      end
      state <= SEEK;
     end
    end else if (scan == 3'd7) begin
     state <= REJECT;
    end else begin
     scan <= scan + 3'd1;
    end
   end
   SEEK: state <= copy ? COPY : AUDIO;
   COPY: begin
    control[{wr_ptr[2:0], idx}] <= octet;
    if (idx == length - 11'd1) begin
     size[wr_ptr[2:0]]  <= {port, length};
     ts_lo[wr_ptr[2:0]] <= bin64[31:0];
     ts_hi[wr_ptr[2:0]] <= bin64[63:32];
     wr_ptr             <= wr_ptr + 4'd1;
     state              <= FIN;
    end
   end
   AUDIO: begin
    word_buf <= {octet, word_buf[31:8]};
    if (idx[1:0] == 2'd3) begin
     if (phys_ch < 8'd28) begin
      we        <= 1'b1;
      when_play <= base + {26'd0, si};
      channel   <= phys_ch[4:0];
     end
     if ({10'd0, si} + 16'd1 == span) begin
      ch_idx <= ch_idx + 6'd1;
      si     <= 0;
     end else begin
      si <= si + 6'd1;
     end
    end
    if (idx == length - 11'd1) begin
     accepted <= accepted + 32'd1;
     state    <= FIN;
    end
   end
   REJECT: begin
    rejected <= rejected + 32'd1;
    state    <= FIN;
   end
   FIN: state <= IDLE;
   default: state <= IDLE;
  endcase
 end
endmodule
