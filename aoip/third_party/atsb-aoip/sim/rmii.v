// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
`timescale 1ns/1ps
// The network side of the benches: a sender that plays frames, from a file or as a test hands them over while the simulation runs,
// and a listener that writes down what the unit sends.

// Plays `FILE`: for each frame 4 bytes of start time (in periods of `clk`, big-endian; the first bit of the preamble), 2 bytes of length,
// 1 byte of faults (bit 0: wrong CRC, bit 1: DV toggles over the last 4 bytes as a PHY may do), then the bytes without the FCS. A
// frame waits until the one before it is over and 12 bytes have passed. A length of 0 ends the file. The instant of every start delimiter, the end
// of its last dibit, goes to `sfd` as a toggle.
//
// LIVE = 1: no file. Every STEP periods, once `quiet` says that no line of the listener is under way, the bench writes "t <periods>" to
// its standard output and reads its standard input: lines of "F" and a frame as above in hexadecimal, which are played in the order in
// which they come, then a line with a dot; a line "E" instead ends the play. So a test can answer what the unit has just sent
// (sim/cosim.py). "r <ns>" on the standard output is the instant of the start delimiter of each frame played.
module rmii_player #(parameter FILE = "frames.hex", parameter SIZE = 1000000, parameter LIVE = 0, parameter STEP = 10000)(
    input clk, input en, input quiet, output reg dv = 0, output reg [1:0] d = 0, output reg sfd = 0, output reg over = 0);
    localparam IN = 32'h8000_0000, OUT = 32'h8000_0001;
    reg [7:0] m [0:SIZE-1];
    integer p = 0, w = 0, n, i, k, c, got; reg [31:0] at, crc, now = 0; reg [7:0] fault, b, x; reg ended = 0;
    reg [8*16-1:0] rest;
    always @(posedge clk) now <= now + 1;
    function [31:0] crc8(input [31:0] c, input [7:0] b);
        integer j; reg [31:0] r;
        begin
            r = c ^ b;
            for (j = 0; j < 8; j = j + 1) r = r[0] ? (r >> 1) ^ 32'hEDB88320 : r >> 1;
            crc8 = r;
        end
    endfunction
    task dibit(input v, input [1:0] x);
        begin @(posedge clk); while (en) @(posedge clk); #1 dv = v; d = x; @(posedge clk); end
    endtask
    task out(input [7:0] x); for (k = 0; k < 4; k = k + 1) dibit(1, x >> (2 * k)); endtask
    // The frames that the test hands over now, behind those that wait.
    task listen;
        integer j;                       // not the counter of the frame that is being played meanwhile: that one jumped, and its CRC was right all the same
        begin
            $fdisplay(OUT, "t %0d", now); $fflush(OUT);
            c = $fgetc(IN);
            while (c == "F") begin
                for (j = 0; j < 7; j = j + 1) begin got = $fscanf(IN, "%2h", x); m[w + j] = x; end
                for (j = 0; j < {m[w + 4], m[w + 5]}; j = j + 1) begin got = $fscanf(IN, "%2h", x); m[w + 7 + j] = x; end
                w = w + 7 + {m[w + 4], m[w + 5]};
                got = $fgets(rest, IN);
                c = $fgetc(IN);
            end
            if (c != ".") ended = 1;                         // "E", or the test is gone
            got = $fgets(rest, IN);
        end
    endtask
    generate if (LIVE) begin : live
        always begin
            repeat (STEP) @(posedge clk);
            if (!ended) begin while (!quiet) @(posedge clk); listen; end
        end
    end endgenerate
    initial begin
        if (!LIVE) begin $readmemh(FILE, m); w = SIZE; end
        while (LIVE && p == w && !ended) @(posedge clk);
        n = p == w ? 0 : {m[p + 4], m[p + 5]};
        while (n != 0) begin
            at = {m[p], m[p+1], m[p+2], m[p+3]}; fault = m[p+6]; p = p + 7;
            while (now < at) @(posedge clk);
            for (i = 0; i < 7; i = i + 1) out(8'h55);
            out(8'hD5); sfd = ~sfd;
            if (LIVE) begin $fdisplay(OUT, "r %0d", $time); $fflush(OUT); end
            crc = 32'hFFFFFFFF;
            for (i = 0; i < n; i = i + 1) begin out(m[p + i]); crc = crc8(crc, m[p + i]); end
            crc = fault[0] ? crc : ~crc;
            for (i = 0; i < 4; i = i + 1) begin
                b = crc >> (8 * i);
                for (k = 0; k < 4; k = k + 1) dibit(!(fault[1] && !k[0]), b >> (2 * k));
            end
            for (i = 0; i < 48; i = i + 1) dibit(0, 0);
            p = p + n;
            while (LIVE && p == w && !ended) @(posedge clk);
            n = p == w ? 0 : {m[p + 4], m[p + 5]};
        end
        over = 1;
    end
endmodule

// Writes each frame of an RMII output as one line: time of the start delimiter in ns, silence before the frame in dibits, bytes in
// hexadecimal, FCS included.
module rmii_writer #(parameter FILE = "sent.txt")(input clk, input en, input txen, input [1:0] txd);
    integer f, quiet = 1000; reg [7:0] b; reg [1:0] n = 0; reg body = 0, was = 0;
    initial f = $fopen(FILE, "w");
    always @(posedge clk) if (en) begin
        was <= txen;
        if (txen) begin
            if (!was) begin $fwrite(f, "%0d ", quiet); quiet = 0; end
            b = {txd, b[7:2]};
            if (!body) begin if (txd == 2'b11) begin body <= 1; n <= 0; $fwrite(f, "%0d ", $time); end end
            else begin n <= n + 1'b1; if (n == 2'd3) $fwrite(f, "%02x", b); end
        end else begin
            if (was) begin $fwrite(f, "\n"); $fflush(f); body <= 0; end
            quiet = quiet + 1;
        end
    end
endmodule
