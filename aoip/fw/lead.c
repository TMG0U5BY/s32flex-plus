/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Leader of the network clock. See lead.h. */
#include "lead.h"
#include "clock.h"
#include "device.h"

#ifndef SYNC_MS                          /* shorter in the simulation of the whole system (sim/system.mk.txt) */
#define SYNC_MS 250
#endif

static struct {
    uint32_t next;                       /* date of the next Sync, ms */
    uint32_t sec, ns;                    /* when the last one left */
    uint16_t seq;                        /* its number */
    uint8_t  follow_up;                  /* it has left, its Follow_Up has not */
} lead;

void lead_time(uint64_t pos, uint32_t *sec, uint32_t *ns)
{
    uint32_t n = (uint32_t)(pos >> 16) + clk.off - clk.sec_pos, s = clk.sec;
    for (; (int32_t)n < 0; n += dev.rate->hz) s--;        /* a frame that waited while the second went by */
    for (; n >= dev.rate->hz; n -= dev.rate->hz) s++;
    *sec = s;
    *ns = rate_ns((uint64_t)n << 16 | (pos & 0xffff));
}

static void lead_send(unsigned kind, uint32_t sec, uint32_t ns, const ptp1_msg_t *req)
{
    unsigned port = kind == PTP1_SYNC ? PORT_PTP_EVENT : PORT_PTP_GENERAL;
    unsigned len = ptp1_write(udp_data(), kind, dev.mac, lead.seq, sec, ns, req);
    if (kind == PTP1_SYNC) udp_data()[PTP1_PREFERRED] = dev.preferred;
    udp_group(GROUP_PTP, port, port, len);
}

void lead_start(uint32_t ms) { lead.next = ms; lead.follow_up = 0; }

int lead_tick(uint32_t ms, uint32_t st)
{
    uint32_t sec, ns;
    while ((int32_t)(st + clk.off - clk.sec_pos) >= (int32_t)dev.rate->hz) { clk.sec++; clk.sec_pos += dev.rate->hz; }
    if (lead.follow_up) {
        lead.follow_up = 0;
        lead_send(PTP1_FOLLOW_UP, lead.sec, lead.ns, 0);
        return 1;
    }
    if ((int32_t)(ms - lead.next) < 0) return 0;
    lead.next = ms - lead.next < SYNC_MS ? lead.next + SYNC_MS : ms + SYNC_MS;
    lead.seq++;
    lead_time((uint64_t)st << 16, &sec, &ns);            /* rough: the Follow_Up is exact */
    lead_send(PTP1_SYNC, sec, ns, 0);
    return 2;
}

void lead_departed(uint64_t pos) { lead_time(pos, &lead.sec, &lead.ns); lead.follow_up = 1; }

int lead_answer(const ptp1_msg_t *req, uint64_t pos)
{
    uint32_t sec, ns;
    lead_time(pos, &sec, &ns);
    lead_send(PTP1_DELAY_RESP, sec, ns, req);
    return 1;
}
