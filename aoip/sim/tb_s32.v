`timescale 1ns/1ps
// Copyright (c) 2026 S32 AoIP port contributors
// Phase 1 S32 top bench: safe state, SPI register bridge, PHY/MDIO, converter
// release, TDM clocks at 48 kHz and 96 kHz, RX window, TX frames/FCS, SPI
// aborts and safe drop.
module tb_s32;
    reg clk100 = 0, clk16 = 0;
    always #5 clk100 = ~clk100;
    always #31.25 clk16 = ~clk16;

    // PLL model: 8 x PLL_IN (CS2000 ratio 8.0), output 512 x Fs.
    wire pll_in, pll_out;
    reg pll_out_r = 0;
    realtime tp = 0, avg = 0, per = 0;
    always @(posedge pll_in) begin
        if (tp != 0) begin
            if (avg == 0) avg = $realtime - tp;
            else avg = avg + ($realtime - tp - avg) / 32.0;
            per = avg / 16.0;
        end
        tp = $realtime;
    end
    always begin
        if (per > 0) begin #(per) pll_out_r = ~pll_out_r; end
        else #100;
    end
    assign pll_out = pll_out_r;

    wire pll_ncs, pll_cclk, pll_cdata;
    reg spi_ncs = 1, spi_clk = 0, spi_mosi = 0;
    wire spi_miso;
    wire ad_mclk, ad_bclk, ad_fsync, da_mclk, da_bclk, da_fsync, da_data0, da_data1;
    wire ad_nreset, da_nreset, phy_rst, phy_mdc, phy_mdio;
    wire aes_a_p, aes_a_n, aes_b_p, aes_b_n;
    wire rmii_a_clk, rmii_a_txen, rmii_a_txd0, rmii_a_txd1;
    wire rmii_b_clk, rmii_b_txen, rmii_b_txd0, rmii_b_txd1;
    wire p16a_p, p16a_n, p16b_p, p16b_n, adat1, adat2;
    reg [1:0] rxd = 0; reg dv = 0;
    pullup(phy_mdio);

    // PHY models at MDIO 0 and 3, both with link.
    phy_model #(.ADDR(0)) phy0 (.nrst(phy_rst), .mdc(phy_mdc), .mdio(phy_mdio), .link(1'b1));
    phy_model #(.ADDR(3)) phy3 (.nrst(phy_rst), .mdc(phy_mdc), .mdio(phy_mdio), .link(1'b1));

    // RMII source, as in the SD16 bench: PHY data 13 ns after the delayed clock.
    reg pclk = 0, phyc = 0, pen = 0;
    wire pdv; wire [1:0] pd; wire over;
    always @(clk100) pclk <= #8.3 clk100;
    always @(rmii_a_clk) phyc <= #8.3 rmii_a_clk;
    always @(negedge pclk) pen <= phyc;
    rmii_player src (.clk(pclk), .en(pen), .quiet(1'b1), .dv(pdv), .d(pd), .sfd(), .over(over));
    always @(pdv or pd) begin dv <= #13 pdv; rxd <= #13 pd; end

    top #(.RXPHASE(1), .GATE(16000)) dut (
        .fpgaclk(1'b0), .PLL_OUT(pll_out), .PLL_AUX(1'b0),
        .PLL_IN(pll_in), .PLL_nCS(pll_ncs), .PLL_CCLK(pll_cclk), .PLL_CDATA(pll_cdata),
        .SPI_nCS(spi_ncs), .SPI_CLK(spi_clk), .SPI_MOSI(spi_mosi), .SPI_MISO(spi_miso),
        .MCU_PLL_nCS(1'b1), .MCU_PA4(1'b1), .MCU_PA2(1'b1),
        .AD_MCLK(ad_mclk), .AD_BCLK(ad_bclk), .AD_FSYNC(ad_fsync),
        .AD_DATA0(1'b0), .AD_DATA1(1'b0), .AD_DATA2(1'b0), .AD_DATA3(1'b0),
        .AD_nRESET(ad_nreset),
        .DA_MCLK(da_mclk), .DA_BCLK(da_bclk), .DA_FSYNC(da_fsync),
        .DA_DATA0(da_data0), .DA_DATA1(da_data1), .DA_nRESET(da_nreset),
        .P16_A_TXP(p16a_p), .P16_A_TXM(p16a_n), .P16_B_TXP(p16b_p), .P16_B_TXM(p16b_n),
        .AES3_A_TXP(aes_a_p), .AES3_A_TXM(aes_a_n), .AES3_B_TXP(aes_b_p), .AES3_B_TXM(aes_b_n),
        .ADAT1_TX(adat1), .ADAT2_TX(adat2),
        .phy_rst_n_out(phy_rst), .phy_mdc_out(phy_mdc), .phy_mdio(phy_mdio),
        .aes50a_rmii_clk_out(rmii_a_clk), .aes50a_rmii_tx_en_out(rmii_a_txen),
        .aes50a_rmii_txd_0_out(rmii_a_txd0), .aes50a_rmii_txd_1_out(rmii_a_txd1),
        .aes50a_rmii_crs_dv_in(dv), .aes50a_rmii_rxd_0_in(rxd[0]), .aes50a_rmii_rxd_1_in(rxd[1]),
        .aes50a_clk1_rx_in(1'b0), .aes50a_clk1_rx_nen_out(), .aes50a_clk1_tx_en_out(), .aes50a_clk1_tx_out(),
        .aes50a_clk2_rx_in(1'b0), .aes50a_clk2_rx_nen_out(), .aes50a_clk2_tx_en_out(), .aes50a_clk2_tx_out(),
        .aes50b_rmii_clk_out(rmii_b_clk), .aes50b_rmii_tx_en_out(rmii_b_txen),
        .aes50b_rmii_txd_0_out(rmii_b_txd0), .aes50b_rmii_txd_1_out(rmii_b_txd1),
        .aes50b_rmii_crs_dv_in(1'b0), .aes50b_rmii_rxd_0_in(1'b0), .aes50b_rmii_rxd_1_in(1'b0),
        .aes50b_clk1_rx_in(1'b0), .aes50b_clk1_rx_nen_out(), .aes50b_clk1_tx_en_out(), .aes50b_clk1_tx_out(),
        .aes50b_clk2_rx_in(1'b0), .aes50b_clk2_rx_nen_out(), .aes50b_clk2_tx_en_out(), .aes50b_clk2_tx_out(),
        .sim_clk100(clk100), .sim_clk16(clk16)
    );

    // Capture port A RMII transmit frames (preamble stripped, FCS included).
    rmii_writer #(.FILE("sent.txt")) txw (
        .clk(rmii_a_clk), .en(1'b1), .txen(rmii_a_txen), .txd({rmii_a_txd1, rmii_a_txd0})
    );

    integer failures = 0;
    task fail(input [8*80-1:0] msg);
        begin
            failures = failures + 1;
            $display("FAIL: %0s at %0t", msg, $time);
        end
    endtask
    task expect(input cond, input [8*80-1:0] msg);
        begin if (!cond) fail(msg); end
    endtask

    // SPI mode 0 at 12.5 MHz (80 ns period): 16-bit header + 32 data bits (write)
    // or 8 dummy + 32 data (single read). Burst: 16 dummy bits then 32 bits per word.
    reg miso_bit;
    task spi_bit(input bitout);
        begin
            spi_mosi = bitout;
            #20 spi_clk = 1;
            #20 miso_bit = spi_miso;
            #20 spi_clk = 0;
            #20;
        end
    endtask
    reg [31:0] spi_buf [0:511];
    reg [31:0] spi_wbuf [0:511];
    task spi_write_burst(input [13:0] addr, input integer words);
        integer i, w, b;
        begin
            spi_ncs = 0; #100;
            // header: write (0), burst (1), 14-bit address
            spi_bit(1'b0); spi_bit(1'b1);
            for (i = 13; i >= 0; i = i - 1) spi_bit(addr[i]);
            for (w = 0; w < words; w = w + 1)
                for (b = 31; b >= 0; b = b - 1) spi_bit(spi_wbuf[w][b]);
            spi_ncs = 1; #200;
        end
    endtask
    task spi_read_burst(input [13:0] addr, input integer words);
        integer i, w, b;
        begin
            spi_ncs = 0; #100;
            // header: read (1), burst (1), 14-bit address
            spi_bit(1'b1); spi_bit(1'b1);
            for (i = 13; i >= 0; i = i - 1) spi_bit(addr[i]);
            for (i = 0; i < 16; i = i + 1) spi_bit(1'b0);
            for (w = 0; w < words; w = w + 1) begin
                spi_buf[w] = 32'h0;
                for (b = 31; b >= 0; b = b - 1) begin
                    spi_bit(1'b0);
                    spi_buf[w][b] = miso_bit;
                end
            end
            spi_ncs = 1; #200;
        end
    endtask
    task spi_abort_read(input [13:0] addr, input integer bits);
        integer i, b;
        begin
            spi_ncs = 0; #100;
            spi_bit(1'b1); spi_bit(1'b1);
            for (i = 13; i >= 0; i = i - 1) spi_bit(addr[i]);
            for (i = 0; i < 16; i = i + 1) spi_bit(1'b0);
            for (b = 0; b < bits; b = b + 1) spi_bit(1'b0);
            spi_ncs = 1; #200;
        end
    endtask
    task spi_abort_write(input [13:0] addr);
        integer i, b;
        begin
            spi_ncs = 0; #100;
            spi_bit(1'b0); spi_bit(1'b1);
            for (i = 13; i >= 0; i = i - 1) spi_bit(addr[i]);
            for (b = 0; b < 16; b = b + 1) spi_bit(1'b0);
            spi_ncs = 1; #200;
        end
    endtask
    task spi_abort_write_single(input [14:0] addr);
        integer i, b;
        begin
            spi_ncs = 0; #100;
            spi_bit(1'b0);
            for (i = 14; i >= 0; i = i - 1) spi_bit(addr[i]);
            for (b = 0; b < 16; b = b + 1) spi_bit(1'b0);
            spi_ncs = 1; #200;
        end
    endtask
    task spi_wr(input [14:0] addr, input [31:0] data);
        integer i;
        begin
            spi_ncs = 0; #200;
            for (i = 15; i >= 0; i = i - 1) begin if (i == 15) spi_bit(1'b0); else spi_bit(addr[i]); end
            for (i = 31; i >= 0; i = i - 1) spi_bit(data[i]);
            spi_ncs = 1; #300;
        end
    endtask
    reg [31:0] spi_rd;
    task spi_read(input [14:0] addr);
        integer i;
        begin
            spi_rd = 0;
            spi_ncs = 0; #200;
            // header: bit15 = 0 (read), bits14:0 = addr
            spi_bit(1'b1);
            for (i = 14; i >= 0; i = i - 1) spi_bit(addr[i]);
            // 8 dummy clocks
            for (i = 0; i < 8; i = i + 1) spi_bit(1'b0);
            // 32 data bits
            for (i = 31; i >= 0; i = i - 1) begin
                spi_bit(1'b0);
                spi_rd[i] = miso_bit;
            end
            spi_ncs = 1; #300;
        end
    endtask

    real tbper, tfper, tfhigh, tmper;
    task measure_clocks;
        realtime a, b, c;
        begin
            @(posedge ad_bclk); a = $realtime; @(posedge ad_bclk); b = $realtime; tbper = b - a;
            @(posedge ad_fsync); a = $realtime; @(negedge ad_fsync); c = $realtime; @(posedge ad_fsync); b = $realtime;
            tfper = b - a; tfhigh = c - a;
            @(posedge ad_mclk); a = $realtime; @(posedge ad_mclk); b = $realtime; tmper = b - a;
        end
    endtask

    task check_safe_all(input check_phy, input [8*40-1:0] where);
        begin
            expect(ad_nreset === 1'b0, "AD_nRESET not low");
            expect(da_nreset === 1'b0, "DA_nRESET not low");
            if (check_phy) expect(phy_rst === 1'b0, "PHY reset not low");
            expect(da_data0 === 1'b0, "DA_DATA0 not zero");
            expect(da_data1 === 1'b0, "DA_DATA1 not zero");
            expect(aes_a_p === 1'b0 && aes_a_n === 1'b0 && aes_b_p === 1'b0 && aes_b_n === 1'b0, "AES3 not zero");
            expect(p16a_p === 1'b0 && p16b_p === 1'b0 && adat1 === 1'b0 && adat2 === 1'b0, "P16/ADAT not zero");
            expect(rmii_a_txen === 1'b0 && rmii_b_txen === 1'b0, "RMII TX enable not low");
            expect(rmii_b_txd0 === 1'b0 && rmii_b_txd1 === 1'b0, "Port B TXD not zero");
            if (check_phy) expect(phy_mdc === 1'b0, "PHY MDC not low");
        end
    endtask

    reg [31:0] exp [0:511];
    integer i, len, timeout;
    reg [31:0] rd, rdit;
    real scale;

    initial begin
        $readmemh("frame_words.hex", exp);
        // wait for S32 register reset release
        wait (dut.resetn16 === 1'b1);
        repeat (30) @(posedge clk16);
        check_safe_all(1'b1, "power-up");

        spi_read(15'd17); expect(spi_rd === 32'h0, "R_CLKCTL read at power-up not 0");
        spi_read(15'd15); expect(spi_rd === 32'd48000, "R_RATE default not 48000");
        spi_read(15'd7);  expect(spi_rd === 32'h0, "R_MAC_LO default not 0");
        spi_read(15'd8);  expect(spi_rd === 32'h0, "R_MAC_HI default not 0");
        spi_read(15'd1);  // ms counter
        // MAC write / read back
        spi_wr(15'd7, 32'h123d5302);
        spi_wr(15'd8, 32'h00005634);
        spi_read(15'd7); expect(spi_rd === 32'h123d5302, "R_MAC_LO readback");
        spi_read(15'd8); expect(spi_rd === 32'h00005634, "R_MAC_HI readback");
        // Trim write / read back (positive and negative sign extension)
        spi_wr(15'd16, 32'h00001234);
        spi_read(15'd16); expect(spi_rd === 32'h00001234, "R_TRIM positive readback");
        spi_wr(15'd16, 32'h00ffffff);
        spi_read(15'd16); expect(spi_rd === 32'hffffffff, "R_TRIM negative sign extension");
        spi_wr(15'd16, 32'h0);
        // Sample rate write / read back
        spi_wr(15'd2, 32'd96000);
        spi_read(15'd15); expect(spi_rd === 32'd96000, "R_RATE write/read 96000");
        spi_wr(15'd2, 32'd48000);
        spi_read(15'd15); expect(spi_rd === 32'd48000, "R_RATE restore 48000");
        // ms counter is running
        spi_read(15'd1); rdit = spi_rd;
        repeat (17000) @(posedge clk16);
        spi_read(15'd1); expect(spi_rd > rdit, "R_MS did not count");

        // Release PHY only (bit 4).
        spi_wr(15'd17, 32'h00000010);
        spi_read(15'd17); expect(spi_rd === 32'h00000010, "R_CLKCTL PHY release readback");
        expect(phy_rst === 1'b1, "PHY reset not released");
        expect(ad_nreset === 1'b0 && da_nreset === 1'b0, "Converters released with PHY bit");
        check_safe_all(1'b0, "PHY released");
        // Wait for MDIO link on PHY 0 (address 0).
        timeout = 0;
        spi_rd = 0;
        while (!(spi_rd[0] === 1'b1 && spi_rd[1] === 1'b1) && timeout < 20000) begin
            spi_read(15'd3);
            timeout = timeout + 1;
        end
        expect(spi_rd[0] === 1'b1, "PHY 0 link did not come up");
        expect(spi_rd[1] === 1'b1, "PHY 3 link did not come up");
        $display("INFO: PHY link status %h after %0d polls", spi_rd, timeout);

        // Release converters (bit 3) too.
        spi_wr(15'd17, 32'h00000018);
        spi_read(15'd17); expect(spi_rd === 32'h00000018, "R_CLKCTL converter release readback");
        wait (ad_nreset === 1'b1 && da_nreset === 1'b1);
        #2000;
        expect(ad_nreset === 1'b1 && da_nreset === 1'b1, "Converter resets not released");
        // TDM clocks at 48 kHz: BCLK = 12.288 MHz (81.38 ns), FS = 48 kHz (20.833 us), 50% duty, MCLK = 12.288 MHz.
        measure_clocks;
        $display("INFO: 48k BCLK %0.3f ns FS %0.1f ns high %0.1f ns MCLK %0.3f ns", tbper, tfper, tfhigh, tmper);
        expect(tbper > 79.0 && tbper < 84.0, "48k BCLK period");
        expect(tfper > 20400.0 && tfper < 21250.0, "48k FSYNC period");
        expect(tfhigh > 10000.0 && tfhigh < 10800.0, "48k FSYNC high duty");
        expect(tmper > 79.0 && tmper < 84.0, "48k MCLK period");
        // Silent outputs while converters released but R_MCU_RUN is 0.
        expect(aes_a_p === 1'b0 && aes_a_n === 1'b0 && aes_b_p === 1'b0 && aes_b_n === 1'b0, "AES3 active before R_MCU_RUN");
        expect(da_data0 === 1'b0 && da_data1 === 1'b0, "DAC data not zero with no audio");
        // Converter frames are running.
        repeat (400) @(posedge clk16);
        spi_read(15'd21);
        expect(spi_rd[15:0] > 0, "R_ADDA frames did not count");
        spi_read(15'd31);
        expect(spi_rd[15:0] === 16'h0, "ADC spare bits counted with silent inputs");

        // 96 kHz: BCLK = 24.576 MHz (40.69 ns), FS 96 kHz (10.4167 us), MCLK 24.576 MHz (256 x Fs).
        spi_wr(15'd17, 32'h00000010); // drop converters, keep PHY
        wait (ad_nreset === 1'b0 && da_nreset === 1'b0);
        spi_wr(15'd2, 32'd96000);
        spi_wr(15'd17, 32'h0000001c); // converters + double speed + PHY
        wait (ad_nreset === 1'b1 && da_nreset === 1'b1);
        #100000;
        measure_clocks;
        $display("INFO: 96k BCLK %0.3f ns FS %0.1f ns high %0.1f ns MCLK %0.3f ns", tbper, tfper, tfhigh, tmper);
        expect(tbper > 38.5 && tbper < 43.0, "96k BCLK period");
        expect(tfper > 10200.0 && tfper < 10650.0, "96k FSYNC period");
        expect(tfhigh > 5000.0 && tfhigh < 5400.0, "96k FSYNC high duty");
        expect(tmper > 38.5 && tmper < 43.0, "96k MCLK period");
        // Back to 48 kHz and drop converters to a safe state while waiting for RX.
        spi_wr(15'd17, 32'h00000010);
        spi_wr(15'd2, 32'd48000);
        wait (ad_nreset === 1'b0 && da_nreset === 1'b0);
        check_safe_all(1'b0, "after converter drop");

        // Wait for the RMII frame prepared by s32_top_test.py (10 ms start).
        timeout = 0;
        while (dut.rx_avail !== 1'b1 && $time < 12000000) #10000;
        expect(dut.rx_avail === 1'b1, "RX frame did not arrive");
        spi_read(15'd4);
        len = spi_rd[10:0];
        expect(spi_rd[31] === 1'b1, "R_RX avail bit not 1");
        expect(len == 60, "RX frame length not 60");
        spi_read(15'd5);
        expect(spi_rd !== 32'h0, "RX timestamp zero");
        // Read frame words through the SPI RX burst window and compare.
        spi_read_burst(14'h0800, len / 4);
        for (i = 0; i < len / 4; i = i + 1) begin
            if (spi_buf[i] !== exp[i]) begin
                $display("FAIL: RX burst word %0d got %08x want %08x", i, spi_buf[i], exp[i]);
                failures = failures + 1;
            end
        end
        // Also read the first word with the legacy single-word path.
        spi_read(15'h0800);
        expect(spi_rd === exp[0], "RX single-word read after burst");
        // Pop the frame, check empty and counters.
        spi_wr(15'd4, 32'h0);
        repeat (20) @(posedge clk16);
        spi_read(15'd4);
        expect(spi_rd[31] === 1'b0, "RX avail not clear after pop");
        spi_read(15'd13);
        expect(spi_rd[15:0] > 0, "RX good counter zero");

        // Write 16 words through the SPI TX burst window and send a 60-byte frame.
        for (i = 0; i < 16; i = i + 1) spi_wbuf[i] = 32'h55aa55aa ^ i;
        spi_write_burst(14'h1000, 16);
        spi_wr(15'd6, 32'd60);
        timeout = 0;
        while (rmii_a_txen !== 1'b1 && timeout < 2000) begin #100; timeout = timeout + 1; end
        expect(rmii_a_txen === 1'b1, "RMII TX did not start");
        // wait until the queue is idle again
        timeout = 0;
        while (dut.tx_busy === 1'b1 && timeout < 2000) begin #1000; timeout = timeout + 1; end
        expect(dut.tx_busy === 1'b0, "TX queue did not finish");

        // A second, short frame: bytes past its length must be padded with zero
        // to 60 bytes, and its FCS must cover the padded frame.
        for (i = 0; i < 10; i = i + 1) spi_wbuf[i] = 32'h11223344 ^ i;
        spi_write_burst(14'h1000, 10);
        spi_wr(15'd6, 32'd37);
        timeout = 0;
        while (rmii_a_txen !== 1'b1 && timeout < 2000) begin #100; timeout = timeout + 1; end
        expect(rmii_a_txen === 1'b1, "RMII TX did not start for short frame");
        timeout = 0;
        while (dut.tx_busy === 1'b1 && timeout < 4000) begin #1000; timeout = timeout + 1; end
        expect(dut.tx_busy === 1'b0, "TX queue did not finish for short frame");

        // Long frame: 128 bytes, no padding.
        for (i = 0; i < 32; i = i + 1) spi_wbuf[i] = 32'h13579bdf ^ i;
        spi_write_burst(14'h1000, 32);
        spi_wr(15'd6, 32'd128);
        timeout = 0;
        while (rmii_a_txen !== 1'b1 && timeout < 2000) begin #100; timeout = timeout + 1; end
        expect(rmii_a_txen === 1'b1, "RMII TX did not start for long frame");
        timeout = 0;
        while (dut.tx_busy === 1'b1 && timeout < 4000) begin #1000; timeout = timeout + 1; end
        expect(dut.tx_busy === 1'b0, "TX queue did not finish for long frame");

        // Single-word TX write, then a 4-byte frame padded to 60 bytes.
        spi_wr(15'h1000, 32'hdeadbeef);
        spi_wr(15'd6, 32'd4);
        timeout = 0;
        while (rmii_a_txen !== 1'b1 && timeout < 2000) begin #100; timeout = timeout + 1; end
        expect(rmii_a_txen === 1'b1, "RMII TX did not start for single-word frame");
        timeout = 0;
        while (dut.tx_busy === 1'b1 && timeout < 4000) begin #1000; timeout = timeout + 1; end
        expect(dut.tx_busy === 1'b0, "TX queue did not finish for single-word frame");

        // SPI abort and mixed-transfer checks: leave a read or write in flight,
        // raise CS, and verify that the next transfer still works.
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI baseline before aborts");
        spi_abort_read(14'h0800, 0);
        repeat (20) @(posedge clk16);
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI read after header-only abort");
        spi_abort_read(14'h0800, 48);
        repeat (20) @(posedge clk16);
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI read after burst read abort");
        spi_abort_write(14'h1000);
        repeat (20) @(posedge clk16);
        expect(dut.regs.busy === 1'b0, "SPI busy stuck after aborted burst write");
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI read after aborted burst write");
        spi_abort_write_single(15'h1000);
        repeat (20) @(posedge clk16);
        expect(dut.regs.busy === 1'b0, "SPI busy stuck after aborted single write");
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI read after aborted single write");
        spi_wr(15'd7, 32'h11223344);
        spi_read(15'd7); expect(spi_rd === 32'h11223344, "SPI write/read after aborts");
        spi_write_burst(14'h1000, 2);
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI single read after burst write");
        spi_read_burst(14'h09ff, 2);
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI register read after RX window boundary");
        spi_write_burst(14'h11fe, 2);
        repeat (20) @(posedge clk16);
        expect(dut.regs.busy === 1'b0, "SPI busy stuck after TX window boundary");
        spi_read(15'd15); expect(spi_rd === 32'd48000, "SPI register read after TX window boundary");

        // Final safe drop: resets and PHY reset low, outputs zero.
        spi_wr(15'd17, 32'h00000000);
        repeat (20) @(posedge clk16);
        check_safe_all(1'b1, "final safe drop");

        if (failures == 0)         $display("PASS: S32 top safe/reset/SPI/clock/RX/TX/abort checks");
        else $display("FAIL: %0d checks failed", failures);
        $finish;
    end

    // Continuous check: when converters are held in reset, DAC data and AES
    // outputs must stay low. When PHY is in reset, TX and MDC must stay low.
    reg [7:0] guard = 0;
    always @(posedge clk100) begin
        if ($time > 2000) begin
            if (!dut.converters_released) begin
                if (da_data0 !== 1'b0 || da_data1 !== 1'b0 ||
                    aes_a_p !== 1'b0 || aes_a_n !== 1'b0 || aes_b_p !== 1'b0 || aes_b_n !== 1'b0)
                    guard <= guard | 8'h01;
            end
            if (!dut.phy_release) begin
                if (phy_rst !== 1'b0 || phy_mdc !== 1'b0 ||
                    rmii_a_txen !== 1'b0 || rmii_b_txen !== 1'b0)
                    guard <= guard | 8'h02;
            end
            if (rmii_b_txen !== 1'b0 || rmii_b_txd0 !== 1'b0 || rmii_b_txd1 !== 1'b0)
                guard <= guard | 8'h04;
        end
    end
    always @(posedge clk16) begin
        if ($time > 2000 && guard != 0) begin
            $display("FAIL: continuous safe guard %02x at %0t", guard, $time);
            failures = failures + 1;
            guard = 0;
        end
    end
endmodule
