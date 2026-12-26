// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
// The time that audio packets carry: number of the current second of the network, and the sample in it.
//
// The processor gives one pair {second, sample number at its start}, which may be some seconds old: the pair moves on by itself, one
// second per sample at most, until the current sample lies in it. No division anywhere, and nothing to do at a roll-over. Packets
// that leave are dated from it (audio_tx.v), and those that come are compared with it (audio_rx.v), at every sample rate.
//
// Example at 48 kHz: the pair says "second 1,000 began with sample 48,000,000". Sample 48,048,005 then is second 1,001, sample 5: `d` = 48,005 is not less than
// `rate`, so the pair becomes {1,001, 48,048,000}, and at the next look `d` = 5.
//
// Another FPGA: plain logic. It needs 5 cycles of `c16` a sample, so any clock from 1 MHz on. The numbers wrap after 2^32 samples (12 hours at 96 kHz); all
// comparisons are differences, so that is no event.
module net_time (
    input c16,
    input [17:0] rate,                                   // samples in a second; changes only while `run` is 0
    input load_start, input load_sec, input [31:0] wd,   // from the processor, only while `run` is 0
    input run,
    input step, input [31:0] now,                        // one cycle per sample: `now` holds the new sample number after it
    output reg [31:0] sec = 0, output reg [31:0] first = 0,        // the pair; it changes 2 cycles after `now` at the earliest
    output reg [16:0] smp = 0, output reg ok = 0);       // sample in the second of `now`, 5 cycles after `step`; the pair has caught up

    reg [31:0] d = 0;
    reg [2:0] k = 0;
    wire over = d >= {14'd0, rate};
    always @(posedge c16) begin
        k <= step ? 3'd1 : (k == 3'd0 || k == 3'd4) ? 3'd0 : k + 1'b1;
        if (k == 3'd1 || k == 3'd3) d <= now - first;
        if (k == 3'd2 && over && run) begin sec <= sec + 1'b1; first <= first + {14'd0, rate}; end
        if (k == 3'd4) begin ok <= !over; smp <= d[16:0]; end
        if (load_start) first <= wd;
        if (load_sec) sec <= wd;
    end
endmodule
