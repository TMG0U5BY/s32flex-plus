/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Choice of the instant at which the Ethernet inputs are sampled, for a unit that hears nothing with the first one.
 *
 * The gateware starts with phase 1, the one that the data sheet of the PHY promises; the images that answered on a unit so
 * far used 3 (rtl/eth/rmii_in.v). A wrong phase makes a unit that cannot be reached and cannot say so, so the program tries the next
 * one when frames start and none of them is intact. No I/O: tested on the host. */
#ifndef RXPHASE_H
#define RXPHASE_H
#include <stdint.h>

#ifndef RXPHASE_MS                       /* longer than the LED needs to show it, in the full-system simulation */
#define RXPHASE_MS 2000                  /* on a phase without one right frame */
#endif
#define RXPHASE_STARTS 8                 /* frames that must have started meanwhile: silence says nothing about the phase */

/* All zero at start-up. */
struct rxphase {
    uint32_t check, since;               /* R_RXCHECK at the last call; start of the wait, ms */
    uint8_t port, on, heard, starts;           /* port in use; `check` is valid; a right frame has come with this phase; frame starts, 8 at most */
    uint8_t changes;                     /* changes of phase since start-up */
};

/* One step, about every 50 ms. `port`: the port in use, 0 A, else B; each has a phase of its own, and the search starts afresh when
 * the port changes. `link`: its link; `check`: R_RXCHECK (hal.h); `phase`: the one in use. Returns the phase
 * to use from now on. One on which a frame was right is kept for good: later faults come from the wire. */
unsigned rxphase_step(struct rxphase *r, unsigned port, int link, uint32_t check, unsigned phase, uint32_t ms);

#endif
