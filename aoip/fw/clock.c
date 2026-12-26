/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Network clock: who leads, and the results of the follower or of our own time. See clock.h.
 *
 * We lead when no Sync has come for SILENCE_MS, and give way to the first Sync of a better clock: preferred, then stratum, then address,
 * lowest first (ptp1.h). Our stratum is the worst that may lead, so every real unit wins, and among several of these boxes the address
 * decides. A worse leader is not driven out as long as we follow it: a change of leader is worth nothing, and another time mutes.
 *
 * The time goes on when the role changes. A follower that takes over keeps the time and the speed that it had found, so the others,
 * and its own outputs, notice nothing: SILENCE_MS is shorter than the 3 s after which follow.c gives up. And a leader that gives way
 * is a follower whose leader has changed. A unit that is preferred (dev.preferred) does drive a worse leader out, but only once it is
 * locked to it: then the change is of the same kind. The time also goes on while the link or the address is away (clock_net()). */
#include "clock.h"
#include "device.h"
#include "follow.h"
#include "lead.h"
#include "util.h"

#define AWAY_MS 600000                   /* without the network for longer, nobody has our time any more. Far below the 6 hours after
                                            which the sample counter has gone half round at 96 kHz (12 at 48) and the seconds cannot be made up */
#ifndef SILENCE_MS                       /* shorter in the simulation of the whole system (sim/system.mk.txt) */
#define SILENCE_MS 2900                  /* 11 Syncs. Also the time to listen after a start */
#endif

clock_now_t clk;
static follow_t follow;
static uint32_t heard;                   /* last Sync of anybody, or the start, ms */
static uint32_t away;                    /* when the network went, ms */
static uint32_t since, since_ms;         /* sample counter and time of the last change of the rate */
static uint8_t begun, steps;             /* clock_tick() has run since the reset or the return of the network; follow.steps when last
                                            looked at */

void clock_reset(void)
{
    follow_reset(&follow);
    begun = steps = 0;
    clk.role = CLOCK_SEARCH; clk.locked = 0; clk.trim = clk.err = clk.delay = 0;
    clk.steps++;
    memset(clk.leader, 0, 8);
}

/* The results of the follower are ours. */
static void take(void)
{
    if (follow.has_src) { clk.role = CLOCK_FOLLOWER; memcpy(clk.leader, follow.source, 8); }
    clk.locked = follow.locked; clk.trim = follow.trim;
    clk.off = follow.off; clk.sec = follow.sec; clk.sec_pos = follow.sec_pos;
    clk.err = follow.err; clk.delay = follow.delay;
    if (follow.steps != steps) { steps = follow.steps; clk.steps++; }
}

void clock_net(int up, uint32_t ms)
{
    if (up) {
        if (ms - away > AWAY_MS) clock_reset();
        begun = 0;                       /* a follower listens for its leader again before it leads */
        return;
    }
    away = ms;
    if (clk.role != CLOCK_LEADER) { follow_alone(&follow); take(); }   /* a leader goes on leading, alone */
}

void clock_rate(const rate_t *to, uint32_t st, uint32_t ms)
{
    const rate_t *from = dev.rate;
    uint32_t sec, ns;
    since = st; since_ms = ms;
    if (clk.role == CLOCK_SEARCH || !clk.sec) { dev.rate = to; clock_reset(); return; }  /* no time found yet: nothing to keep */
    lead_time((uint64_t)st << 16, &sec, &ns);
    dev.rate = to;
    clk.sec = sec; clk.sec_pos = sec * to->hz;
    clk.off = clk.sec_pos + (uint32_t)((rate_pos(ns) + 32768) >> 16) - st;
    clk.steps++;
    follow_rate(&follow, from, ms);
    follow.off = clk.off; follow.sec = clk.sec; follow.sec_pos = clk.sec_pos;
    if (clk.role == CLOCK_LEADER) clk.trim = follow.trim; else take();
}

/* How good our clock is, as ptp1_msg_t.rank. */
static void our_rank(uint8_t *r) { r[0] = !dev.preferred; r[1] = PTP1_STRATUM; memcpy(r + 2, dev.mac, 6); }

static void take_over(uint32_t ms, uint32_t st)
{
    if (!clk.locked) {                   /* no time of a leader worth keeping: ours begins, at second 1 */
        clock_reset();
        clk.sec = 1; clk.sec_pos = dev.rate->hz; clk.off = dev.rate->hz - st;
        begun = 1;
    }
    clk.trim = follow.trim = follow.integ >> 10;         /* the speed found, without what corrected the position; 0 after a start */
    clk.err = clk.delay = 0;
    clk.role = CLOCK_LEADER; clk.locked = 1;
    memcpy(clk.leader, dev.mac, 6); clk.leader[6] = 0; clk.leader[7] = 1;
    lead_start(ms);
}

int clock_packet(const udp_in_t *in, uint32_t ms)
{
    ptp1_msg_t m;
    uint8_t ours[8];
    /* It waited in the queue while the rate changed: its position was counted at the old one. */
    if (ms - since_ms < 1000 && (int32_t)((uint32_t)(in->pos >> 16) - since) <= 0) return 0;
    our_rank(ours);
    ptp1_parse(in->data, in->len, dev.mac, &m);
    if (clk.role == CLOCK_LEADER) {
        if (m.kind == PTP1_DELAY_REQ) return lead_answer(&m, in->pos);
        if (m.kind != PTP1_SYNC || memcmp(m.rank, ours, 8) >= 0) return 0;
        follow.off = clk.off; follow.sec = clk.sec; follow.sec_pos = clk.sec_pos;
    }
    if (m.kind == PTP1_SYNC) heard = ms;
    follow_msg(&follow, &m, in->pos, ms);
    take();
    /* We are to lead: at once when we have its time, so that nobody hears the change. */
    if (dev.preferred && clk.locked && m.kind == PTP1_SYNC && !memcmp(m.source, clk.leader, 8) && memcmp(m.rank, ours, 8) > 0) take_over(ms, 0);
    return 0;
}

int clock_tick(uint32_t ms, uint32_t st)
{
    if (!begun) { begun = 1; heard = ms; }
    if (clk.role != CLOCK_LEADER) {
        if (ms - heard < SILENCE_MS) {
            int ask = follow_tick(&follow, ms);
            take();
            if (!ask) return 0;
            udp_group(GROUP_PTP, PORT_PTP_EVENT, PORT_PTP_EVENT, ptp1_write(udp_data(), PTP1_DELAY_REQ, dev.mac, follow.req_seq, 0, 0, 0));
            return 2;
        }
        take_over(ms, st);
    }
    return lead_tick(ms, st);
}

void clock_departed(uint64_t pos, uint32_t ms)
{
    (void)ms;
    if (clk.role == CLOCK_LEADER) lead_departed(pos); else follow_sent(&follow, pos);
}
