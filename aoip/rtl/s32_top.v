// Copyright (c) 2026 S32 AoIP port contributors
// Portions from ATSB AoIP (PolyForm Noncommercial 1.0.0, Copyright (c) 2026
// Norman Alie and the OpenStagebox contributors) and S32 hardware facts from
// s32flex-plus (PolyForm) and OpenAudioFPGA/OpenStagebox (GPL-3.0 facts only).
//
// S32 ECP5 top: 32 inputs (AD_DATA0..3), 16 analog outputs (DA_DATA0..1),
// Port A only. No RISC-V CPU; the S32 GD32F303 talks to the registers over
// SPI. All converter/PHY/digital outputs are held safe until the MCU sets the
// release bits in R_CLKCTL (bit 3 converters, bit 4 PHY).
module top #(
    parameter RXPHASE = 1,
    parameter GATE = 16000000,
    parameter SIM = 0
)(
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
`ifdef SIM
    , input sim_clk100, input sim_clk16
`endif
);

    // ---------------------------------------------------------------- clocks
    wire clk100, clk50, clk16, locked;
`ifdef SIM
    assign clk100 = sim_clk100;
    assign clk16 = sim_clk16;
    reg clk50r = 0;
    always @(posedge clk100) clk50r <= ~clk50r;
    assign clk50 = clk50r;
    assign locked = 1'b1;
`else
    wire clk100_i, clk50_i;
    (* FREQUENCY_PIN_CLKI = "16" *)
    (* FREQUENCY_PIN_CLKOP = "100" *)
    (* FREQUENCY_PIN_CLKOS = "50" *)
    (* ICP_CURRENT = "12" *) (* LPF_RESISTOR = "8" *)
    (* MFG_ENABLE_FILTEROPAMP = "1" *) (* MFG_GMCREF_SEL = "2" *)
    EHXPLLL #(
        .PLLRST_ENA("DISABLED"), .INTFB_WAKE("DISABLED"),
        .STDBY_ENABLE("DISABLED"), .DPHASE_SOURCE("DISABLED"),
        .OUTDIVIDER_MUXA("DIVA"), .OUTDIVIDER_MUXB("DIVB"),
        .OUTDIVIDER_MUXC("DIVC"), .OUTDIVIDER_MUXD("DIVD"),
        .CLKI_DIV(4), .CLKOP_ENABLE("ENABLED"), .CLKOP_DIV(6),
        .CLKOP_CPHASE(2), .CLKOP_FPHASE(0),
        .CLKOS_ENABLE("ENABLED"), .CLKOS_DIV(12),
        .CLKOS_CPHASE(2), .CLKOS_FPHASE(0),
        .FEEDBK_PATH("CLKOP"), .CLKFB_DIV(25)
    ) pll_i (
        .RST(1'b0), .STDBY(1'b0), .CLKI(fpgaclk),
        .CLKOP(clk100_i), .CLKOS(clk50_i),
        .CLKOS2(), .CLKOS3(), .CLKFB(clk100_i), .CLKINTFB(),
        .PHASESEL0(1'b0), .PHASESEL1(1'b0), .PHASEDIR(1'b1),
        .PHASESTEP(1'b1), .PHASELOADREG(1'b1), .PLLWAKESYNC(1'b0),
        .ENCLKOP(1'b0), .LOCK(locked), .ENCLKOS(), .ENCLKOS2(),
        .ENCLKOS3(), .INTLOCK(), .REFCLK()
    );
    assign clk100 = clk100_i;
    assign clk50 = clk50_i;
    assign clk16 = fpgaclk;
`endif

    // Reset of the 16 MHz register block, released a few cycles after lock.
    reg [3:0] rstc = 0;
    always @(posedge clk16) begin
        if (!locked) rstc <= 0;
        else if (!rstc[3]) rstc <= rstc + 1'b1;
    end
    wire resetn16 = rstc[3];

    // ---------------------------------------------------------------- PLL reference / CS2000
    wire [17:0] rate;
    wire [23:0] trim;
    wire [4:0] clkctl;
    wire [55:0] ref_step;
    wire wclk, tick;
    wire [31:0] st;
    wire [8:0] cyc;
    s32_refclk refclk (.clk100(clk100), .enable(locked), .step16(ref_step), .ref64(PLL_IN));
    wire cs_done;
    s32_cs2000 cs2000 (.clk(clk50), .ready(locked), .cs_n(PLL_nCS),
                       .cclk(PLL_CCLK), .cdata(PLL_CDATA), .done(cs_done));

    wire pll_clk = PLL_OUT;

    // Heartbeat of PLL_OUT in the 16 MHz domain: a stopped PLL drops the
    // converter release, so the converters go back to reset.
    reg [7:0] pdiv = 0;
    always @(posedge pll_clk) pdiv <= pdiv + 1'b1;
    (* async_reg = "true" *) reg [2:0] pb_s = 0;
    reg [9:0] ptime = 0;
    reg pll_ok = 0;
    always @(posedge clk16) begin
        pb_s <= {pb_s[1:0], pdiv[7]};
        if (!locked) begin ptime <= 0; pll_ok <= 0; end
        else if (pb_s[1] != pb_s[2]) begin ptime <= 0; pll_ok <= 1; end
        else if (ptime != 10'h3FF) ptime <= ptime + 1'b1;
        else pll_ok <= 0;
    end

    wire converters_released = clkctl[3] & locked & pll_ok;
    wire phy_release = clkctl[4] & locked;
    assign AD_nRESET = converters_released;
    assign DA_nRESET = converters_released;
    assign phy_rst_n_out = phy_release;

    // ---------------------------------------------------------------- RMII pads and clock
    reg tgl = 0;
    always @(posedge clk100) tgl <= ~tgl;
    reg rclk0 = 0;
    always @(posedge clk100) rclk0 <= ~tgl;
    assign aes50a_rmii_clk_out = rclk0;
    assign aes50b_rmii_clk_out = rclk0;

    // Auxiliary/transceiver pins held safe: inputs off, transmit off.
    assign {aes50a_clk1_rx_nen_out, aes50a_clk2_rx_nen_out,
            aes50b_clk1_rx_nen_out, aes50b_clk2_rx_nen_out} = 4'hf;
    assign {aes50a_clk1_tx_en_out, aes50a_clk1_tx_out, aes50a_clk2_tx_en_out, aes50a_clk2_tx_out,
            aes50b_clk1_tx_en_out, aes50b_clk1_tx_out, aes50b_clk2_tx_en_out, aes50b_clk2_tx_out} = 8'd0;
    assign {P16_A_TXP, P16_A_TXM, P16_B_TXP, P16_B_TXM, ADAT1_TX, ADAT2_TX} = 6'd0;
    assign aes50b_rmii_tx_en_out = 1'b0;
    assign aes50b_rmii_txd_0_out = 1'b0;
    assign aes50b_rmii_txd_1_out = 1'b0;

    // Input pins that are not used are sampled so they are not left
    // floating; the values are unused.
    (* keep *) reg [5:0] unused_in = 0;
    always @(posedge clk16)
        unused_in <= {MCU_PLL_nCS, MCU_PA4, MCU_PA2,
                      aes50b_rmii_crs_dv_in, aes50b_rmii_rxd_0_in, aes50b_rmii_rxd_1_in};

    // ---------------------------------------------------------------- RMII receive
    wire [1:0] rxphase;
    wire rx_en;
    wire [2:0] s0;
    wire [3:0] p0;
    rmii_in #(.PHASE(RXPHASE)) ia (
        .clk(clk100), .tgl(tgl),
        .pad({1'b0, aes50a_rmii_crs_dv_in, aes50a_rmii_rxd_1_in, aes50a_rmii_rxd_0_in}),
        .phase(rxphase), .en(rx_en), .s(s0), .raw(p0)
    );

    wire [47:0] mac;
    wire [15:0] n_good, n_bad, n_lost, n_sent;
    wire rx_avail, rx_pop, tx_we, tx_send, tx_busy;
    wire [10:0] rx_len, tx_len;
    wire [31:0] rx_ts, rx_data, tx_data;
    wire [8:0] rx_tc, rx_addr, tx_addr;
    wire sfd, f_start, f_stb, f_end, f_ok, want, low, for_clock, us, group, udp;
    wire [11:0] f_at, f_len;
    wire [7:0] f_b;
    wire [15:0] uport;

    eth_rx erx (.clk(clk100), .en(rx_en), .dv(s0[2]), .d(s0[1:0]),
                .sfd(sfd), .start(f_start), .stb(f_stb), .at(f_at), .b(f_b),
                .f_end(f_end), .f_ok(f_ok), .f_len(f_len));
    rx_filter flt (.clk(clk100), .start(f_start), .stb(f_stb), .at(f_at), .b(f_b),
                   .mac(mac), .want(want), .low(low), .clock(for_clock),
                   .us(us), .group(group), .udp(udp), .port(uport));
    eth_rxq rxq (.clk(clk100), .sfd(sfd), .start(f_start), .stb(f_stb), .at(f_at),
                 .b(f_b), .f_end(f_end), .f_ok(f_ok), .f_len(f_len),
                 .want(want), .low(low), .clock(for_clock),
                 .n_good(n_good), .n_bad(n_bad), .n_lost(n_lost),
                 .cclk(clk16), .st(st), .cyc(cyc), .avail(rx_avail),
                 .len(rx_len), .ts(rx_ts), .tc(rx_tc),
                 .raddr(rx_addr), .rdata(rx_data), .pop(rx_pop));

    reg [15:0] n_crc = 0;
    reg [7:0] n_start = 0;
    reg [4:0] idle = 0;
    always @(posedge clk100) begin
        if (f_end & f_ok) n_crc <= n_crc + 1'b1;
        if (rx_en) begin
            if (s0[2]) idle <= 0; else if (!idle[4]) idle <= idle + 1'b1;
            if (s0[2] & idle[4]) n_start <= n_start + 1'b1;
        end
    end

    // ---------------------------------------------------------------- RMII transmit
    wire a_hold, q_idle, q_txen, a_txen;
    wire [1:0] q_txd, a_txd;
    eth_txq txq (.cclk(clk16), .we(tx_we), .waddr(tx_addr), .wdata(tx_data),
                 .send(tx_send), .len(tx_len), .stamp(10'd0),
                 .busy(tx_busy), .mt(32'd0), .mtt(1'b0),
                 .clk(clk100), .en(tgl), .hold(a_hold), .idle(q_idle),
                 .txen(q_txen), .txd(q_txd), .n_sent(n_sent));
    reg txen0 = 0;
    reg [1:0] txd0 = 0;
    always @(posedge clk100) if (tgl) begin
        txen0 <= q_txen | a_txen;
        txd0 <= q_txd | a_txd;
    end
    assign aes50a_rmii_tx_en_out = txen0;
    assign aes50a_rmii_txd_0_out = txd0[0];
    assign aes50a_rmii_txd_1_out = txd0[1];

    // ---------------------------------------------------------------- MDIO (PHY 0 and 3)
    wire mdo, mdoe, mdi, mdio_mdc;
    wire [255:0] phy_regs;
    wire [7:0] rounds;
    wire [1:0] phy_link;
    wire init_done, init_mdc, init_mdo, init_mdoe;
    wire poll_mdc, poll_mdo, poll_mdoe;
    // First remove KSZ8081 broadcast mode on both PHYs, then poll them.
`ifdef SIM
    localparam integer MDIO_WAIT = 2000;      // short wait in simulation only
`else
    localparam integer MDIO_WAIT = 2000000;   // 20 ms after PHY reset
`endif
    mdio_init #(.WAIT_CYCLES(MDIO_WAIT)) mi (
        .clk(clk100), .run(phy_release), .done(init_done),
        .mdc(init_mdc), .mdo(init_mdo), .mdoe(init_mdoe));
    assign mdio_mdc = init_done ? poll_mdc : init_mdc;
    assign mdo = init_done ? poll_mdo : init_mdo;
    assign mdoe = init_done ? poll_mdoe : init_mdoe;
    assign phy_mdio = (phy_release && mdoe) ? mdo : 1'bz;
    assign mdi = phy_mdio;
    mdio_poll #(.PHY0_ADDR(5'd0), .PHY1_ADDR(5'd3)) mp (
        .clk(clk100), .enable(phy_release & init_done),
        .mdc(poll_mdc), .mdo(poll_mdo), .mdoe(poll_mdoe), .mdi(mdi),
        .regs(phy_regs), .rounds(rounds), .link(phy_link)
    );
    assign phy_mdc_out = mdio_mdc & phy_release;
    reg [5:0] speed = 0;
    always @(posedge clk16)
        speed <= {phy_regs[16*15 +: 3], phy_regs[16*7 +: 3]};

    // ---------------------------------------------------------------- registers / queues
    wire [767:0] adc_v;
    wire [383:0] aud_dac;
    wire adc_new;
    wire [15:0] adda_frames;
    wire adda_seat;
    wire [7:0] dac_cell;
    wire [15:0] adc_spare;
    wire mcu_run;
    wire [3:0] led;
    wire aud_we, aud_re;
    wire [4:0] aud_a;
    wire [31:0] aud_wd, aud_rd;
    wire aud_busy;
    wire pre_ok;
    wire [31:0] pll_mon_m;
    wire [2:0] clkctl_r;
    wire [17:0] rate_r;
    wire [23:0] trim_r;
    wire [47:0] mac_r;
    wire [31:0] st_r;

    // Converter frame heartbeat in the 16 MHz domain: at least one TDM
    // frame every 100 us (1600 clk16 cycles). The outputs may only open
    // while R_MCU_RUN is set and the converter frames are alive.
    reg [10:0] aw = 11'h7FF;
    always @(posedge clk16) if (adc_new) aw <= 0; else if (aw != 11'h7FF) aw <= aw + 1'b1;
    wire adda_alive = aw < 11'd1600;
    wire run = mcu_run & adda_alive;

    // Extra control bits from R_CLKCTL are inside s32_regs.
    s32_regs #(.RXPHASE(RXPHASE), .CLK_HZ(16000000)) regs (
        .clk16(clk16), .resetn16(resetn16), .clk_spi(clk100),
        .spi_cs(SPI_nCS), .spi_sck(SPI_CLK), .spi_mosi(SPI_MOSI), .spi_miso(SPI_MISO),
        .rx_avail(rx_avail), .rx_len(rx_len), .rx_ts(rx_ts), .rx_tc(rx_tc),
        .rx_addr(rx_addr), .rx_data(rx_data), .rx_pop(rx_pop),
        .tx_we(tx_we), .tx_addr(tx_addr), .tx_data(tx_data),
        .tx_send(tx_send), .tx_len(tx_len), .tx_busy(tx_busy), .tx_on(q_txen),
        .link_raw(phy_link), .speed(speed), .counters({n_lost, n_good}),
        .pll_mon(pll_mon_m),
        .rx_check({n_start, n_bad[7:0], n_crc}),
        .tick(tick), .st(st), .cyc(cyc),
        .aud_we(aud_we), .aud_re(aud_re), .aud_a(aud_a), .aud_wd(aud_wd), .aud_rd(aud_rd),
        .rate(rate), .trim(trim), .clkctl(clkctl), .wclk(wclk),
        .mcu_run(mcu_run), .led(led), .rxphase(rxphase), .adda_seat(adda_seat),
        .mac(mac),
        .adda_frames(adda_frames), .dac_cell(dac_cell), .adc_spare(adc_spare),
        .dna(57'd0), .dna_done(1'b0), .pre_ok(pre_ok), .ref_step(ref_step)
    );

    // ---------------------------------------------------------------- audio PLL monitor
    pll_mon #(.GATE(GATE)) pm (.clk(clk16), .pll_out(pll_clk), .wclk(wclk), .mon(pll_mon_m));

    // ---------------------------------------------------------------- converters
    wire ad_mclk, ad_bclk, ad_fs, da_dout, da_dout1;
    wire da_out = converters_released ? da_dout : 1'b0;
    wire da_out1 = converters_released ? da_dout1 : 1'b0;
    assign AD_MCLK = ad_mclk; assign AD_BCLK = ad_bclk; assign AD_FSYNC = ad_fs;
    assign DA_MCLK = ad_mclk; assign DA_BCLK = ad_bclk; assign DA_FSYNC = ad_fs;
    assign DA_DATA0 = da_out;
    assign DA_DATA1 = da_out1;

    reg tick_d = 0;
    always @(posedge clk16) tick_d <= tick;

    adda ad (
        .aclk(pll_clk), .dbl(clkctl[2]), .cfg(8'h0B),
        .mclk(ad_mclk), .bclk(ad_bclk), .fs(ad_fs), .dout(da_dout), .dout1(da_dout1),
        .din(AD_DATA0), .din1(AD_DATA1), .din2(AD_DATA2), .din3(AD_DATA3),
        .c16(clk16), .hold(aud_busy), .adc(adc_v), .adc_new(adc_new),
        .dac(aud_dac), .dac_upd(tick_d), .frames(adda_frames),
        .seat_t(adda_seat), .mute(~run),
        .dac_cell(dac_cell), .spare_n(adc_spare)
    );

    // ---------------------------------------------------------------- audio path
    wire [95:0] aud_aes;
    wire [1:0] aes_rate;
    audio au (
        .c16(clk16), .tick(tick), .st(st), .rate(rate),
        .reg_we(aud_we), .reg_re(aud_re), .reg_a(aud_a), .reg_wd(aud_wd), .reg_rd(aud_rd),
        .adc(adc_v), .dac(aud_dac), .aes(aud_aes), .aes_rate(aes_rate),
        .busy(aud_busy), .trims(pre_ok),
        .clk(clk100),
        .rx_start(f_start), .rx_stb(f_stb), .rx_at(f_at), .rx_b(f_b),
        .rx_end(f_end), .rx_ok(f_ok), .rx_len(f_len),
        .rx_us(us), .rx_group(group), .rx_udp(udp), .rx_port(uport),
        .tx_en(tgl), .txq_idle(q_idle), .tx_hold(a_hold),
        .txen(a_txen), .txd(a_txd)
    );

    // The S32 has 16 analog outputs on DA_DATA0..1; AES3 and ADAT transmit
    // pins are not used and stay low.
    assign AES3_A_TXP = 1'b0;
    assign AES3_A_TXM = 1'b0;
    assign AES3_B_TXP = 1'b0;
    assign AES3_B_TXM = 1'b0;

endmodule
