/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* When the outputs may be open. Two things close them:
 *  - a change of the clocks, until the converter frame sits right (rtl/audio/adda.v): "normal operation" is withdrawn, and the
 *    original MCU mutes the analogue side and sets the converters up again;
 *  - a stream that has not settled (settle.h): digital silence, while the analogue side stays open.
 * They come back with the ramp of rtl/audio/level.v. Works on the registers directly (hal.h). */
#ifndef OUTPUTS_H
#define OUTPUTS_H
#include <stdint.h>

/* Mutes the outputs, for a change of the clocks, and has the stream settle again. The converters run again by themselves, PAUSE_MS
 * after the last call at the earliest. `faded`: returns only when they have faded to silence, 192 samples (4.4 ms at 44.1
 * kHz, 2 ms at 96 kHz), for a change of the clocks that follows at once. */
void outputs_pause(int faded);
/* Digital level of output `out` (0 to SG_NOUT - 1), see sg_level() in sg.h. While they are muted it waits until they open. */
void outputs_level(unsigned out, unsigned level);
/* Opens them when it is time. `settled`: the stream may be heard (settle_step()). Call on every turn of the main loop. */
void outputs_tick(uint32_t ms, int settled);
/* For the status record: smallest (bits 7:0) and largest (15:8) cell in which the DAC samples arrived since the outputs opened;
 * 23:16 seats asked for since start-up. */
uint32_t outputs_seen(void);

#endif
