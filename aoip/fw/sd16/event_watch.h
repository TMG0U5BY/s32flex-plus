/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What goes into the event log (events.h): looks at the state of the unit and at counters that nobody else clears, and notes
 * what has changed. It only looks: the 48 V for example are read after the fact, not on their way. */
#ifndef EVENT_WATCH_H
#define EVENT_WATCH_H
#include "sg.h"
#include <stdint.h>

/* What the platform reads for it. Counters may wrap at 16 bits. */
struct ev_seen {
    uint32_t links;              /* R_STATUS (hal.h): the LINK_ bits */
    uint16_t damaged, gaps;      /* audio packets damaged; gaps in the outputs */
    uint16_t queue;              /* control frames lost by the receive queue */
    uint32_t cuts;               /* register 3 of the audio block, which a read clears in part (rtl/audio/cut_watch.v) */
};
/* Call every 50 ms, from the moment the mode is known. */
void event_watch(const sg_t *s, const struct ev_seen *now, uint32_t ms);
/* `n` packets of received stream `slot` lost, damaged or late. LV1 clears that counter with each read, so it is noted on the way. */
void event_lost(unsigned slot, unsigned n, uint32_t ms);
/* Their sum since start-up, modulo 65536. */
unsigned event_lost_sum(void);
/* The longest digital silence since start-up, in steps of 16 samples. */
unsigned event_longest_cut(void);

#endif
