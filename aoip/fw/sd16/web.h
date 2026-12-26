/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The web page and its interface: what a request asks for, and the answer to it, for net_tcp.c.
 *
 *   GET /        the page (boxes/behringer-sd16/aoip/base/web, packed by its pack_page.py)
 *   GET /s       the state, GET /d the details: JSON, see web_state.h
 *   GET /e       the event log, see events.h
 *   PUT, PATCH   a change, see web_api.h, answered with the state as it is then
 *   others       an error code without contents
 *
 * No login: whoever reaches the unit can do all this. What is kept out are the web sites that somebody of this network has open. The
 * Host line must be an address in digits, 403 otherwise: a site that makes its own name point to the unit (DNS rebinding) needs a
 * name there. Of the other headers nothing is looked at. */
#ifndef WEB_H
#define WEB_H
#include <stdint.h>

/* One segment of an answer. */
struct web_part {
    const uint32_t *data;                /* the bytes start 2 bytes after this address, as behind the headers of a frame */
    unsigned len, sum;                   /* their number, 512 at most, and their net_sum() */
    int last;
};

/* Forgets the last request: a new one begins. */
void web_request(void);
/* The next bytes of the request, in pieces of any size. Returns 1 when it is complete. Changes nothing in the unit. */
int web_feed(const uint8_t *p, unsigned n);
/* Part `part` of the answer, 0 first. The first call after a request carries it out; an answer that has to be sent again does not. A
 * state is made anew each time, always with the same length. */
void web_answer(unsigned part, struct web_part *out, uint32_t ms);

#endif
