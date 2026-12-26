// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
module top(
 input fpgaclk,
 input PLL_OUT,
 input PLL_AUX,
 output PLL_IN,
 output PLL_nCS,
 output PLL_CCLK,
 output PLL_CDATA,
 input SPI_nCS,
 input SPI_CLK,
 input SPI_MOSI,
 output SPI_MISO,
 input MCU_PLL_nCS,
 input MCU_PA4,
 input MCU_PA2,
 output AD_MCLK,
 output AD_BCLK,
 output AD_FSYNC,
 input AD_DATA0,
 input AD_DATA1,
 input AD_DATA2,
 input AD_DATA3,
 output AD_nRESET,
 output DA_MCLK,
 output DA_BCLK,
 output DA_FSYNC,
 output DA_DATA0,
 output DA_DATA1,
 output DA_nRESET,
 output P16_A_TXP,
 output P16_A_TXM,
 output P16_B_TXP,
 output P16_B_TXM,
 output AES3_A_TXP,
 output AES3_A_TXM,
 output AES3_B_TXP,
 output AES3_B_TXM,
 output ADAT1_TX,
 output ADAT2_TX,
 output phy_rst_n_out,
 output phy_mdc_out,
 inout phy_mdio,
 output aes50a_rmii_clk_out,
 output aes50a_rmii_tx_en_out,
 output aes50a_rmii_txd_0_out,
 output aes50a_rmii_txd_1_out,
 input aes50a_rmii_crs_dv_in,
 input aes50a_rmii_rxd_0_in,
 input aes50a_rmii_rxd_1_in,
 input aes50a_clk1_rx_in,
 output aes50a_clk1_rx_nen_out,
 output aes50a_clk1_tx_en_out,
 output aes50a_clk1_tx_out,
 input aes50a_clk2_rx_in,
 output aes50a_clk2_rx_nen_out,
 output aes50a_clk2_tx_en_out,
 output aes50a_clk2_tx_out,
 output aes50b_rmii_clk_out,
 output aes50b_rmii_tx_en_out,
 output aes50b_rmii_txd_0_out,
 output aes50b_rmii_txd_1_out,
 input aes50b_rmii_crs_dv_in,
 input aes50b_rmii_rxd_0_in,
 input aes50b_rmii_rxd_1_in,
 input aes50b_clk1_rx_in,
 output aes50b_clk1_rx_nen_out,
 output aes50b_clk1_tx_en_out,
 output aes50b_clk1_tx_out,
 input aes50b_clk2_rx_in,
 output aes50b_clk2_rx_nen_out,
 output aes50b_clk2_tx_en_out,
 output aes50b_clk2_tx_out
);
 `include "regs.vh"

 wire clk_50MHz, sys, lock, done;
 wire clk = clk_50MHz;
 pll clocks(fpgaclk, sys, clk_50MHz, lock);
 cs2000 configure(clk, lock, PLL_nCS, PLL_CCLK, PLL_CDATA, done);

 // Shared PHY management (REG_PHY_MDIO): bit-banged MDIO + software reset hold.
 reg [3:0] phy_ctrl = 0;
 (* async_reg="true" *) reg [1:0] mdio_sync = 0;
 wire phy_run = done && !phy_ctrl[3];
 assign phy_rst_n_out = phy_run;
 assign phy_mdc_out   = phy_run && phy_ctrl[0];
 assign phy_mdio      = (phy_run && phy_ctrl[2]) ? phy_ctrl[1] : 1'bz;
 always @(posedge clk) mdio_sync <= {mdio_sync[0], phy_mdio};

 // Unused auxiliary ports held off / high-Z.
 assign {aes50a_clk1_rx_nen_out, aes50a_clk2_rx_nen_out, aes50b_clk1_rx_nen_out, aes50b_clk2_rx_nen_out} = 4'hf;
 assign {aes50a_clk1_tx_en_out, aes50a_clk1_tx_out, aes50a_clk2_tx_en_out, aes50a_clk2_tx_out,
         aes50b_clk1_tx_en_out, aes50b_clk1_tx_out, aes50b_clk2_tx_en_out, aes50b_clk2_tx_out} = 8'd0;
 assign {P16_A_TXP, P16_A_TXM, P16_B_TXP, P16_B_TXM, ADAT2_TX} = 5'd0;

 // Dual RMII pads pinned to ECP5 SIOLOGIC
 wire [2:0] ra, rb, ta, tb;
 pads ioa(clk,
  {aes50a_rmii_crs_dv_in, aes50a_rmii_rxd_1_in, aes50a_rmii_rxd_0_in}, ra,
  ta, {aes50a_rmii_tx_en_out, aes50a_rmii_txd_1_out, aes50a_rmii_txd_0_out},
  aes50a_rmii_clk_out);
 pads iob(clk,
  {aes50b_rmii_crs_dv_in, aes50b_rmii_rxd_1_in, aes50b_rmii_rxd_0_in}, rb,
  tb, {aes50b_rmii_tx_en_out, aes50b_rmii_txd_1_out, aes50b_rmii_txd_0_out},
  aes50b_rmii_clk_out);

 // Audio-domain 64-bit time base + ST_LOAD
 reg load_req = 0;
 reg [63:0] load_tick = 0;
 reg [31:0] load_val = 0;
 wire [9:0]  phase;
 wire [31:0] local_st, now;
 wire        tick, beat;
 wire [63:0] gray64;
 reg         dbl = 0;
 wire        dbl_aud;

 media_time media(PLL_OUT, clk, dbl, load_req, load_tick, load_val, phase, local_st, now, tick, beat, gray64, dbl_aud);

 // 6-stage pipelined Gray64 -> binary64 decoder for MCU REG_TICK_LO / REG_TICK_HI reads
 reg [63:0] g_s0 = 0, g_s1 = 0, g_s2 = 0, g_s3 = 0, g_s4 = 0, cur_tick = 0;
 reg [31:0] tick_lo_latch = 0, tick_hi_latch = 0;
 always @(posedge clk) begin
  g_s0     <= gray64 ^ (gray64 >> 1);
  g_s1     <= g_s0   ^ (g_s0   >> 2);
  g_s2     <= g_s1   ^ (g_s1   >> 4);
  g_s3     <= g_s2   ^ (g_s2   >> 8);
  g_s4     <= g_s3   ^ (g_s3   >> 16);
  cur_tick <= g_s4   ^ (g_s4   >> 32);
 end

 // TDM8 converter clocks (MCLK = BCLK = 256 x Fs; 12.288 MHz at 48 kHz and
 // 24.576 MHz at 96 kHz; FSYNC = Fs, high for 128 BCLK cells, 1 BCLK before ch0 MSB).
 assign AD_BCLK = dbl_aud ? phase[0] : phase[1];
 assign AD_MCLK = dbl_aud ? phase[0] : phase[1];
 assign DA_BCLK = dbl_aud ? phase[0] : phase[1];
 assign DA_MCLK = dbl_aud ? phase[0] : phase[1];
 reg fs = 0;
 always @(posedge PLL_OUT) begin
  if (dbl_aud ? (phase == 10'd509) : (phase == 10'd1019)) fs <= 1'b1;
  if (dbl_aud ? (phase == 10'd253) : (phase == 10'd507))  fs <= 1'b0;
 end
 assign AD_FSYNC = fs;
 assign DA_FSYNC = fs;

 // 100 MHz oversampled SPI slave bridged cleanly into 50 MHz net domain
 wire [14:0] rd_addr, wr_addr;
 wire [31:0] wd;
 wire        wr, tick_latch;
 reg  [31:0] rd = 0;
 spi_port bus(sys, clk, SPI_nCS, SPI_CLK, SPI_MOSI, SPI_MISO,
  rd_addr, rd, wr, wr_addr, wd, tick_latch);

 // Control registers
 reg [7:0]  ctrl = 8'h50; // default: Port A TX/RX enabled, beacon off, codec reset held
 reg [47:0] mac = 0;
 reg [31:0] step = NCO_STEP_NOMINAL;
 reg [31:0] trans_state = 0, trans_value = 0;
 reg [31:0] shadow_token = 0, active_token = 0;
 reg [31:0] act_st = 0;
 reg        act_armed = 0, act_now = 0, active_bank = 0, swap_pulse = 0;
 reg [15:0] swap_count = 0;
 reg        nreq = 0, greq = 0, sreq = 0;
 reg [4:0]  gain_index = 0;
 reg [23:0] goal = 24'd1048576, delta = 0, shadow_gain = 24'd1048576;

 nco osc(sys, nreq, step, PLL_IN);

 // Double-buffered RX classifier & 8-slot control FIFO
 wire write_play;
 wire [31:0] play_at, incoming;
 wire [4:0]  dest;
 wire        fill_valid;
 wire [15:0] fill_err, rx_ctrl_status;
 wire [31:0] rx_ts_lo, rx_ts_hi;
 wire [31:0] bad_a, bad_b, drop_a, drop_b, rejected, accepted, ctrl_drops;
 wire [7:0]  ctrl_rx_byte;

 wire rx_cfg_wr = wr && (wr_addr[14:7] == 8'h03); // 0x0180..0x01FF
 receiver rx(
  clk, ctrl[6], ctrl[7], ra, rb, gray64, now, active_token, active_bank, swap_pulse, mac,
  rx_cfg_wr, wr_addr[6:0], wd,
  write_play, play_at, dest, incoming,
  fill_valid, fill_err,
  bad_a, bad_b, drop_a, drop_b, rejected, accepted,
  wr && (wr_addr == REG_RX_CTRL), rd_addr[10:0], ctrl_rx_byte,
  rx_ctrl_status, rx_ts_lo, rx_ts_hi, ctrl_drops
 );

 // 128 x 32 playback ring (valid + 3-bit generation + binary32 float)
 reg [35:0] ring[0:4095];
 reg [35:0] played = 0;
 integer ri;
 initial for (ri = 0; ri < 2048; ri = ri + 1) begin ring[ri] = 0; ring[ri + 2048] = 0; end
 reg [5:0] retire = 6'd32;
 reg [6:0] row = 0;
 wire [4:0] ch;
 wire [11:0] wa = write_play ? {play_at[6:0], dest} : {row, retire[4:0]};
 always @(posedge clk) begin
  if (tick) begin row <= now[6:0] - 7'd1; retire <= 0; end
  else if (!write_play && !retire[5]) retire <= retire + 6'd1;
  if (write_play || !retire[5])
   ring[wa] <= write_play ? {1'b1, play_at[9:7], incoming} : 36'd0;
 end
 always @(posedge PLL_OUT) played <= ring[{local_st[6:0], ch}];
 wire play_valid = played[35] && (played[34:32] == local_st[9:7]);

 // Audio engine and back-panel digital outputs (DAC 0..15, ADAT1 16..23, AES3 A/B 24..27).
 wire [23:0] meter, rendered;
 wire        snap_ack, tx_we, out_we;
 wire [31:0] fp, misses;
 (* async_reg="true" *) reg [1:0] enable = 0, ack = 0, aux = 0;
 reg codecs = 0;
 always @(posedge clk) codecs <= ctrl[3] && done;
 always @(posedge PLL_OUT) enable <= {enable[0], codecs};
 assign AD_nRESET = enable[1];
 assign DA_nRESET = enable[1];

 engine audio(
  PLL_OUT, clk, phase, dbl_aud, {AD_DATA3, AD_DATA2, AD_DATA1, AD_DATA0}, local_st, enable[1],
  played[31:0], play_valid && enable[1],
  greq, gain_index, goal, delta, sreq, rd_addr[6:0], meter, snap_ack,
  ch, fp, tx_we, out_we, rendered, misses
 );

 outputs back(
  PLL_OUT, phase, dbl_aud, local_st[0], out_we, ch, rendered,
  {DA_DATA1, DA_DATA0}, ADAT1_TX, AES3_A_TXP, AES3_B_TXP
 );
 assign AES3_A_TXM = ~AES3_A_TXP;
 assign AES3_B_TXM = ~AES3_B_TXP;

 // Shared control TX buffer + SFD sample_time patch metadata
 reg [7:0]  ctrl_ram[0:2047];
 reg [7:0]  cb = 0;
 reg        sending = 0, tx_link = 0, tx_patch_en = 0;
 reg [10:0] tx_bytes = 0, tx_patch_off = 0;
 wire [10:0] ia, ib;
 wire finish_a, finish_b;
 wire [31:0] lost_a, lost_b, sent_a, sent_b;

 always @(posedge clk) begin
  if (wr && (wr_addr[14:11] == 4'd2) && !sending) ctrl_ram[wr_addr[10:0]] <= wd[7:0];
  cb <= ctrl_ram[tx_link ? ib : ia];
  if (finish_a || finish_b) sending <= 1'b0;
  if (wr && (wr_addr == REG_TX_CTRL) && !sending && (wd[10:0] >= 11'd60) && (wd[10:0] <= 11'd1518)) begin
   sending      <= 1'b1;
   tx_link      <= wd[11];
   tx_bytes     <= wd[10:0];
   tx_patch_en  <= wd[15];
   tx_patch_off <= wd[26:16];
  end
 end

 wire tx_cfg_wr = wr && (wr_addr[14:7] == 8'h02); // 0x0100..0x017F
 tx_port #(.PORT(0)) porta(
  clk, PLL_OUT, ctrl[4], now, active_token, active_bank, swap_pulse, mac,
  tick, beat, ctrl[0], ctrl[1], ctrl[2], trans_state, trans_value,
  tx_cfg_wr, wr_addr[6:0], wd,
  tx_we, {local_st[5:0], ch}, fp,
  sending && !tx_link, tx_bytes, tx_patch_en, tx_patch_off, ia, cb, finish_a,
  ta, lost_a, sent_a
 );
 tx_port #(.PORT(1)) portb(
  clk, PLL_OUT, ctrl[5], now, active_token, active_bank, swap_pulse, mac,
  tick, beat, ctrl[0], ctrl[1], ctrl[2], trans_state, trans_value,
  tx_cfg_wr, wr_addr[6:0], wd,
  tx_we, {local_st[5:0], ch}, fp,
  sending && tx_link, tx_bytes, tx_patch_en, tx_patch_off, ib, cb, finish_b,
  tb, lost_b, sent_b
 );

 // Register read/write + atomic ACT_ST bank swap
 reg [31:0] miss_snap = 0;
 wire act_reached = ($signed(now - act_st) >= 0);

 always @(posedge clk) begin
  ack        <= {ack[0], snap_ack};
  aux        <= {aux[0], PLL_AUX};
  swap_pulse <= 1'b0;
  if (tick) begin
   miss_snap <= misses;
   if (act_now || (act_armed && act_reached)) begin
    active_bank  <= ~active_bank;
    active_token <= shadow_token;
    swap_count   <= swap_count + 16'd1;
    act_now      <= 1'b0;
    act_armed    <= 1'b0;
    swap_pulse   <= 1'b1;
   end
  end
  if (tick_latch) begin
   tick_lo_latch <= cur_tick[31:0];
   tick_hi_latch <= cur_tick[63:32];
  end

  if (wr) case (wr_addr)
   REG_CTRL:         ctrl <= wd[7:0];
   REG_MAC_HI:       mac[47:16] <= wd;
   REG_MAC_LO:       mac[15:0]  <= wd[15:0];
   REG_NCO_STEP:     if (wd >= NCO_STEP_MIN && wd <= NCO_STEP_MAX) begin step <= wd; nreq <= ~nreq; end
   REG_ST_LOAD_TLO:  load_tick[31:0]  <= wd;
   REG_ST_LOAD_THI:  load_tick[63:32] <= wd;
   REG_ST_LOAD_VAL:  begin load_val <= wd; load_req <= ~load_req; end
   REG_BEACON_TRANS: trans_state  <= wd;
   REG_BEACON_VAL:   trans_value  <= wd;
   REG_SHADOW_TOKEN: shadow_token <= wd;
   REG_ACT_ST:       act_st       <= wd;
   REG_ACT_CTRL:     begin
    if (wd[1]) begin act_now <= 1'b1; act_armed <= 1'b0; end
    else if (wd[0]) begin act_armed <= 1'b1; act_now <= 1'b0; end
    else begin act_armed <= 1'b0; act_now <= 1'b0; end
   end
   REG_GAIN_TARGET:  shadow_gain <= wd[23:0];
   REG_GAIN_COMMIT:  begin goal <= shadow_gain; delta <= wd[23:0]; gain_index <= wd[28:24]; greq <= ~greq; end
   REG_METER_CTRL:   if (sreq == ack[1]) sreq <= ~sreq;
   REG_PHY_MDIO:     phy_ctrl <= wd[3:0];
   REG_RATE:         dbl <= wd[0];
   default: ;
  endcase

  case (rd_addr)
   REG_ID:           rd <= REG_ID_MAGIC;
   REG_CTRL:         rd <= {13'd0, aux[1], lock, done, 8'd0, ctrl};
   REG_MAC_HI:       rd <= mac[47:16];
   REG_MAC_LO:       rd <= {16'd0, mac[15:0]};
   REG_NCO_STEP:     rd <= step;
   REG_TICK_LO:      rd <= tick_lo_latch;
   REG_TICK_HI:      rd <= tick_hi_latch;
   REG_ST_NOW:       rd <= now;
   REG_BEACON_TRANS: rd <= trans_state;
   REG_BEACON_VAL:   rd <= trans_value;
   REG_SHADOW_TOKEN: rd <= shadow_token;
   REG_ACT_ST:       rd <= act_st;
   REG_ACT_CTRL:     rd <= {swap_count, 14'd0, active_bank, act_armed};
   REG_METER_CTRL:   rd <= {30'd0, ack[1], sreq};
   REG_PHY_MDIO:     rd <= {26'd0, phy_run, mdio_sync[1], phy_ctrl};
   REG_RATE:         rd <= {31'd0, dbl};
   REG_RX_CTRL:      rd <= {16'd0, rx_ctrl_status};
   REG_RX_TS_LO:     rd <= rx_ts_lo;
   REG_RX_TS_HI:     rd <= rx_ts_hi;
   REG_TX_CTRL:      rd <= {31'd0, sending};
   REG_RX_FILL:      rd <= {fill_valid, 15'd0, fill_err};
   REG_ACTIVE_TOKEN: rd <= active_token;
   REG_CNT_BAD_A:    rd <= bad_a;
   REG_CNT_BAD_B:    rd <= bad_b;
   REG_CNT_DROP_A:   rd <= drop_a;
   REG_CNT_DROP_B:   rd <= drop_b;
   REG_CNT_RX_REJ:   rd <= rejected;
   REG_CNT_RX_ACC:   rd <= accepted;
   REG_CNT_TX_LOST_A: rd <= lost_a;
   REG_CNT_TX_LOST_B: rd <= lost_b;
   REG_CNT_CTRL_DROP: rd <= ctrl_drops;
   REG_CNT_MISSES:   rd <= miss_snap;
   default:
    if (rd_addr[14:7] == 8'h04)      rd <= {{8{meter[23]}}, meter}; // 0x0200..0x0243
    else if (rd_addr[14:11] == 4'd1) rd <= {24'd0, ctrl_rx_byte};   // 0x0800..0x0FFF
    else                             rd <= 32'd0;
  endcase
 end
endmodule
