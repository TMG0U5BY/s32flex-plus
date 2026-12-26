/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Gain of each input: a relay step of the preamp, and a digital trim for the rest. See sg_gain.h.
 *
 * Which step: the highest at or below the gain asked for, so the trim is 0, 0.5, 1, 1.5 or 2 dB, and up to 15 dB above
 * the last step, 45 dB. The other choice, the nearest step, would halve the trim but make it negative half of the time:
 * the converter would then clip 1 dB before full scale and no meter would show it. Here the digital side reaches full
 * scale first, saturates there, and the meters say so. The price is up to 2 dB of the noise of the converter. Only
 * -3 dB, below the first step, has a negative trim.
 *
 * Order: the relays move at an unknown moment, up to about 150 ms after the message, never together with the trim. The
 * level must not pass the higher of the old and the new gain meanwhile:
 *  - relay up: the trim takes its new value first, the relay follows once a trim going down has arrived. In between the
 *    channel is at most 2 dB below the old gain;
 *  - relay down: a trim going down goes at once, a trim going up waits until the relay has dropped.
 * Requests that come during a change are taken up when it is over, the last one of each channel only. */
#include "sg_gain.h"
#include "sg.h"
#include "sg_mute.h"

#define RAMP_MS   5       /* a trim below the last relay step moves by 2 dB at most: 133 samples, 3 ms at 44.1 kHz */
#define RELAY_MS  100     /* from the moment the original controller has taken the message to relays at rest: our margin,
                           * not measured. If it were too short, a gain going down would be up to 2 dB too high until
                           * the relay drops */

/* The RAM starts at zero, 0 dB here: gains are kept minus 6, steps minus 1.
 * Inputs 17-32 start at the safe relay step 0 (-3 dB in this scale), so the
 * first tick moves them from 0 dB to step 0 (trim -0.5 dB) and 48 V stays off. */
static uint8_t want[SG_NPRE] = { [SG_SAFE_FIRST ... SG_NPRE - 1] = (uint8_t)(0u - 6u) };
static uint8_t have[SG_NPRE];
static uint8_t stepm1[SG_NPRE] = { [SG_SAFE_FIRST ... SG_NPRE - 1] = 255 };
static uint32_t rise;                          /* trims that wait for their relay */
static uint8_t phase;                          /* 0 at rest, 1 trims moving, 2 relays moving */
static uint8_t dropped;                        /* a relay goes down: 1 message not taken yet, 2 taken */
static uint32_t due;

static unsigned gain_of(const uint8_t *g) { return (uint8_t)(*g + 6u); }
static unsigned relay(unsigned g) { return g < 1 ? 0 : g > SG_GAIN_OF_STEP(19) ? 19 : (g - 1) / 5; }
/* Trim that completes the relay step, in half dB from -0.5 dB: 0 to 31. */
static unsigned trim(unsigned g) { return g - 5 * relay(g); }

static void set_trim(unsigned ch, unsigned t)
{
    static const uint16_t level[32] = {        /* 8192 x 10^((t - 1) / 40) */
    7734, 8192, 8677, 9192, 9736, 10313, 10924, 11572,
    12257, 12983, 13753, 14568, 15431, 16345, 17314, 18340,
    19426, 20577, 21797, 23088, 24456, 25905, 27440, 29066,
    30789, 32613, 34545, 36592, 38761, 41057, 43490, 46067 };
    sg_mute_trim(ch, level[t]);
}

void sg_gain_want(unsigned ch, unsigned gain)
{
    if (ch < SG_NPRE) want[ch] = (uint8_t)((gain > SG_GAIN_MAX ? SG_GAIN_MAX : gain) - 6u);
}

unsigned sg_gain_asked(unsigned ch) { return gain_of(&want[ch]); }

unsigned sg_gain_relay(unsigned ch) { return (uint8_t)(stepm1[ch] + 1u); }

void sg_gain_tick(uint32_t ms)
{
    if (phase == 0) {
        unsigned wait = 0;
        for (unsigned ch = 0; ch < SG_NPRE; ch++) {
            if (want[ch] == have[ch]) continue;
            unsigned old = gain_of(&have[ch]), new = gain_of(&want[ch]);
            have[ch] = want[ch];
            phase = 1;
            if (relay(new) < relay(old)) {
                dropped = 1;
                if (trim(new) > trim(old)) { rise |= 1u << ch; continue; }
            } else if (relay(new) > relay(old) && trim(new) < trim(old)) wait = RAMP_MS;
            set_trim(ch, trim(new));
        }
        due = ms + wait;
    }
    if ((int32_t)(ms - due) < 0) return;
    if (phase == 1) {
        int moved = 0;
        for (unsigned ch = 0; ch < SG_NPRE; ch++) {
            unsigned n = relay(gain_of(&have[ch]));
            if (n != sg_gain_relay(ch)) { stepm1[ch] = (uint8_t)(n - 1u); moved = 1; }
        }
        if (moved) sg_preamp_changed();
        phase = 2;
    }
    if (phase == 2) {
        /* Relays that only went up need no wait: until they move, the level is lower than it will be. */
        if (dropped) {
            if (!sg_preamp_taken()) { dropped = 1; return; }
            if (dropped == 1) { dropped = 2; due = ms + RELAY_MS; return; }
        }
        for (unsigned ch = 0; ch < SG_NPRE; ch++)
            if (rise >> ch & 1) set_trim(ch, trim(gain_of(&have[ch])));
        rise = 0; dropped = 0; phase = 0;
    }
}
