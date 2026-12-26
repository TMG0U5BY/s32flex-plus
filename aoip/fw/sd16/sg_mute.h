/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Silence of an input around a switch of its 48 V, so that the thump of the coupling capacitors does not reach the PA. The digital
 * level of that input goes to zero, until 1 s after the original controller has read it (sg_mute.c), and comes back to the trim that its gain has by then (sg_gain.c).
 *
 * It only watches the 48 V that is asked for (sg_phantom()): it has no part in the command, which neither waits for it nor comes
 * from it. While the preamps are locked it has no effect, the gateware keeps the trims at 0 dB then (rtl/audio/level.v). */
#ifndef SG_MUTE_H
#define SG_MUTE_H
#include <stdint.h>

/* The digital level that the gain of input `ch` (0 to 31) asks for: passed on to sg_level() at once, or at the end of a silence. */
void sg_mute_trim(unsigned ch, unsigned level);
/* Begins and ends the silences. Call on every turn of the main loop, before sg_gain_tick(). */
void sg_mute_tick(uint32_t ms);

#endif
