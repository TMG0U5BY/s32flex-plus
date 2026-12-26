// Copyright (c) 2026 S32 AoIP port contributors
// SPI mode 0 front end for the S32 MCU bus, in the 100 MHz system clock domain.
//
// Frame: 16-bit header MSB first:
//   bit 15 = 1 read / 0 write
//   bit 14 = 1 burst / 0 single word
//   bits 13:0 = word address of the first word (single-word mode accepts
//               bits 14:0, as Phase 1 did)
// Single write: 32 data bits. Single read: 8 dummy bits, then 32 data bits.
// Burst write: any number of 32-bit words, address increments after each.
// Burst read: 16 dummy bits, then any number of 32-bit words, address
// increments after each. The next read is prefetched while the current word
// is shifted out.
//
// Request handshake to the 16 MHz register block:
//   header done -> req_tgl toggles with addr/rw/burst held
//   word write  -> wr_tgl toggles with wr_data held
//   CS rises    -> end_tgl toggles to close a burst or an incomplete write
//   16 MHz side -> ack_tgl toggles after read data is ready, a single write is
//                 committed, or a burst/aborted write closes; rd_data is held.
module s32_spi (
    input  clk,
    input  cs,
    input  sck,
    input  mosi,
    output reg miso = 1'b0,
    output reg req_tgl = 1'b0,
    output reg req_rw = 1'b0,
    output reg req_burst = 1'b0,
    output reg [14:0] req_addr = 0,
    output reg wr_tgl = 1'b0,
    output reg [31:0] wr_data = 0,
    output reg end_tgl = 1'b0,
    input  ack_tgl,
    input  [31:0] rd_data
);
    (* async_reg = "true" *) reg [2:0] cs_s = 3'b111;
    (* async_reg = "true" *) reg [2:0] sck_s = 3'b000;
    (* async_reg = "true" *) reg [2:0] mosi_s = 3'b000;
    (* async_reg = "true" *) reg [1:0] ack_s = 2'b00;

    wire sck_rise = sck_s[1] && !sck_s[2];
    wire sck_fall = !sck_s[1] && sck_s[2];
    wire cs_low = !cs_s[1];

    localparam ST_HDR = 3'd0, ST_RWAIT = 3'd1, ST_RDATA = 3'd2, ST_WDATA = 3'd3, ST_IDLE = 3'd4;
    reg [2:0] state = ST_HDR;
    reg [4:0] hdr_bits = 0;
    reg [15:0] hdr = 0;
    reg rw_cur = 0, burst_cur = 0, need_end = 0;
    reg [14:0] next_addr = 0;
    reg [4:0] dummy_left = 0;
    reg [5:0] bitn = 0;
    reg [31:0] rd_cur = 0, rd_next = 0, wr_shift = 0;
    reg rd_wait = 0, rd_ready = 0, next_wait = 0, next_ready = 0;
    wire [15:0] hdr_full = {hdr[14:0], mosi_s[1]};

    always @(posedge clk) begin
        cs_s <= {cs_s[1:0], cs};
        sck_s <= {sck_s[1:0], sck};
        mosi_s <= {mosi_s[1:0], mosi};
        ack_s <= {ack_s[0], ack_tgl};
    end

    always @(posedge clk) begin
        // Capture read data when the 16 MHz side acknowledges our request.
        if (rd_wait && (ack_s[1] == req_tgl)) begin
            rd_cur <= rd_data;
            rd_wait <= 1'b0;
            rd_ready <= 1'b1;
        end
        if (next_wait && (ack_s[1] == req_tgl)) begin
            rd_next <= rd_data;
            next_wait <= 1'b0;
            next_ready <= 1'b1;
        end

        if (!cs_low) begin
            if (need_end) end_tgl <= ~end_tgl;
            need_end <= 1'b0;
            state <= ST_HDR;
            hdr_bits <= 0;
            hdr <= 0;
            miso <= 1'b0;
            rw_cur <= 1'b0;
            burst_cur <= 1'b0;
            rd_wait <= 1'b0;
            rd_ready <= 1'b0;
            next_wait <= 1'b0;
            next_ready <= 1'b0;
            bitn <= 0;
            dummy_left <= 0;
        end else if (sck_rise) begin
            case (state)
            ST_HDR: begin
                hdr <= hdr_full;
                if (hdr_bits == 5'd15) begin
                    rw_cur <= hdr_full[15];
                    burst_cur <= hdr_full[14];
                    need_end <= hdr_full[14] | ~hdr_full[15];
                    req_rw <= hdr_full[15];
                    req_burst <= hdr_full[14];
                    req_addr <= {1'b0, hdr_full[13:0]};
                    req_tgl <= ~req_tgl;
                    next_addr <= {1'b0, hdr_full[13:0]} + 15'd1;
                    if (hdr_full[15]) begin
                        state <= ST_RWAIT;
                        dummy_left <= hdr_full[14] ? 5'd16 : 5'd8;
                        rd_wait <= 1'b1;
                        rd_ready <= 1'b0;
                    end else begin
                        state <= ST_WDATA;
                        bitn <= 0;
                        wr_shift <= 0;
                    end
                end else begin
                    hdr_bits <= hdr_bits + 1'b1;
                end
            end
            ST_RWAIT: begin
                if (dummy_left > 5'd1)
                    dummy_left <= dummy_left - 1'b1;
                else if (rd_ready) begin
                    state <= ST_RDATA;
                    bitn <= 0;
                    if (burst_cur) begin
                        req_addr <= {1'b0, next_addr};
                        req_tgl <= ~req_tgl;
                        next_addr <= next_addr + 15'd1;
                        next_wait <= 1'b1;
                        next_ready <= 1'b0;
                    end
                end
            end
            ST_RDATA: begin
                if (bitn == 6'd31) begin
                    if (burst_cur) begin
                        if (next_ready) begin
                            rd_cur <= rd_next;
                            next_ready <= 1'b0;
                            bitn <= 0;
                            req_addr <= {1'b0, next_addr};
                            req_tgl <= ~req_tgl;
                            next_addr <= next_addr + 15'd1;
                            next_wait <= 1'b1;
                        end else begin
                            state <= ST_IDLE;
                        end
                    end else begin
                        state <= ST_IDLE;
                    end
                end else begin
                    bitn <= bitn + 1'b1;
                end
            end
            ST_WDATA: begin
                wr_shift <= {wr_shift[30:0], mosi_s[1]};
                if (bitn == 6'd31) begin
                    wr_data <= {wr_shift[30:0], mosi_s[1]};
                    wr_tgl <= ~wr_tgl;
                    bitn <= 0;
                    if (!burst_cur) begin state <= ST_IDLE; need_end <= 1'b0; end
                end else begin
                    bitn <= bitn + 1'b1;
                end
            end
            default: ;
            endcase
        end else if (sck_fall) begin
            if (state == ST_RDATA)
                miso <= rd_cur[~bitn[4:0]];
            else
                miso <= 1'b0;
        end
    end
endmodule
