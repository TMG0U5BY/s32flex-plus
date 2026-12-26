// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
// Per-PHY TX scheduler with:
// - double-buffered 8-stream table + 40-slot per-stream ch_map + active_token,
// - per-port TX gate and selectable beacon port (A or B),
// - short-period-first (fpp=8 > 16 > 32) priority RR,
// - control TX SFD sample_time patch (sync.03 t3) with live FCS calculation.
module tx_port #(parameter PORT = 0)(
 input clk,
 input aud,
 input tx_en,
 input [31:0] now,
 input [31:0] active_token,
 input active_bank,
 input swap_pulse,
 input [47:0] mac,
 input tick,
 input beat,
 input beacon_en,
 input beacon_vlan,
 input beacon_port,
 input [31:0] trans_state,
 input [31:0] trans_value,
 input cfg_wr,
 input [6:0] cfg_addr, // 8 streams x 16 words (0x100..0x17F -> [6:4]=stream, [3:0]=word)
 input [31:0] cfg_data,
 input sample_we,
 input [10:0] sample_addr,
 input [31:0] sample,
 input ctrl,
 input [10:0] ctrl_len,
 input ctrl_patch_en,
 input [10:0] ctrl_patch_off,
 output [10:0] ctrl_addr,
 input [7:0] ctrl_data,
 output reg ctrl_done,
 output reg [2:0] tx,
 output reg [31:0] lost,
 output reg [31:0] frames
);
 initial begin ctrl_done = 0; tx = 0; lost = 0; frames = 0; end
 `include "common.vh"

 reg [31:0] desc[0:15], dst_hi[0:15], dst_id[0:15];
 reg [31:0] due[0:7];
 reg [31:0] tx_map[0:255]; // 2 banks x 8 streams x 16 words (4 bytes/word = 40 ch slots)
 integer i;
 initial begin
  for (i = 0; i < 16; i = i + 1) begin desc[i] = 0; dst_hi[i] = 0; dst_id[i] = 0; end
  for (i = 0; i < 8; i = i + 1) due[i] = 0;
  for (i = 0; i < 256; i = i + 1) tx_map[i] = 32'hffffffff;
 end

 reg [7:0] waitq = 0, shortq = 0, midq = 0;
 wire [7:0] eligible_queue = (|shortq) ? shortq : ((|midq) ? midq : waitq);
 reg [2:0] scan = 0, rr = 0, cur_stream = 0;

 reg [31:0] stamp = 0, base = 0, beat_stamp = 0, session = 0, transition = 0, value = 0;
 reg beacon_pending = 0;
 reg [47:0] dst = 0, src = 0;
 reg [15:0] sid = 0;
 reg [5:0]  size = 0, ch_idx = 0, si = 0;
 reg beacon = 0, raw = 0, tagged_b = 0, empty = 0;
 reg p_en = 0;
 reg [10:0] p_off = 0;
 reg [31:0] patch_st = 0;
 reg [11:0] length = 0, pos = 0;
 reg [1:0]  dibit = 0;
 reg [5:0]  gap = 0;
 reg busy = 0;

 wire [31:0] d    = desc[{active_bank, rr}];
 wire [31:0] poll = desc[{active_bank, scan}];
 wire [5:0]  span = fpp(poll[3:2]);
 wire eligible    = tx_en && valid_desc(poll) && (poll[1] == PORT[0]) && ((now[5:0] & (span - 6'd1)) == 6'd0);

 // Replicated 64 x 32 audio history BRAM (written in PLL_OUT domain, read in 50 MHz net domain)
 reg [31:0] history[0:2047];
 reg [31:0] pcm = 0;
 reg [31:0] map_word = 32'hffffffff;
 wire [5:0] next_ch   = ch_idx + 6'd1;
 wire       prefetch  = busy && !raw && !beacon && !pos[11] && (pos >= 12'd48)
  && (pos[1:0] == 2'd3) && (si + 6'd1 == size) && (dibit >= 2'd1);
 wire [5:0] map_ch    = prefetch ? next_ch : ch_idx;
 wire [7:0] phys_ch   = map_word[map_ch[1:0] * 8 +: 8];
 wire [5:0] samp_si   = prefetch ? 6'd0 : si;

 always @(posedge aud) if (sample_we) history[sample_addr] <= sample;
 always @(posedge clk) begin
  map_word <= tx_map[{active_bank, cur_stream, map_ch[5:2]}];
  pcm      <= history[{base[5:0] + samp_si, phys_ch[4:0]}];
 end

 assign ctrl_addr = pos[10:0];
 wire [11:0] ix   = pos - (tagged_b ? 12'd4 : 12'd0);

 reg [7:0] octet;
 always @* begin
  octet = 8'd0;
  if (pos[11]) octet = (pos == 12'hfff) ? 8'hd5 : 8'h55;
  else if (raw) octet = 8'd0;
  else if (pos < 12'd6)  octet = dst[47 - pos[2:0] * 8 -: 8];
  else if (pos < 12'd12) octet = src[47 - (pos - 12'd6) * 8 -: 8];
  else if (tagged_b && pos < 12'd16) case (pos)
   12'd12: octet = 8'h81;
   12'd14: octet = 8'he0;
   default: octet = 8'd0;
  endcase
  else case (ix)
   12'd12: octet = 8'h89;
   12'd13: octet = 8'h08;
   12'd14, 12'd18: octet = 8'd1;
   12'd15: octet = 8'd5;
   12'd16: octet = beacon ? 8'd0 : 8'd3;
   12'd19: octet = beacon ? 8'd4 : 8'd16;
   12'd20, 12'd22: octet = beacon ? 8'd9 : 8'd1;
   12'd24: octet = beacon ? 8'd1 : 8'd0;
   12'd25: octet = beacon ? 8'd9 : 8'd0;
   default: if (beacon) begin
    case (ix)
     12'd36, 12'd37, 12'd38, 12'd39: octet = stamp[ix[1:0] * 8 +: 8];
     12'd52: octet = 8'h80;
     12'd53: octet = 8'hbb;
     12'd64, 12'd65, 12'd66, 12'd67: octet = session[ix[1:0] * 8 +: 8];
     12'd72: octet = 8'd1;
     12'd76, 12'd77, 12'd78, 12'd79: octet = transition[ix[1:0] * 8 +: 8];
     12'd80, 12'd81, 12'd82, 12'd83: octet = value[ix[1:0] * 8 +: 8];
     default: octet = 8'd0;
    endcase
   end else if (ix >= 12'd48) octet = 8'd0;
   else case (ix)
    12'd28, 12'd29, 12'd30, 12'd31: octet = session[ix[1:0] * 8 +: 8];
    12'd40, 12'd41, 12'd42, 12'd43: octet = stamp[ix[1:0] * 8 +: 8];
    12'd44: octet = {2'd0, size};
    12'd46: octet = sid[7:0];
    12'd47: octet = sid[15:8];
    default: octet = 8'd0;
   endcase
  endcase
 end

 reg [7:0]  outbyte = 0;
 reg [31:0] crc = 32'hffffffff;
 reg valid = 0, first = 0, fcs = 0;
 reg [1:0]  code = 0;
 wire [1:0] pair = outbyte[code * 2 +: 2];
 wire [1:0] data = fcs ? ~crc[1:0] : pair;
 reg [3:0]  walk = 0;
 reg [5:0]  edges = 0;
 wire start = !busy && (gap == 6'd0) && (walk == 4'd0) && !tick;

 always @(posedge clk) begin
  ctrl_done <= 1'b0;

  // Shadow-bank stream table writes (always target ~active_bank)
  if (cfg_wr) begin
   if (cfg_addr[3:0] < 4'd4) begin
    case (cfg_addr[1:0])
     2'd0: desc[{~active_bank, cfg_addr[6:4]}]   <= cfg_data;
     2'd1: dst_hi[{~active_bank, cfg_addr[6:4]}] <= cfg_data;
     2'd2: dst_id[{~active_bank, cfg_addr[6:4]}] <= cfg_data;
     default: ;
    endcase
   end else if (cfg_addr[3:0] < 4'd14) begin
    tx_map[{~active_bank, cfg_addr[6:4], cfg_addr[3:0] - 4'd4}] <= cfg_data;
   end
  end

  if (swap_pulse || !tx_en) begin
   waitq  <= 0;
   shortq <= 0;
   midq   <= 0;
  end

  if (beat && beacon_en && tx_en && (beacon_port == PORT[0])) begin
   beacon_pending <= 1'b1;
   beat_stamp     <= now;
  end
  if (!beacon_en || !tx_en || (beacon_port != PORT[0])) beacon_pending <= 1'b0;

  if (tick) begin
   scan <= 0;
   walk <= 4'd8;
   if (edges < 6'd32) edges <= edges + 6'd1;
  end else if (walk != 4'd0) begin
   walk <= walk - 4'd1;
   scan <= scan + 3'd1;
   if (eligible && (edges >= span)) begin
    if (waitq[scan]) lost <= lost + 32'd1;
    due[scan]    <= now - {26'd0, span};
    waitq[scan]  <= 1'b1;
    shortq[scan] <= (span == 6'd8);
    midq[scan]   <= (span == 6'd16);
   end
  end

  if (gap != 6'd0) gap <= gap - 6'd1;

  if (start && tx_en) begin
   rr <= rr + 3'd1;
   if ((beacon_pending && beacon_en) || ctrl || eligible_queue[rr]) begin
    busy     <= 1'b1;
    pos      <= 12'hff8;
    dibit    <= 0;
    src      <= mac;
    session  <= active_token;
    si       <= 0;
    ch_idx   <= 0;
    raw      <= 1'b0;
    beacon   <= 1'b0;
    tagged_b <= 1'b0;
    p_en     <= 1'b0;
    if (beacon_pending && beacon_en) begin
     beacon_pending <= 1'b0;
     beacon         <= 1'b1;
     tagged_b       <= beacon_vlan;
     dst            <= 48'hffffffffffff;
     length         <= beacon_vlan ? 12'd88 : 12'd84;
     stamp          <= beat_stamp;
     transition     <= trans_state;
     value          <= trans_value;
    end else if (ctrl) begin
     raw    <= 1'b1;
     length <= {1'b0, ctrl_len};
     p_en   <= ctrl_patch_en;
     p_off  <= ctrl_patch_off;
    end else begin
     waitq[rr]  <= 1'b0;
     shortq[rr] <= 1'b0;
     midq[rr]   <= 1'b0;
     cur_stream <= rr;
     base       <= due[rr];
     stamp      <= due[rr] + {26'd0, fpp(d[3:2])};
     dst        <= {dst_hi[{active_bank, rr}], dst_id[{active_bank, rr}][31:16]};
     sid        <= dst_id[{active_bank, rr}][15:0];
     size       <= fpp(d[3:2]);
     empty      <= (d[9:4] == 6'd0);
     length     <= frame_len(d[3:2], d[9:4]);
    end
   end
  end

  if (busy) begin
   dibit <= dibit + 2'd1;
   // Latch exact sample_time at SFD end (right before byte 0 enters the wire)
   if (pos == 12'hfff && dibit == 2'd3) patch_st <= now;
   if (dibit == 2'd3) begin
    pos <= pos + 12'd1;
    if (!pos[11] && (pos >= 12'd48) && (pos[1:0] == 2'd3)) begin
     if (si + 6'd1 == size) begin
      si     <= 0;
      ch_idx <= ch_idx + 6'd1;
     end else begin
      si <= si + 6'd1;
     end
    end
    if (pos == length + 12'd3) begin
     busy      <= 1'b0;
     gap       <= 6'd48;
     frames    <= frames + 32'd1;
     ctrl_done <= raw;
    end
   end
  end
 end

 reg [1:0]  delay_code = 0, octidx = 0;
 reg        delay_valid = 0, delay_pre = 0, delay_fcs = 0;
 reg [7:0]  header = 0;
 reg        raw_d = 0, payload_d = 0, mute_d = 0, patch_hit_d = 0;
 reg [1:0]  patch_byte_d = 0;

 wire in_patch = raw && p_en && !pos[11] && (pos[10:0] >= p_off) && (pos[10:0] < (p_off + 11'd4));
 wire [10:0] patch_rel = pos[10:0] - p_off;

 always @(posedge clk) begin
  delay_valid  <= busy;
  delay_code   <= dibit;
  delay_pre    <= pos[11];
  delay_fcs    <= !pos[11] && (pos >= length);
  header       <= octet;
  raw_d        <= raw && !pos[11];
  patch_hit_d  <= in_patch;
  patch_byte_d <= patch_rel[1:0];
  payload_d    <= !raw && !beacon && !pos[11] && (pos >= 12'd48);
  mute_d       <= empty || (phys_ch >= 8'd32);
  octidx       <= pos[1:0];

  if (delay_code == 2'd0) begin
   if (raw_d) begin
    outbyte <= patch_hit_d ? patch_st[patch_byte_d * 8 +: 8] : ctrl_data;
   end else if (payload_d) begin
    outbyte <= mute_d ? 8'd0 : pcm[octidx * 8 +: 8];
   end else begin
    outbyte <= header;
   end
  end

  valid <= delay_valid;
  code  <= delay_code;
  first <= delay_pre;
  fcs   <= delay_fcs;
  tx    <= valid ? {1'b1, data} : 3'd0;

  if (!valid || first) crc <= 32'hffffffff;
  else if (fcs)        crc <= crc >> 2;
  else                 crc <= crc2(crc, pair);
 end
endmodule
