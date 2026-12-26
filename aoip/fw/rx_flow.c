/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The receive flows: which outputs share one, the requests to the sender on its port 4455, the signs of life, and the audio block.
 *
 *   FLOW_NEW    a place is taken; the request waits a moment for other channels of the same sender
 *   FLOW_ASKED  the request is out. Audio without an answer is as good: then only the answer was lost
 *   FLOW_ON     audio, or waiting for it; a multicast flow begins here
 *   FLOW_STOP   nobody needs it. The place is not used again before it has been silent, because the audio block tells flows apart
 *               by their UDP port alone: what an old sender still sends must not reach a new listener
 *
 * The audio block takes and counts packets only while the clock is locked. Until then no flow is asked for, and those that are there
 * are kept without a judgement about their audio.
 *
 * One transaction a flow at a time. The layout of the requests follows netaudio (public domain), see docs/protocol-notes.md. */
#include "clock.h"
#include "hal.h"
#include "igmp.h"
#include "net.h"
#include "rx_parts.h"
#include "util.h"

#ifndef GATHER_MS                        /* shorter in the simulation of the whole system (sim/system.mk.txt), like the next one */
#define GATHER_MS     200                /* channels patched together are asked for together */
#endif
#ifndef FIRST_MS
#define FIRST_MS      20                 /* from the answer of the sender to the first look at its audio */
#endif
#define ANSWER_MS     1000               /* to repeat a request without an answer */
#define ALIVE_MS      250                /* between two signs of life */
#define SILENT_MS     3000               /* without audio for so long, the flow has ended */
#define QUIET_MS      50                 /* without audio for so long after its end, no more will come */
#define TRIES         3
enum { OP_START = 0x0100, OP_STOP = 0x0101, OP_CHANGE = 0x0102 };

rx_flow_t rx_flow[RX_FLOWS];
uint32_t rx_latency;
static uint16_t number;                  /* of the last request */
static uint32_t unlocked;                /* last time without a locked clock, ms */

int rx_uses(const rx_out_t *o, const rx_flow_t *p)
{
    return (o->state == RX_ASK || o->state == RX_RUN) && o->flow == p->place;
}

/* Reads the audio block about flow `p`: number of packets since the last time. */
static unsigned look(rx_flow_t *p)
{
    aud_write(AUD_LOOK, p->place);
    uint32_t v = aud_read(AUD_SEC);
    unsigned news = (AUD_LOOK_COUNT(v) - p->count) & 0xffff;
    p->count = (uint16_t)AUD_LOOK_COUNT(v);
    if (news) p->from = (uint16_t)AUD_LOOK_PORT(v);      /* else it may be the one of an earlier sender */
    return news;
}

static void set_state(rx_flow_t *p, unsigned state, uint32_t next)
{
    p->state = (uint8_t)state; p->next = next; p->tries = 0;
}

/* The audio block lets go of flow `p`, and the place is free. */
static void release(rx_flow_t *p)
{
    aud_write(AUD_RX_FLOW, aud_rx_flow(p->place, 0, 0));
    p->state = FLOW_OFF;
}

/* Nobody needs flow `p` any more. */
static void retire(rx_flow_t *p, uint32_t ms)
{
    if (p->group) igmp_want(1u + p->place, 0);
    if (p->group || p->state == FLOW_NEW) release(p);
    else set_state(p, FLOW_STOP, ms);
}

void rx_leave(rx_out_t *left, uint32_t ms)
{
    rx_flow_t *p = &rx_flow[left->flow];
    aud_write(AUD_OUTPUT, aud_output(left->place, 0, 0, 0));
    left->state = RX_SEARCH;
    for (const rx_out_t *o = rx_out; o < rx_out + RX_CHANNELS; o++) if (rx_uses(o, p)) return;
    retire(p, ms);
}

/* Flow `p` ends by itself: its outputs search again. */
static void end(rx_flow_t *p, unsigned why, uint32_t ms)
{
    for (rx_out_t *o = rx_out; o < rx_out + RX_CHANNELS; o++) if (rx_uses(o, p)) {
        aud_write(AUD_OUTPUT, aud_output(o->place, 0, 0, 0));
        rx_again(o, why, ms);
    }
    retire(p, ms);
}

/* The slot of `p` for channel `id`: the one that has it, else one that nobody listens to; -1: full. */
static int slot_for(const rx_flow_t *p, unsigned id)
{
    int free = -1;
    if (p->group) return (int)id - 1;
    for (int s = p->slots; s--; ) {
        if (p->id[s] == id) return s;
        const rx_out_t *o = rx_out;
        while (o < rx_out + RX_CHANNELS && !(rx_uses(o, p) && o->slot == s)) o++;
        if (o == rx_out + RX_CHANNELS) free = s;
    }
    return free;
}

