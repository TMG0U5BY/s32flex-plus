/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Stand-in for ../base/sd16/fw/events.h (shadow.h): this firmware has no event log. GET /e of the reused web.c, which fills the side
 * panel of the page there, gives the transmit flows here (web_state.h). */
#ifndef EVENTS_H
#define EVENTS_H
#include "web_state.h"

#define EVENTS_LEN WEB_FLOWS_LEN
static inline void events_record(uint8_t *d, uint32_t ms) { web_state(WEB_FLOWS_PART, d, ms); }

#endif
