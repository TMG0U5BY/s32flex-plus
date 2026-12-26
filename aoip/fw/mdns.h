/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Discovery, our side: answers what others ask by mDNS about our services and channels. What we look for ourselves is in
 * rx.c. */
#ifndef MDNS_H
#define MDNS_H
#include "udp.h"

/* A query on port 5353. Remembers what is asked; mdns_tick() answers, in several packets if need be. */
void mdns_query(const udp_in_t *in, uint32_t ms);
/* Says who we are, a few times: after a new address or a change of what the records say. */
void mdns_announce(void);
/* Input `ch` (from 1), or the unit for 0, was called `old`, a text of NAME_MAX_LEN bytes (names.c), and is called something else now: the old
 * name is taken back, then the new one is said. `old` empty: the input had its default name, which it is still found by. */
void mdns_renamed(unsigned ch, const char *old);
/* The multicast flow in place `k` (txflow.h) is new (`there`) or has ended: its record is said or taken back, and the records of our inputs,
 * which name the flow that each one is in, are said again. */
void mdns_group(unsigned k, int there);
/* Sends one packet of what is due. Returns 1 if it sent. */
int mdns_tick(uint32_t ms);

#endif
