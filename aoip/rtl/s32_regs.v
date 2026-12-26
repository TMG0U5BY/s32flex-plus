// Copyright (c) 2026 S32 AoIP port contributors
// S32 MCU register bridge in the 16 MHz domain, with the SPI front end in
// the 100 MHz clk_spi domain. The register map follows ATSB AoIP 0.2.0 soc.v/hal.h,
// with two S32 additions in R_CLKCTL:
//   bit 3: release AD_nRESET and DA_nRESET (converters), default 0
//   bit 4: release phy_rst_n_out (PHY), default 0
// Word addresses on SPI:
//   0x0000..0x003F  registers (byte offset / 4)
//   0x0800..0x09FF  received frame words 0..511 (2048 bytes)
//   0x1000..0x11FF  transmit frame words 0..511 (2048 bytes)
module s32_regs #(
    parameter RXPHASE = 1,
    parameter CLK_HZ = 16000000
)(
    input  clk16,
    input  resetn16,
    input  clk_spi,
    // SPI pins
    input  spi_cs,
    input  spi_sck,
    input  spi_mosi,
    output spi_miso,
    // receive queue (clk16)
    input  rx_avail,
    input  [10:0] rx_len,
    input  [31:0] rx_ts,
    input  [8:0]  rx_tc,
    output reg [8:0] rx_addr = 0,
    input  [31:0] rx_data,
    output reg rx_pop = 0,
    // transmit queue (clk16)
    output reg tx_we = 0,
    output reg [8:0] tx_addr = 0,
    output reg [31:0] tx_data = 0,
    output reg tx_send = 0,
    output reg [10:0] tx_len = 0,
    input  tx_busy,
    input  tx_on,
    // status
    input  [1:0] link_raw,
    input  [5:0] speed,
    input  [31:0] counters,
    input  [31:0] pll_mon,
    input  [31:0] rx_check,
    // audio block
    output tick,
    output reg [31:0] st = 0,
    output reg [8:0] cyc = 0,
    output reg aud_we = 0,
    output reg aud_re = 0,
    output reg [4:0] aud_a = 0,
    output reg [31:0] aud_wd = 0,
    input  [31:0] aud_rd,
    // clock / converter / PHY control
    output reg [17:0] rate = 18'd48000,
    output reg [23:0] trim = 0,
    output reg [4:0] clkctl = 0,
    output wclk,
    output reg mcu_run = 0,
    output reg [3:0] led = 0,
    output reg [1:0] rxphase = RXPHASE,
    output reg adda_seat = 0,
    output reg [47:0] mac = 0,
    input  [15:0] adda_frames,
    input  [7:0]  dac_cell,
    input  [15:0] adc_spare,
    input  [56:0] dna,
    input  dna_done,
    output reg pre_ok = 0,
    output reg [55:0] ref_step = 0
);
    wire req_tgl, req_rw, req_burst;
    wire [14:0] req_addr;
    wire wr_tgl, end_tgl;
    wire [31:0] wr_data;
    reg  ack_tgl = 0;
    reg  [31:0] rd_data_hold = 0;

    s32_spi spi (
        .clk(clk_spi),
        .cs(spi_cs), .sck(spi_sck), .mosi(spi_mosi), .miso(spi_miso),
        .req_tgl(req_tgl), .req_rw(req_rw), .req_burst(req_burst), .req_addr(req_addr),
        .wr_tgl(wr_tgl), .wr_data(wr_data), .end_tgl(end_tgl),
        .ack_tgl(ack_tgl), .rd_data(rd_data_hold)
    );

    // Synchronize request, write and burst-end toggles into clk16.
    (* async_reg = "true" *) reg [2:0] req_s = 0;
    (* async_reg = "true" *) reg [2:0] wr_s = 0;
    (* async_reg = "true" *) reg [2:0] end_s = 0;
    always @(posedge clk16) begin
        req_s <= {req_s[1:0], req_tgl};
        wr_s  <= {wr_s[1:0], wr_tgl};
        end_s <= {end_s[1:0], end_tgl};
    end

    reg req_seen = 0, wr_seen = 0, end_seen = 0;
    reg busy = 0, burst_lat = 0, wr_active = 0, end_wait = 0;
    reg [14:0] addr_lat = 0;
    reg rw_lat = 0;
    reg [2:0] rd_cnt = 0;
    reg [1:0] lk1 = 0, lk2 = 0;
    reg [31:0] ms = 0;
    reg [15:0] msdiv = 0;
    reg [2:0] txn = 0;
    reg [31:0] tx_ts = 0;
    reg [8:0] tx_tc = 0;
    reg [127:0] dbg = 0;

    sample_clock #(.CLK_HZ(CLK_HZ)) sc (
        .clk(clk16), .rate(rate), .trim(trim), .ctl(clkctl[1:0]),
        .tick(tick), .wclk(wclk)
    );

    // Reference clock step in a 56-bit accumulator: 2^56*64/100e6 =
    // 46116860184.274 (rounded to 46116860184); trim is 2^56*64/(16384*100e6)
    // = 2814749.767 (rounded to 2814750). The old 41-bit step rounded
    // 0.083 ppm and made the converter frame drift against the sample clock.
    wire signed [57:0] rate_s = $signed({40'd0, rate});
    wire signed [57:0] trim_s = $signed({{34{trim[23]}}, trim});
    wire signed [57:0] step_calc = rate_s * 58'sd46116860184 + trim_s * 58'sd2814750;

    wire sel_aud = (addr_lat >= 15'h0020) && (addr_lat < 15'h0040);
    wire sel_rx  = (addr_lat >= 15'h0800) && (addr_lat < 15'h0A00);

    reg [31:0] reg_rd_val;
    always @* begin
        reg_rd_val = 32'h0;
        if (addr_lat < 15'h0040) case (addr_lat[5:0])
            6'd1:  reg_rd_val = ms;
            6'd2:  reg_rd_val = st;
            6'd3:  reg_rd_val = {10'b0, speed, 6'b0, rx_avail, tx_busy, 6'b0, lk2};
            6'd4:  reg_rd_val = {rx_avail, 20'b0, rx_len};
            6'd5:  reg_rd_val = rx_ts;
            6'd6:  reg_rd_val = {31'b0, tx_busy};
            6'd7:  reg_rd_val = mac[31:0];
            6'd8:  reg_rd_val = {16'b0, mac[47:32]};
            6'd9:  reg_rd_val = {23'b0, rx_tc};
            6'd10: reg_rd_val = tx_ts;
            6'd11: reg_rd_val = {23'b0, tx_tc};
            6'd13: reg_rd_val = counters;
            6'd15: reg_rd_val = {14'b0, rate};
            6'd16: reg_rd_val = {{8{trim[23]}}, trim};
            6'd17: reg_rd_val = {27'b0, clkctl};
            6'd18: reg_rd_val = pll_mon;
            6'd21: reg_rd_val = {8'b0, dac_cell, adda_frames};
            6'd22: reg_rd_val = {31'b0, mcu_run};
            6'd24: reg_rd_val = {28'b0, led};
            6'd25: reg_rd_val = dna[31:0];
            6'd26: reg_rd_val = {dna_done, 6'b0, dna[56:32]};
            6'd28: reg_rd_val = {30'b0, pre_ok, pre_ok};
            6'd29: reg_rd_val = {30'b0, rxphase};
            6'd30: reg_rd_val = rx_check;
            6'd31: reg_rd_val = {16'b0, adc_spare};
            default: reg_rd_val = 32'h0;
        endcase
    end

    always @(posedge clk16) begin
        if (!resetn16) begin
            req_seen <= 0; wr_seen <= 0; end_seen <= 0; busy <= 0; ack_tgl <= 0;
            burst_lat <= 0; wr_active <= 0; end_wait <= 0;
            rd_data_hold <= 0; addr_lat <= 0; rw_lat <= 0; rd_cnt <= 0;
            rate <= 18'd48000; trim <= 0; clkctl <= 5'b0; mcu_run <= 0;
            led <= 0; rxphase <= RXPHASE; adda_seat <= 0;
            mac <= 48'd0; dbg <= 0; pre_ok <= 0; ref_step <= 0;
            st <= 0; cyc <= 0; ms <= 0; msdiv <= 0;
            txn <= 0; tx_ts <= 0; tx_tc <= 0;
            lk1 <= 0; lk2 <= 0;
            rx_addr <= 0; rx_pop <= 0;
            tx_we <= 0; tx_addr <= 0; tx_data <= 0; tx_send <= 0; tx_len <= 0;
            aud_we <= 0; aud_re <= 0; aud_a <= 0; aud_wd <= 0;
        end else begin
            rx_pop <= 0; tx_send <= 0; tx_we <= 0;
            aud_we <= 0; aud_re <= 0;

            ref_step <= step_calc[55:0];
            lk1 <= link_raw; lk2 <= lk1;
            txn <= {txn[1:0], tx_on};
            if (txn[1] && !txn[2]) {tx_ts, tx_tc} <= {st, cyc};
            if (msdiv == CLK_HZ / 1000 - 1) begin msdiv <= 0; ms <= ms + 1'b1; end
            else msdiv <= msdiv + 1'b1;
            if (tick) begin st <= st + 1'b1; cyc <= 0; end
            else cyc <= cyc + 1'b1;

            // New header request from the SPI front end.
            if (!busy && (req_s[1] != req_seen)) begin
                req_seen <= req_s[1];
                addr_lat <= req_addr;
                rw_lat <= req_rw;
                burst_lat <= req_burst;
                busy <= 1;
                if (req_rw) begin
                    rd_cnt <= 3'd4;
                    if (req_addr >= 15'h0800 && req_addr < 15'h0A00)
                        rx_addr <= req_addr[8:0];
                    if (req_addr >= 15'h0020 && req_addr < 15'h0040) begin
                        aud_re <= 1'b1;
                        aud_a <= req_addr[4:0];
                    end
                end else begin
                    wr_active <= 1;
                    wr_seen <= wr_s[1];
                end
            end

            // Read pipeline: wait for the RX memory/audio read, then answer.
            if (busy && rw_lat) begin
                if (rd_cnt != 0) rd_cnt <= rd_cnt - 1'b1;
                else begin
                    if (sel_aud)
                        rd_data_hold <= aud_rd;
                    else if (sel_rx)
                        rd_data_hold <= rx_data;
                    else
                        rd_data_hold <= reg_rd_val;
                    ack_tgl <= ~ack_tgl;
                    busy <= 0;
                end
            end

            // Write: commit each 32-bit word; a burst increments its address.
            if (!rw_lat && wr_active && (wr_s[1] != wr_seen)) begin
                wr_seen <= wr_s[1];
                if (addr_lat >= 15'h1000 && addr_lat < 15'h1200) begin
                    tx_we <= 1'b1;
                    tx_addr <= addr_lat[8:0];
                    tx_data <= wr_data;
                end else if (addr_lat >= 15'h0020 && addr_lat < 15'h0040) begin
                    aud_we <= 1'b1;
                    aud_a <= addr_lat[4:0];
                    aud_wd <= wr_data;
                end else if (addr_lat < 15'h0040) begin
                    case (addr_lat[5:0])
                        6'd2:  rate <= wr_data[17:0];
                        6'd4:  rx_pop <= 1'b1;
                        6'd6:  begin tx_send <= 1'b1; tx_len <= wr_data[10:0]; end
                        6'd7:  mac[31:0] <= wr_data;
                        6'd8:  mac[47:32] <= wr_data[15:0];
                        6'd9:  dbg[31:0] <= wr_data;
                        6'd10: dbg[63:32] <= wr_data;
                        6'd11: dbg[95:64] <= wr_data;
                        6'd12: dbg[127:96] <= wr_data;
                        6'd16: trim <= wr_data[23:0];
                        6'd17: clkctl <= wr_data[4:0];
                        6'd21: adda_seat <= ~adda_seat;
                        6'd22: mcu_run <= wr_data[0];
                        6'd24: led <= wr_data[3:0];
                        6'd28: if (wr_data == 32'h50524531) pre_ok <= 1'b1;
                        6'd29: rxphase <= wr_data[1:0];
                        default: ;
                    endcase
                end
                if (burst_lat) begin
                    addr_lat <= addr_lat + 1'b1;
                end else begin
                    wr_active <= 0;
                    busy <= 0;
                    ack_tgl <= ~ack_tgl;
                end
            end

            // Close a burst or aborted write: toggle ack once and wait for the last word.
            if (end_s[1] != end_seen) begin
                end_seen <= end_s[1];
                if (!rw_lat && wr_active) begin
                    if (wr_s[1] == wr_seen) begin
                        wr_active <= 0;
                        busy <= 0;
                        burst_lat <= 0;
                        ack_tgl <= ~ack_tgl;
                    end else begin
                        end_wait <= 1;
                    end
                end else if (!rw_lat && !busy) begin
                    burst_lat <= 0;
                end
            end
            if (end_wait && !rw_lat && wr_active && (wr_s[1] == wr_seen)) begin
                wr_active <= 0;
                busy <= 0;
                burst_lat <= 0;
                end_wait <= 0;
                ack_tgl <= ~ack_tgl;
            end
        end
    end
endmodule
