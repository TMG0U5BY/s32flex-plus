/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Fallback of the Ethernet sampling phase. See rxphase.h. */
#include "rxphase.h"

unsigned rxphase_step(struct rxphase *r, unsigned port, int link, uint32_t check, unsigned phase, uint32_t ms)
{
    /* 1, 3, 0, 2: the phase of the data sheet, the one proven on a unit, then the two others. */
    static const uint8_t next[4] = { 2, 3, 1, 0 };
    if (port != r->port) { r->port = (uint8_t)port; r->on = 0; r->heard = 0; }
    unsigned started = r->starts + (((check >> 24) - (r->check >> 24)) & 0xff);
    if (r->on && (check ^ r->check) & 0xffff) r->heard = 1;
    r->check = check;
    if (!r->on || !link) { r->on = 1; r->starts = 0; r->since = ms; return phase; }
    r->starts = (uint8_t)(started < RXPHASE_STARTS ? started : RXPHASE_STARTS);
    if (r->heard || r->starts < RXPHASE_STARTS || ms - r->since < RXPHASE_MS) return phase;
    r->starts = 0; r->since = ms; r->changes++;
    return next[phase & 3];
}
