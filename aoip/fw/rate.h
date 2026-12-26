/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The sample rates, one row each, and what depends on them: positions (clock.h) in ns and back, and the limits that are times. All of
 * it works at the rate in use, dev.rate (device.h). No access to the hardware: main.c alone changes the rate. */
#ifndef RATE_H
#define RATE_H
#include <stdint.h>

/* The numbers are those of docs/interfaces.md, section 6; tests/test_rate.c works them out again. A double rate has the factors of its
 * half, and only a shift differs. */
typedef struct rate {
    uint32_t hz;
    uint32_t to_pos;                     /* ns to 1/65536 sample: x to_pos >> 30, >> 29 at a double rate */
    uint32_t to_ns;                      /* and back: x to_ns >> 32, >> 33 */
    uint32_t cycle;                      /* what one cycle of 16 MHz is, for hal_pos() */
    uint16_t scale;                      /* the rate against 48 kHz, x 256 */
    uint8_t  dbl;                        /* 1: above 48 kHz, the converters run in double speed */
    char     text[6];                    /* `hz` as discovery says it */
} rate_t;

/* In the order of what the digital outputs say about themselves (AUD_AES_RATE), so the index is that number. */
enum { RATE_48 = 1, RATE_96 = 3, RATES = 4 };
extern const rate_t rates[RATES];

/* The row for `hz`; 0: we do not offer that rate. */
const rate_t *rate_find(uint32_t hz);

/* `ns`, less than 2^32, as a position. */
uint64_t rate_pos(uint32_t ns);
/* Samples in `ns`, rounded up. */
uint32_t rate_samples(uint32_t ns);
/* A position of less than a second in ns. */
uint32_t rate_ns(uint64_t pos);
/* The same for a difference of either sign. Four times a correction of the rate in 1/16384 Hz gives parts in 10^9. */
int32_t rate_diff(int32_t pos);
/* `v`, which stands for a time or a share at 48 kHz, at the rate in use. */
int32_t rate_scaled(int32_t v);

#endif
