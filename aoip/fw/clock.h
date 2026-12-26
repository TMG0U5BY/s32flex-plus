/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The network clock, PTPv1: follows a leader (follow.c), or leads itself when there is none. The only clock is our sample
 * clock; the network time is its counter plus `off`.
 *
 * Position: samples in the high 32 bits, 1/65536 of a sample (0.3 ns) in the low 16; 48 bits, wraps. A local position comes
 * from the hardware (hal.h), it is no network time.
 *
 * No access to the hardware: main.c writes the results to it, and keeps outputs and transmission off while `locked` is 0. */
/* What another board has to give: a sample counter that the program can speed up and slow down by some 100 ppm in fine steps (R_TRIM: 1/16384 Hz), from which the
 * converters get their clock too, and the counter read at the instant of a frame, to 100 ns or so. How the frequency is changed is its own affair: here an adder of 16 MHz
 * (sample_clock.v) feeds a PLL chip, elsewhere it may be a fractional PLL. */
#ifndef CLOCK_H
#define CLOCK_H
#include "rate.h"
#include "udp.h"
#include <stdint.h>

enum clock_role { CLOCK_SEARCH, CLOCK_FOLLOWER, CLOCK_LEADER };

typedef struct {
    uint8_t  role;                       /* enum clock_role */
    uint8_t  locked;                     /* time and speed are right: audio may run */
    uint8_t  steps;                      /* changes when `off` or the numbering of the seconds does, wraps */
    uint8_t  leader[8];                  /* address and port of the leader, ourselves included; zeros while there is none */
    int32_t  trim;                       /* correction of our sample rate, 1/16384 Hz: 13 are about 0.0165 ppm */
    uint32_t off;                        /* network sample number = local counter + off */
    uint32_t sec, sec_pos;               /* a second of the network, not in the future, and the sample number at its start */
    int32_t  err, delay;                 /* last error, and one way through the network, 1/65536 sample; 0 as leader */
} clock_now_t;
extern clock_now_t clk;

/* Starts again, without a leader. */
void clock_reset(void);
/* The link or our address has gone (`up` = 0) or is back: nothing is heard or sent in between, and clock_tick() is not called.
 * Time and speed are kept through it, so a cable that was out costs a follower some Syncs and those who follow us nothing; after
 * more than 10 minutes the clock starts again. A change of the address alone is nothing to the clock. */
void clock_net(int up, uint32_t ms);
/* The sample rate changes to `to`, at the sample counter `st`; sets dev.rate. The time goes on, within half a sample: a leader stays
 * locked and those who follow it notice nothing; a follower searches its place again, some 10 s. What came before `st` is dropped. */
void clock_rate(const rate_t *to, uint32_t st, uint32_t ms);
/* A datagram on port 319 or 320. As leader it may answer: returns 1 if it sent. */
int clock_packet(const udp_in_t *in, uint32_t ms);
/* On every turn while the transmitter is free; `st`: sample counter now, for the time in our own Sync. Returns 0; 1 if it sent; 2 if it sent and must hear from clock_departed() when
 * that frame left. */
int clock_tick(uint32_t ms, uint32_t st);
/* The frame of the last result 2 left at the local position `pos`. Always comes before the next clock_tick(). */
void clock_departed(uint64_t pos, uint32_t ms);

#endif
