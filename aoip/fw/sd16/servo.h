/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Locks the local sample rate to that of the clock master. */
#ifndef SERVO_H
#define SERVO_H
#include <stdint.h>

#define SERVO_WIN    8          /* measurements kept for the minimum delay filter (power of 2) */

typedef struct {
    uint8_t on;                 /* a reference has been taken */
    uint32_t ref;               /* master - local difference to hold, in samples */
    uint32_t ms;                /* time of the previous measurement */
    int32_t integ;              /* integral term, in units of adjustment */
    int32_t trim;               /* last adjustment returned */
    int8_t win[SERVO_WIN];      /* last measurements, relative to ref */
    uint8_t wi, wn;
} servo_t;

#define SERVO_MAX    196608     /* range: 12 Hz, or 250 ppm at 48 kHz; twice that at 96 kHz */

/* Forgets everything: the next measurement is a new reference. */
void servo_reset(servo_t *v);
/* One measurement: `moff` = master counter - local counter when a beacon arrives, `ms` its time. Returns the rate
 * adjustment to apply, in 1/16384 Hz. `hi`: 1 at 88.2 and 96 kHz, where the same drift
 * and the same network delay are twice as many hertz and samples. The gains do not change: a sample of error is
 * corrected by the same number of samples per second at every rate, so the loop keeps its speed and damping. */
int32_t servo_step(servo_t *v, uint32_t moff, uint32_t ms, unsigned hi);

#endif
