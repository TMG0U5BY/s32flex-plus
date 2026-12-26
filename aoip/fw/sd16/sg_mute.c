/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Silence of an input around a switch of its 48 V. See sg_mute.h.
 *
 * The command leaves at once, so the silence has a head start on the relay only: the original controller reads its message up to
 * 40 ms later. The ramp to zero takes 11 ms from 0 dB at 48 kHz, 65 ms from the largest trim, +15 dB, at 44.1 kHz.
 *
 * The second is counted from the moment when the controller has read the message with the new 48 V of this input. Later messages, for a
 * gain or another input, do not touch it. The controller reads nothing while the port in use has no link, or while the LEDs say so
 * (led.c). An input waits for it for MUTE_WAIT_MS at most and opens then: a relay that moves still later is heard. */
#include "sg_mute.h"
#include "sg.h"

#ifndef MUTE_MS                          /* shorter in the full-system simulation */
#define MUTE_MS 1000                     /* our guess: the thump has not been measured */
#endif

#define MUTE_WAIT_MS 31000               /* below 32768, for the 16-bit times */

static uint16_t mu_trim[SG_NPRE];        /* XOR 0 dB: the RAM starts at zero */
static uint16_t mu_end[SG_NPRE];         /* low half of the milliseconds: the main loop comes by far more often than every 32 s */
static uint32_t mu_on, mu_seen;          /* inputs silent now; 48 V when last looked at */
static uint32_t mu_wait;                 /* inputs whose new 48 V the controller had not read when last looked at */

void sg_mute_trim(unsigned ch, unsigned level)
{
    mu_trim[ch] = (uint16_t)(level ^ SG_LEVEL_0DB);
    if (!(mu_on >> ch & 1)) sg_level(ch, level);
}

void sg_mute_tick(uint32_t ms)
{
    unsigned now = sg_phantom(), changed = now ^ mu_seen;
    mu_seen = now;
    if (!(changed | mu_on)) return;
    unsigned read = mu_wait & ~sg_phantom_waits();
    mu_wait = (mu_wait & ~read) | changed;
    for (unsigned ch = 0, bit = 1; ch < SG_NPRE; ch++, bit <<= 1) {
        if (changed & bit) {             /* also during a silence: its time starts again */
            mu_end[ch] = (uint16_t)(ms + MUTE_WAIT_MS);
            if (!(mu_on & bit)) sg_level(ch, 0);
            mu_on |= bit;
        } else if (read & bit) mu_end[ch] = (uint16_t)(ms + MUTE_MS);
        else if (mu_on & bit && (int16_t)((uint16_t)ms - mu_end[ch]) >= 0) {
            mu_on &= ~bit;
            sg_level(ch, mu_trim[ch] ^ SG_LEVEL_0DB);
        }
    }
}
