/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Messages of PTPv1: see ptp1.h. Header of 40 bytes, then the body; big-endian. */
#include "ptp1.h"
#include "msg.h"
#include "util.h"

#define PORT_ID   1                      /* we have one port */
#define TWO_STEP  8                      /* flag of byte 35 */

enum { UUID = 22, SEQ = 30, CONTROL = 32, FLAGS = 35, BODY = 40 };

static const uint8_t domain[6] = { '_', 'D', 'F', 'L', 'T', 0 };

int ptp1_parse(const uint8_t *p, unsigned len, const uint8_t mac[6], ptp1_msg_t *m)
{
    const uint8_t *time = p + BODY;
    unsigned kind;
    m->kind = PTP1_NONE;
    if (len < 52 || rd16(p) != 1 || memcmp(p + 4, domain, 6) || !memcmp(p + UUID, mac, 6)) return PTP1_NONE;
    memcpy(m->source, p + UUID, 8);
    m->two_step = (p[FLAGS] & TWO_STEP) != 0;
    m->seq = (uint16_t)rd16(p + SEQ);
    switch (kind = p[CONTROL] + 1u) {
    case PTP1_SYNC: case PTP1_DELAY_REQ:
        if (len < 124) return PTP1_NONE;
        m->rank[0] = !p[PTP1_PREFERRED]; m->rank[1] = p[67];
        memcpy(m->rank + 2, p + 54, 6);
        break;
    case PTP1_FOLLOW_UP:
        m->seq = (uint16_t)rd16(p + 42); time = p + 44;
        break;
    case PTP1_DELAY_RESP:
        if (len < 60 || memcmp(p + 50, mac, 6) || rd16(p + 56) != PORT_ID) return PTP1_NONE;
        m->seq = (uint16_t)rd16(p + 58);
        break;
    default:
        return PTP1_NONE;
    }
    m->sec = rd32(time);
    m->ns = rd32(time + 4);
    if (m->ns >= 1000000000u) return PTP1_NONE;
    return m->kind = (uint8_t)kind;
}

static void be32(uint8_t *p, uint32_t v) { for (unsigned i = 4; i--; v >>= 8) p[i] = (uint8_t)v; }

/* The bytes of a Sync behind its time that are always the same: place and value. As a real leader has them, but for the stratum, ours
 * (byte 67) and of the clock that leads (95). A variance of 0x7060, a boundary clock, not preferred, a Sync every 2^-2 s. */
static const uint8_t sync_fixed[][2] = {
    { 53, 1 }, { 67, PTP1_STRATUM }, { 68, 'D' }, { 69, 'F' }, { 70, 'L' }, { 71, 'T' }, { 74, 0x70 }, { 75, 0x60 }, { 79, 1 },
    { 82, 0xff }, { 83, 0xfe }, { 86, 0x70 }, { 87, 0x60 }, { 95, PTP1_STRATUM }, { 96, 'D' }, { 97, 'F' }, { 98, 'L' }, { 99, 'T' }, { 101, 1 },
};

unsigned ptp1_write(uint8_t *p, unsigned kind, const uint8_t mac[6], uint16_t seq, uint32_t sec, uint32_t ns, const ptp1_msg_t *req)
{
    static const uint8_t length[] = { 0, 124, 124, 52, 60 };
    memset(p, 0, PTP1_LEN_MAX);
    p[1] = p[3] = 1;                     /* versions */
    memcpy(p + 4, domain, 5);
    p[20] = kind < PTP1_FOLLOW_UP ? 1 : 2;               /* port 319 or 320 */
    p[21] = 1;                           /* Ethernet */
    memcpy(p + UUID, mac, 6); p[29] = PORT_ID;
    p[SEQ] = (uint8_t)(seq >> 8); p[SEQ + 1] = (uint8_t)seq;
    p[CONTROL] = (uint8_t)(kind - 1);
    if (kind == PTP1_DELAY_REQ) return length[kind];
    p[FLAGS] = TWO_STEP | 4;             /* 4: boundary clock */
    uint8_t *time = p + BODY;
    if (kind == PTP1_FOLLOW_UP) { memcpy(p + 42, p + SEQ, 2); time += 4; }
    be32(time, sec); be32(time + 4, ns);
    if (kind == PTP1_SYNC) {
        for (unsigned i = 0; i < sizeof sync_fixed / 2; i++) p[sync_fixed[i][0]] = sync_fixed[i][1];
        memcpy(p + 54, mac, 6); memcpy(p + 62, p + SEQ, 2);
        memcpy(p + 102, mac, 6);
    } else if (kind == PTP1_DELAY_RESP) {
        p[49] = 1;
        memcpy(p + 50, req->source, 8);
        p[58] = (uint8_t)(req->seq >> 8); p[59] = (uint8_t)req->seq;
    }
    return length[kind];
}
