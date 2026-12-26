/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Follower of the network clock. There is one clock only, the sample clock: its counter and the fraction of a sample
 * are the time stamps, and steering its rate steers both speed and position. (A network clock beside an audio clock
 * drift apart: the main trouble that Inferno-FPGA reports.)
 *
 * No I/O: the caller passes the messages with their time stamps, writes `trim` and `off` to the hardware, and keeps the
 * outputs muted while `locked` is 0. Works at the rate in use (rate.h).
 *
 * Position: samples in the high 32 bits, 1/65536 of a sample (0.3 ns) in the low 16; 48 bits, wraps. */
#ifndef FOLLOW_H
#define FOLLOW_H
#include "ptp1.h"
#include "rate.h"

#define FOLLOW_SYNCS    8                /* minimum delay filter: Syncs, 2 s */
#define FOLLOW_REQS     8                /* the same for the answers to our requests, 8 s: with 4, all were late too often */
#define FOLLOW_TRIM_MAX 196608           /* 250 ppm of 48 kHz, in 1/16384 Hz */

/* A window of the last measurements. */
typedef struct { int32_t v[FOLLOW_SYNCS]; uint8_t n, i; } follow_win_t;

typedef struct {
    /* results */
    int32_t  trim;                       /* correction of the sample rate, 1/16384 Hz (register R_TRIM) */
    uint32_t off;                        /* network sample number = local counter + off */
    uint32_t sec, sec_pos;               /* a second of the network, and the sample number at its start */
    int32_t  err;                        /* last filtered error, 1/65536 sample */
    int32_t  delay;                      /* one way through the network, 1/65536 sample */
    uint8_t  locked;
    uint8_t  steps;                      /* changes of `off` since the start, wraps */
    /* internal */
    uint8_t  state, good, bad, doubt, has_sync, has_req, has_src;
    uint8_t  source[8];
    uint16_t sync_seq, req_seq;
    uint64_t sync_at, req_at;            /* local positions of the Sync and of our request */
    uint32_t heard, asked, last;         /* ms: last Sync, last request, last step of the loop */
    int32_t  integ;                      /* 1/1024 of a trim unit */
    int32_t  first_a; uint32_t first_ms, best_ms, begin; int32_t best;
    follow_win_t a, b;
} follow_t;

void follow_reset(follow_t *f);

/* A message received at the local position `at`; `ms` is the time now. */
void follow_msg(follow_t *f, const ptp1_msg_t *m, uint64_t at, uint32_t ms);

/* To call at least every 100 ms. Returns 1 when a Delay_Req with the number `req_seq` is to be sent. */
int follow_tick(follow_t *f, uint32_t ms);

/* No message can come for a while: goes on alone at the speed found, not locked. What it knows of the leader stays, and it locks
 * again some Syncs after it hears the same time. */
void follow_alone(follow_t *f);

/* The sample rate has changed from `from` to dev.rate: the speed found stays, measured in the new samples, and the place is searched again,
 * some 10 s, not locked. Whatever waits for its partner is forgotten: its position belongs to the old rate. The caller puts `off`,
 * `sec` and `sec_pos` right. */
void follow_rate(follow_t *f, const rate_t *from, uint32_t ms);

/* The request has left at the local position `at`. */
void follow_sent(follow_t *f, uint64_t at);

#endif
