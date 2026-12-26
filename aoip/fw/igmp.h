/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* IGMP version 2: tells the switches which multicast groups we want. Without it a switch with IGMP snooping keeps the clock
 * and the audio from us. */
#ifndef IGMP_H
#define IGMP_H
#include <stdint.h>

#define IGMP_CLOCK    0                  /* place of 224.0.1.129; 1 + f belongs to receive flow f */
#define IGMP_PLACES   9

/* Wants `group` in this place, 0: nothing any more. A change is announced by the next igmp_tick(). The same group may be in
 * several places: it is left with the last of them. */
void igmp_want(unsigned place, uint32_t group);
/* A received query or report, from its IGMP header on. */
void igmp_message(const uint8_t *p, unsigned len, uint32_t ms);
/* Announces and answers what is due. May send: returns 1 if it did. */
int igmp_tick(uint32_t ms);
/* The address has changed or the link was away: everything is announced again. */
void igmp_restart(void);

#endif
