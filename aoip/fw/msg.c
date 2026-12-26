/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The packet builder. See msg.h. */
#include "msg.h"
#include "device.h"
#include "udp.h"
#include "util.h"

unsigned msg_request(const uint8_t *req, unsigned len)
{
    unsigned n = len < MSG_HEAD || rd16(req + 8) ? 0 : rd16(req + 2);
    return n < MSG_HEAD || n > len ? 0 : n;
}

void msg_start(msg_t *m) { m->p = udp_data(); m->n = 0; }

void msg_put(msg_t *m, uint32_t v, unsigned bytes)
{
    while (bytes--) if (m->n < PKT_MAX) m->p[m->n++] = (uint8_t)(v >> 8 * bytes);
}

/* In one piece: a call for each byte made the longest packets cost 3 ms of the processor (sim/system.mk.txt measures the turns). */
void msg_bytes(msg_t *m, const void *s, unsigned n)
{
    unsigned room = m->n < PKT_MAX ? PKT_MAX - m->n : 0;
    if (n > room) n = room;
    if (s) memcpy(m->p + m->n, s, n); else memset(m->p + m->n, 0, n);
    m->n += n;
}

unsigned msg_text(msg_t *m, const char *s)
{
    unsigned at = m->n;
    msg_bytes(m, s, (unsigned)strlen(s) + 1);
    return at;
}

void msg_align(msg_t *m) { msg_bytes(m, 0, -m->n & 3); }

void msg_at16(msg_t *m, unsigned at, unsigned v)
{
    if (at + 2 > PKT_MAX) return;
    m->p[at] = (uint8_t)(v >> 8); m->p[at + 1] = (uint8_t)v;
}

void msg_at32(msg_t *m, unsigned at, uint32_t v) { msg_at16(m, at, v >> 16); msg_at16(m, at + 2, v & 0xffff); }

void msg_answer(msg_t *m, const uint8_t *req)
{
    msg_start(m);
    msg_bytes(m, req, 8);
    msg_put(m, 0, 2);
}

unsigned msg_end(msg_t *m, unsigned result)
{
    msg_at16(m, 2, m->n);
    msg_at16(m, 8, result);
    return m->n;
}

unsigned msg_copy_text(char *d, const uint8_t *req, unsigned len, unsigned at)
{
    unsigned n = 0;
    while (at && at + n < len && req[at + n] && n < NAME_MAX_LEN - 1) { d[n] = (char)req[at + n]; n++; }
    if (!at || at + n >= len || req[at + n]) n = 0;      /* no end inside the packet, or too long to be a name */
    d[n] = 0;
    return n;
}