int rx_join(rx_out_t *o, const rx_flow_t *want, unsigned id, uint32_t ms)
{
    int slot;
    rx_flow_t *p, *empty = 0;
    for (p = rx_flow; p < rx_flow + RX_FLOWS; p++) {
        if (!p->state) { if (!empty) empty = p; }        /* the lowest number first, as genuine units give them */
        else if (p->state != FLOW_STOP && p->ip == want->ip && p->group == want->group && p->port == want->port
                 && p->slots == want->slots && (slot = slot_for(p, id)) >= 0) goto join;
    }
    if (!(p = empty)) return 0;
    *p = *want;
    p->place = (uint8_t)(p - rx_flow);
    aud_write(AUD_RX_FLOW, aud_rx_flow(p->place, p->slots, p->group));
    if (p->group) igmp_want(1u + p->place, p->group);
    set_state(p, p->group ? FLOW_ON : FLOW_NEW, ms + GATHER_MS);
    look(p);
    p->heard = ms;
    slot = slot_for(p, id);
join:
    if (!p->group && p->id[slot] != id) {
        p->id[slot] = (uint16_t)id;
        if (p->state != FLOW_NEW) p->changed = 1;
        if (p->state == FLOW_ON) p->tries = 0;
    }
    if (p->latency < want->latency) p->latency = want->latency;
    o->flow = p->place; o->slot = (uint8_t)slot; o->state = RX_ASK;
    rx_changes++;
    return 1;
}

/* ---- requests */
static void send_request(rx_flow_t *p, unsigned op)
{
    unsigned n = p->slots, extra = 28 + 2 * n;
    msg_t m;
    msg_start(&m);
    msg_put(&m, 0x11020000, 4); msg_put(&m, (uint32_t)p->number << 16 | op, 4); msg_put(&m, 0, 2);
    if (op == OP_START) {
        msg_put(&m, extra + 20, 2);                      /* our name */
        msg_put(&m, dev.rate->hz, 4); msg_put(&m, SAMPLE_BITS, 4); msg_put(&m, 1, 2);     /* one network */
        msg_put(&m, n, 2); msg_put(&m, 0, 2);
    } else {
        msg_bytes(&m, p->handle, 6);
        if (op == OP_CHANGE) msg_put(&m, n, 2);
    }
    if (op != OP_STOP) for (unsigned s = 0; s < n; s++) msg_put(&m, p->id[s], 2);
    if (op == OP_START) {
        msg_put(&m, extra, 2);
        msg_put(&m, 0x0a000002, 4); msg_put(&m, (uint32_t)p->samples << 16, 4); msg_bytes(&m, 0, 12);
        msg_text(&m, dev.name);
        msg_at16(&m, extra + 6, m.n);
        msg_put(&m, (uint32_t)('1' + p->place) << 24 | '_' << 16 | '0' << 8, 4);      /* the name of the flow, "1_0" and on */
        msg_bytes(&m, 0, -m.n & 7);
        msg_at16(&m, 24, m.n);
        msg_put(&m, 0x08020000 | (PORT_RX_MEDIA + p->place), 4); msg_bytes(&m, &net.ip, 4);
    }
    udp_send(p->mac, p->ip, p->port, PORT_RX_CONTROL, msg_end(&m, 0));
}

void rx_reply(const udp_in_t *in, uint32_t ms)
{
    const uint8_t *d = in->data;
    rx_flow_t *p = rx_flow;
    if (in->len < MSG_HEAD) return;
    unsigned op = rd16(d + 6), result = rd16(d + 8);
    int good = result == MSG_OK || result & 0x8000;      /* 0x8...: done, but for some of the channels */
    while (p->state < FLOW_ASKED || p->ip != in->ip || p->number != rd16(d + 4)) if (++p == rx_flow + RX_FLOWS) return;
    if (!result) return;
    if (op == OP_START && p->owned && good && in->len >= 16 && memcmp(p->handle, d + 10, 6)) p->twice = 1;
    if (op == OP_START && !p->owned && in->len >= (good ? 16 : MSG_HEAD)) {
        if (good) { memcpy(p->handle, d + 10, 6); p->owned = 1; }
        else p->done = !p->twice;                        /* the repeated request may still be taken */
        if (p->state == FLOW_STOP) p->next = ms;
        else if (!good) end(p, result == 0x0315 || result == 0x03f0 ? WHY_NO_TX : WHY_TX_FAIL, ms);
        else if (p->state == FLOW_ASKED) { look(p); p->heard = ms; set_state(p, FLOW_ON, ms + FIRST_MS); }
    } else if (op == OP_CHANGE && p->state == FLOW_ON && p->changed == 2) {
        if (good) p->changed = 0;
        else end(p, 0, ms);                              /* it cannot change a flow: a new one for all */
    } else if (op == OP_STOP && p->state == FLOW_STOP) {
        p->done = 1;
        look(p);
        p->heard = ms; p->next = ms + QUIET_MS;
    }
}

