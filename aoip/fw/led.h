/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The LEDs of the ports A and B for this firmware: port A shows the link,
 * port B shows received traffic. R_LED (hal.h) keeps the 4-bit pattern:
 * bits 1:0 port A, bits 3:2 port B, 00 green, 01/10 red, 11 off. */
#ifndef LED_H
#define LED_H
#include <stdint.h>

/* What there is to show. */
typedef struct {
    int      mode;                       /* enum mode (mode.h of the sd16 target) */
    unsigned links;                      /* bit 0 port A, bit 1 port B */
    int      identify, locked;           /* clock.h: `locked` */
    int      activity;                   /* received traffic in the last 100 ms */
} led_in_t;

/* Value of R_LED at time `ms`. Call every 50 ms. */
unsigned led_reg(const led_in_t *in, uint32_t ms);

#endif
