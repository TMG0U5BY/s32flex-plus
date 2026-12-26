// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
// RMII reception: the bytes of each frame, one after the other, and at its end whether the CRC is right.
//
// One receiver for everybody: the filter (rx_filter.v), the queue of the processor (eth_rxq.v) and the audio (audio_rx.v)
// listen to the same bytes. In ../../base/sd16/rtl the queue and the audio each have their own receiver.
//
// clk = 100 MHz, `en` once per 20 ns period at the sampling instant.
//
// What comes in, one dibit (2 bits) every 20 ns, low bits of a byte first:
//
//   dibits   01 01 01 ... 01 11 | byte 0: d[1:0] d[3:2] d[5:4] d[7:6] | byte 1 ... | 4 bytes FCS | dv = 0
//            preamble        SFD  `at` = 0
//
// What everybody behind it gets: `start`, then a `stb` with `at` and `b` for each byte, FCS included, then `f_end` with `f_ok` and `f_len`. This
// is the ONE interface between the wire and the rest of the receive side: rx_filter.v, eth_rxq.v and audio_rx.v know nothing else of Ethernet.
//
// Another FPGA or another PHY:
//  - Nothing here belongs to a maker. What does is in front of it: the pads and their sampling instant (rmii_in.v of the sd16 target, which has
//    one Xilinx part, IDDR2). Give `dv`, `d` and `en` from the input cells of the other chip and this file stays as it is.
//  - For MII, RMII with another clock, RGMII or a MAC core: write another module with these outputs and leave the rest alone. Keep the promises that
//    the others rely on: bytes at least 8 cycles of `clk` apart (100 Mbit/s at 100 MHz), `start` at the SFD, `f_end` for every frame, damaged ones
//    too, `f_ok` standing until the next end, and at least 12 bytes of gap before the next `start`.
//  - `sfd` is the time stamp. It must toggle a constant time after the SFD was on the wire; that constant is POS_RX_LATE in fw/hal.h and has to be
//    measured again for another input path. A FIFO of a MAC core in front of it, whose delay varies, spoils the network clock.
//  - At 1 Gbit/s a byte comes every 8 ns: this whole receive side is too slow for that. Let the PHY negotiate 100 Mbit/s only.
module eth_rx (
    input clk, input en, input dv, input [1:0] d,
    output reg sfd = 0,                  // toggles when the start delimiter has been seen: the instant of the time stamp
    output reg start = 0,                // one cycle at the same time
    output reg stb = 0, output reg [11:0] at = 0, output reg [7:0] b = 0,   // byte `b` of rank `at`, one cycle each
    output reg f_end = 0,                // one cycle at the end of every frame on the wire
    output reg f_ok = 0,                 // then: whole bytes and the right CRC
    output reg [11:0] f_len = 0);        // then: number of bytes, FCS included

    `include "crc2b_function.v"
    localparam IDLE = 0, PRE = 1, DATA = 2, DROP = 3;
    localparam RESIDUE = 32'hDEBB20E3;   // CRC after data and FCS

    reg [1:0] s = IDLE;
    reg [31:0] crc = 0, crc1 = 0;
    reg [13:0] n = 0;                    // dibits since the delimiter
    reg dv1 = 0;
    reg [5:0] bsh = 0;
    wire [13:0] nm1 = n - 1'b1;

    always @(posedge clk) begin
        stb <= 0; f_end <= 0; start <= 0;
        if (en) case (s)
            IDLE: if (dv && d == 2'b01) s <= PRE;
            PRE:
                if (!dv) s <= IDLE;
                else if (d == 2'b11) begin
                    s <= DATA; crc <= 32'hFFFFFFFF; crc1 <= 32'hFFFFFFFF; n <= 0; dv1 <= 1;
                    sfd <= ~sfd; start <= 1;
                end else if (d != 2'b01) s <= DROP;
            DATA: begin
                crc <= crc2b(crc, d); crc1 <= crc;
                if (n != 14'h3FFF) n <= n + 1'b1;
                dv1 <= dv;
                bsh <= {d, bsh[5:2]};
                if (n[1:0] == 2'b11) begin stb <= 1; at <= n[13:2]; b <= {d, bsh}; end
                // `n` counts the dibits after the SFD, so n[13:2] is the rank of the byte and n[1:0] the dibit in it; the fourth completes it.
                // CRS_DV may toggle at the end of a frame: it is over after two dibits at 0. The real data is then
                // dibits 0 to n-2, whose CRC is in crc1.
                if (!dv && !dv1) begin
                    s <= IDLE;
                    f_end <= 1; f_ok <= crc1 == RESIDUE && n[1:0] == 2'b01; f_len <= nm1[13:2];
                end
            end
            DROP: if (!dv) s <= IDLE;
        endcase
    end
endmodule