/* ---- steps */
/* One delay for all outputs: the one chosen in the controller, or more if a sender needs it. */
static void write_latency(void)
{
    uint32_t most = rate_samples(dev.latency_ns);
    if (most < 24) most = 24;
    for (const rx_flow_t *p = rx_flow; p < rx_flow + RX_FLOWS; p++)
        if (p->state && p->state != FLOW_STOP && p->latency > most) most = p->latency;
    if (most > 240) most = 240;
    if (most != rx_latency) aud_write(AUD_LATENCY, rx_latency = most);
}

int rx_flow_tick(uint32_t ms)
{
    static uint8_t turn;
    rx_flow_t *p = &rx_flow[turn = (uint8_t)((turn + 1) % RX_FLOWS)];
    write_latency();
    if (!clk.locked) unlocked = ms;
    if (!p->state || (int32_t)(ms - p->next) < 0) return 0;
    unsigned news = look(p);
    /* Half as many samples again as one flow makes, 72 a millisecond and channel at 48 kHz: two flows. By the size of the packets that come: a sender
     * may send smaller ones than we ask for (txflow.c does), and more of them. */
    if (p->state == FLOW_ON && news * aud_read(AUD_LOOK) > (uint32_t)rate_scaled(72) * p->slots * (ms - p->heard)) p->twice = 1;
    if (news || !clk.locked) p->heard = ms;              /* nobody knows without a clock: as if there was some */
    p->next = ms + ANSWER_MS;
    switch (p->state) {
    case FLOW_NEW:
        if (!news && ms - p->heard < GATHER_MS) { p->next = p->heard + GATHER_MS; return 0; }
        p->number = ++number;
        p->state = FLOW_ASKED;
        if (news) { end(p, 0, ms); return 0; }           /* before we ask: from an earlier life of ours. Another place */
        /* fall through */
    case FLOW_ASKED:
        if (news && p->tries) { set_state(p, FLOW_ON, ms); return 0; }
        if (p->tries++ == TRIES) { end(p, WHY_NO_CONNECTION, ms); return 0; }
        p->twice = p->tries > 1;
        send_request(p, OP_START);
        return 1;
    case FLOW_STOP:
        if (ms - p->heard >= QUIET_MS && (p->done || p->tries >= TRIES)) { release(p); return 0; }
        if (p->tries < TRIES) p->tries++;
        if (!p->owned || p->done) return 0;
        p->number = ++number;
        send_request(p, OP_STOP);
        return 1;
    default: break;
    }
    if (ms - p->heard > SILENT_MS) { end(p, WHY_NO_CONNECTION, ms); return 0; }
    if (news && !p->changed) for (rx_out_t *o = rx_out; o < rx_out + RX_CHANNELS; o++) if (o->state == RX_ASK && rx_uses(o, p)) {
        aud_write(AUD_OUTPUT, aud_output(o->place, 1, p->place, o->slot));
        rx_runs(o);
    }
    p->next = ms + ALIVE_MS;
    if (p->group) return 0;
    /* Changes and signs of life in turns. No change before the packets of a whole interval have been counted: see `twice`. */
    if (p->changed && news && ms - unlocked > 2 * ALIVE_MS) {
        p->next = ms + ALIVE_MS / 2;
        if (!p->owned || p->twice || p->tries >= 4 * TRIES) { end(p, 0, ms); return 0; }
        if (!(p->tries++ & 1)) {
            p->number = ++number; p->changed = 2;
            send_request(p, OP_CHANGE);
            return 1;
        }
    }
    if (!p->from) return 0;
    msg_t m;
    msg_start(&m);
    udp_send(p->mac, p->ip, p->from, PORT_RX_MEDIA + p->place, (msg_text(&m, "KEEPALIVE"), m.n));
    return 1;
}

void rx_flow_reset(uint32_t ms)
{
    for (rx_flow_t *p = rx_flow; p < rx_flow + RX_FLOWS; p++) if (p->state && p->state != FLOW_STOP) end(p, 0, ms);
    rx_latency = 0;
    write_latency();
}
