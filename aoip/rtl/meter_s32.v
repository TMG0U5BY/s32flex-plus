// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
// Peak meters of the 48 channels (S32): the largest value since the last read of each one, for LV1 and the web page (fw/peaks.c).
//
// The peaks are in LUT RAM, which cannot be cleared: a bit per channel says whether its place holds a peak or an old one
// that has been read and counts as 0. A sample that comes in the cycle of a read of its channel is not in what is read: it
// stays for the next read. Channels 0 to 31 are the inputs, 32 to 47 the outputs.
module meter (
    input c16,
    input v, input [5:0] ch, input [23:0] x,             // one sample, absolute value
    input rd, input [5:0] a,                             // the peak of channel `a` is read, and starts again from 0
    output [23:0] q);                                    // peak of channel `a`

    (* ram_style = "distributed" *) reg [23:0] peak [0:47];
    // Written through constant indexes only: XST 14.7 has made wrong logic of variable shifts of wide vectors (bit 7 of the
    // shift lost, peaks 7 and 8 = peaks 2 and 3 at +48 dB, measured on the SD8), right in simulation.
    reg [47:0] held = 0;
    integer i;
`ifdef SIM
    initial for (i = 0; i < 48; i = i + 1) peak[i] = 0;
`endif
    assign q = held[a] ? peak[a] : 24'd0;
    wire [23:0] old = peak[ch];
    wire keep = v && (!held[ch] || (rd && a == ch) || x > old);
    always @(posedge c16) begin
        if (keep) peak[ch] <= x;
        for (i = 0; i < 48; i = i + 1) begin
            if (rd && a == i) held[i] <= 0;
            if (keep && ch == i) held[i] <= 1;
        end
    end
endmodule
