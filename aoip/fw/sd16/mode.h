/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Operating mode from the OUT switch, read once at start-up, and MAC address taken from the Device DNA. No I/O:
 * tested on the host.
 *
 * The SD16 is always an IONIC 16. The switch (bits 15:14 of 0x0E) chooses what it offers:
 *   1-8 (0)             all sample rates, gain and 48 V;
 *   9-16 (1)            the same: reserved for a mode of its own (mode_step());
 *   17-24 (2)           safe: 44.1 and 48 kHz, gain relays and 48 V locked off by the gateware;
 *   3, impossible       safe as well. */
#ifndef MODE_H
#define MODE_H
#include <stdint.h>

/* The original controller writes 0x0E = 0 when it starts, then the real position, which it reads again every
 * 250 ms: the mode is taken after 1 s without a change. Without any write the converters and the preamps are
 * out of control: error instead of a silent device. Shorter in the full-system simulation. */
#ifndef SEL_STABLE_MS
#define SEL_STABLE_MS  1000
#endif
#ifndef MCU_TIMEOUT_MS
#define MCU_TIMEOUT_MS 15000
#endif

enum mode {
    MODE_WAIT = 0,           /* mode not known: nothing on the network, preamps locked */
    /* 1 was 1-8 with 44.1 and 48 kHz only: the numbers are in the status record, and keep their meaning */
    MODE_ERR_MCU = 2,        /* the controller never wrote 0x0E */
    MODE_ERR_DNA,            /* Device DNA unreadable: never send with a shared address */
    MODE_NORMAL,             /* 1-8 and 9-16 */
    MODE_SAFE,               /* 17-24 */
};

struct selector { uint8_t have, pos; uint32_t since; };

/* One step of the choice. `nwrites`: writes of 0x0E seen by the gateware; `r0e`: the last one; `ms`: milliseconds
 * since start-up. MODE_WAIT until the mode is known. */
int mode_step(struct selector *m, uint32_t nwrites, uint32_t r0e, uint32_t ms);
/* The device is on the network in this mode. */
static inline int mode_network(int mode) { return mode >= MODE_NORMAL; }
/* Position of the OUT switch: 0 1-8, 1 9-16, 2 17-24. */
static inline unsigned mode_pos(uint32_t r0e) { return r0e >> 14 & 3; }

/* Address 02:53:<mode_byte>:<low 24 bits of the CRC-32 of the 8 little-endian bytes of the 57-bit DNA>.
 * `dna_hi`: bits 56:32 in its bits 24:0. */
void mode_mac(uint8_t mac[6], unsigned mode_byte, uint32_t dna_lo, uint32_t dna_hi);
/* Name of an enum mode for the console. */
const char *mode_name(int mode);

#endif
