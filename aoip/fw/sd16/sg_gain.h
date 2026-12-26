/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Gain of the inputs in true 1 dB steps, from the relays of the preamps (2.5 dB steps) and the digital trim of the
 * audio block (rtl/audio/level.v). The platform functions are in sg.h. */
#ifndef SG_GAIN_H
#define SG_GAIN_H
#include <stdint.h>

/* Gains are counted in half dB from -3 dB, the lowest of LV1: 6 is 0 dB, 126 is 60 dB. */
#define SG_GAIN_MAX       126
#define SG_GAIN_OF_STEP(n) (1u + 5u * (n))     /* relay step n (0 to 19) alone: -2.5 + 2.5 n dB */

/* Asks for a gain on channel `ch` (0 to 31); sg_gain_tick applies it. */
void sg_gain_want(unsigned ch, unsigned gain);
/* The gain last asked for on channel `ch`, reached or on its way. */
unsigned sg_gain_asked(unsigned ch);
/* The relay step to send for channel `ch`. */
unsigned sg_gain_relay(unsigned ch);
/* Moves relays and trims towards the gains asked for. Call on every turn of the main loop. */
void sg_gain_tick(uint32_t ms);

#endif
