/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* IGMP version 2. See igmp.h.
 *
 * Reports of others do not keep us from sending ours (RFC 2236 would allow it): a switch that forwards only to those that asked must
 * hear every member. Reports are repeated every minute without a question too: in a network of switches that listen but where nobody
 * asks, they forget their members after some 4 minutes. */
#include "igmp.h"
#include "device.h"
#include "net.h"
#include "udp.h"
#include "util.h"

enum { QUERY = 0x11, REPORT = 0x16, LEAVE = 0x17 };
#define REPEATS    2                     /* more reports after the first, */
#define REPEAT_MS  1000                  /* that far apart */
#define ALWAYS_MS  60000
#define GROUP_ROUTERS IPV4(224, 0, 0, 2)

static struct { uint32_t group, left, next; uint8_t repeats; } place[IGMP_PLACES];     /* wanted; to be left; date of the next report */
static uint32_t now;                     /* time of the last igmp_tick() */

static void announce(unsigned i) { place[i].next = now; place[i].repeats = REPEATS; }

void igmp_want(unsigned i, uint32_t group)
{
    if (place[i].group == group) return;
    place[i].left = place[i].group;
    place[i].group = group;
    announce(i);
}

void igmp_restart(void) { for (unsigned i = 0; i < IGMP_PLACES; i++) announce(i); }

void igmp_message(const uint8_t *p, unsigned len, uint32_t ms)
{
    if (len < 8 || p[0] != QUERY) return;
    uint32_t asked = get32(p + 4);
    for (unsigned i = 0; i < IGMP_PLACES; i++) {
        /* Spread over a quarter of a second, by place and unit: the shortest time that is ever given is 1 s. */
        uint32_t t = ms + (uint8_t)(dev.mac[5] + (i << 5));
        if ((!asked || asked == place[i].group) && (int32_t)(place[i].next - t) > 0) place[i].next = t;
    }
}

static int say(unsigned type, uint32_t to, uint32_t group)
{
    uint8_t *p = (uint8_t *)net.buf + L4 + 4;
    ip_head(0, to, PROTO_IGMP, 12, 0xc046);
    put32(p, type); put32(p + 4, group);
    put16(p + 2, ~net_sum(p, 8, 0));
    ip_send(12);
    return 1;
}

int igmp_tick(uint32_t ms)
{
    now = ms;
    for (unsigned i = 0; i < IGMP_PLACES; i++) {
        uint32_t left = place[i].left;
        place[i].left = 0;
        for (unsigned k = 0; k < IGMP_PLACES; k++) if (place[k].group == left) left = 0;
        if (left) return say(LEAVE, GROUP_ROUTERS, left);
        if (!place[i].group || (int32_t)(ms - place[i].next) < 0) continue;
        place[i].next = ms + (place[i].repeats ? REPEAT_MS : ALWAYS_MS);
        if (place[i].repeats) place[i].repeats--;
        return say(REPORT, place[i].group, place[i].group);
    }
    return 0;
}
