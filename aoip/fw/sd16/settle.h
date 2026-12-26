/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* When a received stream may be heard: once it has run for 3 s without a fault. While devices find each other, after a start, a
 * change of the clocks or a cable put back, what arrives can be complete and still sound wrong; a few seconds of silence do no harm then.
 *
 * The wait begins with a change of the clocks (settle_again()) or when the stream stops: not one packet for 500 ms. Nothing less
 * than that begins it, so what is lost while a show plays costs only itself. Digital silence is a stream like any other.
 * It is over after 3 s without a fault: no gap in an output, no damaged packet, no 5 ms without a packet, the clock locked.
 * With faults that do not stop it is over 10 s after the first packet. While nothing comes it goes on: there is nothing to hear. */
#ifndef SETTLE_H
#define SETTLE_H
#include <stdint.h>

/* What the audio block has counted since start-up, modulo 65536, and whether our clock is that of the network. */
struct settle_in { uint16_t packets, damaged, gaps; uint8_t locked; };

/* The clocks change: the wait begins again, with its 10 s. */
void settle_again(void);
/* Call on every turn of the main loop, with the time at which the counts were read. 1: the stream may be heard. */
int settle_step(const struct settle_in *in, uint32_t ms);

#endif
