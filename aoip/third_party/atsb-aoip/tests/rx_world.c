/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* See rx_world.h. */
#include "rx_world.h"
#include "arc.h"
#include "clock.h"
#include "dns.h"
#include "hal.h"
#include "igmp.h"
#include "info.h"
#include "names.h"
#include "net.h"
#include "platform.h"
#include "rx_parts.h"
#include "util.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

world_t world;
unsigned world_hz = 48000;
void (*world_tap)(uint8_t *data, unsigned len);

/* ---- the audio block and the switches */
clock_now_t clk;                                         /* of clock.c, which is not needed here */
static struct { unsigned slots, count, from, words; uint32_t group; } hw_flow[RX_FLOWS];
static struct { unsigned on, flow, slot; } hw_out[RX_CHANNELS];
static uint32_t groups[IGMP_PLACES], hw_latency;
static uint32_t unlocked;                                /* last time without a locked clock */
static unsigned hw_look;

void igmp_want(unsigned place, uint32_t group) { assert(place >= 1 && place < IGMP_PLACES); groups[place] = group; }

void info_changed(unsigned type) { assert(type == 0x0102 || type == 0x0104 || type == 0x0106 || type == 0x0103 || type == 0x0120); }

static void show(void) { aud_reads[AUD_SEC] = hw_flow[hw_look].from << 16 | (hw_flow[hw_look].count & 0xffff); aud_reads[AUD_LOOK] = hw_flow[hw_look].words; }

static void hw_write(unsigned n, uint32_t v)
{
    if (n == AUD_LOOK) { assert(v < RX_FLOWS); hw_look = v; }
    else if (n == AUD_OUTPUT) {
        hw_out[v >> 8].on = v >> 7 & 1; hw_out[v >> 8].flow = v >> 4 & 7; hw_out[v >> 8].slot = v & 7;
    } else if (n == AUD_RX_FLOW) {
        unsigned f = v >> 24, slots = v >> 16 & 15;
        assert(f < RX_FLOWS && slots <= 8);
        hw_flow[f].slots = slots;
        hw_flow[f].group = v >> 20 & 1 ? IPV4(239, 255, v >> 8 & 255, v & 255) : 0;
    } else if (n == AUD_LATENCY) { assert(v >= 24 && v <= 240); hw_latency = v; }
    else assert(!"the receive side writes no other register");
    show();
}

uint32_t world_latency(void) { return hw_latency; }
uint32_t world_group(unsigned place) { return groups[place]; }

/* ---- the messages on their way */
typedef struct letter {
    struct letter *next;
    uint32_t due;
    int      to_unit;                                    /* index; -1: to us */
    uint32_t ip; unsigned port, at, len;                 /* sender, its port, port at the target */
    int      group;
    uint8_t  data[PKT_MAX];
} letter_t;
static letter_t *mail;                                   /* oldest first */
static uint32_t last[UNITS][2];                          /* when the newest letter to and from each unit arrives */

static unsigned chance(unsigned percent) { return (unsigned)rand() % 100 < percent; }

static void post(int unit, int to_us, uint32_t ip, unsigned port, unsigned at, int group, const uint8_t *data, unsigned len)
{
    /* Switches keep the order between two units, and a repeated frame follows at once. */
    uint32_t due = world.ms + 1 + (world.slow ? (unsigned)rand() % world.slow : 0), *before = &last[unit][to_us];
    if ((int32_t)(due - *before) < 0) due = *before;
    *before = due;
    for (int copies = chance(world.twice) ? 2 : 1; copies--; ) {
        if (chance(world.lose)) continue;
        letter_t *l = calloc(1, sizeof *l);
        assert(l && len <= PKT_MAX);
        *l = (letter_t){ 0, due, to_us ? -1 : unit, ip, port, at, len, group, { 0 } };
        memcpy(l->data, data, len);
        letter_t **end = &mail;
        while (*end) end = &(*end)->next;
        *end = l;
    }
}

static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* ---- a sender: its records */
static unsigned add_txt(uint8_t *d, unsigned n, const char *s) { d[n] = (uint8_t)strlen(s); memcpy(d + n + 1, s, d[n]); return n + 1 + d[n]; }

/* One record behind `n` bytes of `d`; its name is at `name`, or is written if that is 0. */
static unsigned add_record(uint8_t *d, unsigned n, unsigned name, const char *full, unsigned type, const uint8_t *data, unsigned len)
{
    if (name) { w16(d + n, 0xc000 | name); n += 2; } else n += dns_put(d + n, full);
    w16(d + n, type); w16(d + n + 2, 0x8001); w16(d + n + 4, 0); w16(d + n + 6, 120); w16(d + n + 8, len);
    memcpy(d + n + 10, data, len);
    return n + 10 + len;
}

/* The records of channel `channel`, or of the multicast bundle `bundle` to `group` if that is 0. */
static void unit_records(unit_t *u, const char *full, unsigned channel, unsigned bundle, uint32_t group)
{
    uint8_t d[PKT_MAX] = { 0 }, txt[300], srv[60] = { 0 };
    unsigned n = DNS_HEAD, t = 0, s = 6;
    char e[64];
    if (channel) {
        t = add_txt(txt, t, "txtvers=2"); t = add_txt(txt, t, "dbcp1=0x1102");
        snprintf(e, sizeof e, "id=%u", channel); t = add_txt(txt, t, e);
        snprintf(e, sizeof e, "nchan=%u", u->nchan); t = add_txt(txt, t, e);
        if (u->bundle2 && channel <= 4) { snprintf(e, sizeof e, "b.%u=%u", u->bundle2, channel); t = add_txt(txt, t, e); }
        if (u->bundle && channel <= 4) { snprintf(e, sizeof e, "b.%u=%u", u->bundle, 5 - channel); t = add_txt(txt, t, e); }
    } else {
        t = add_txt(txt, t, "txtvers=1"); t = add_txt(txt, t, "nchan=4"); snprintf(e, sizeof e, "id=%u", bundle); t = add_txt(txt, t, e);
        snprintf(e, sizeof e, "a.0=%u.%u.%u.%u", group & 255, group >> 8 & 255, group >> 16 & 255, group >> 24); t = add_txt(txt, t, e);
        snprintf(e, sizeof e, "p.0=%u", u->bundle_port); t = add_txt(txt, t, e);
    }
    snprintf(e, sizeof e, "fpp=%s", u->fpp); t = add_txt(txt, t, e);
    snprintf(e, sizeof e, "enc=%s", u->enc); t = add_txt(txt, t, e);
    snprintf(e, sizeof e, "rate=%u", u->rate); t = add_txt(txt, t, e);
    snprintf(e, sizeof e, "latency_ns=%u", u->latency_ns); t = add_txt(txt, t, e);
    t = add_txt(txt, t, "at2");
    w16(srv + 4, u->port); s += dns_put(srv + s, "host.local");
    d[2] = 0x84; w16(d + 6, 2);
    unsigned name = n;
    if (chance(50)) {                                    /* either may come first */
        n = add_record(d, n, 0, full, DNS_SRV, srv, s);
        n = add_record(d, n, u->plain_names ? 0 : name, full, DNS_TXT, txt, t);
    } else {
        n = add_record(d, n, 0, full, DNS_TXT, txt, t);
        n = add_record(d, n, u->plain_names ? 0 : name, full, DNS_SRV, srv, s);
    }
    post((int)(u - world.unit), 1, u->ip, 5353, 5353, 1, d, n);
}

static void unit_question(unit_t *u, const letter_t *l)
{
    char full[128];
    assert(l->len > DNS_HEAD && !(l->data[2] & 0x80) && rd16(l->data + 4) >= 1);
    for (unsigned c = 1; c <= u->channels; c++) {
        snprintf(full, sizeof full, "%02u@%s._netaudio-chan._udp.local", c, u->name);
        if (dns_is(l->data, l->len, DNS_HEAD, full)) unit_records(u, full, c, 0, 0);
    }
    snprintf(full, sizeof full, "%u@%s._netaudio-bund._udp.local", u->bundle, u->name);
    if (u->bundle && dns_is(l->data, l->len, DNS_HEAD, full)) unit_records(u, full, 0, u->bundle, u->group);
    snprintf(full, sizeof full, "%u@%s._netaudio-bund._udp.local", u->bundle2, u->name);
    if (u->bundle2 && dns_is(l->data, l->len, DNS_HEAD, full)) unit_records(u, full, 0, u->bundle2, u->group2);
}

/* ---- a sender: the requests for flows, checked like a strict one does */
static void unit_request(unit_t *u, const letter_t *l)
{
    const uint8_t *d = l->data;
    uint8_t a[32] = { 0 };
    unsigned op = rd16(d + 6), result = 1, n = 10;
    assert(l->len >= 16 && rd16(d) == 0x1102 && rd16(d + 2) == l->len && rd16(d + 8) == 0 && l->port == 14592);
    memcpy(a, d, 8);
    unit_flow_t *f = u->flow;
    if (op == 0x0100) {
        unsigned slots = rd16(d + 22), to = rd16(d + 24), ext = rd16(d + 26 + 2 * slots), some = 0;
        u->asked++;
        assert(rd32(d + 12) == dev.rate->hz && rd32(d + 16) == 24 && rd16(d + 20) == 1 && slots >= 1 && slots <= RX_ASK_SLOTS);
        assert(ext == 28 + 2 * slots && d[ext] == 10 && rd16(d + ext + 2) == 2);
        unsigned host = rd16(d + 10), name = rd16(d + ext + 6);
        assert(host >= ext + 20 && name > host && name < l->len && d[host] && d[name] && !strcmp((const char *)d + host, dev.name));
        assert(to >= ext + 20 && !(to & 3) && to + 8 == l->len && d[to] == 8 && d[to + 1] == 2 && !memcmp(d + to + 4, &net.ip, 4));
        for (unsigned s = 0; s < slots; s++) some |= rd16(d + 26 + 2 * s);
        assert(some);
        while (f < u->flow + UNIT_FLOWS && f->on) f++;
        if (u->refuse) result = u->refuse;
        else if (u->only_samples && rd16(d + ext + 4) != u->only_samples) result = 0x0301;
        else if (world_flows(u) >= u->max_flows || slots > u->nchan) result = 0x0315;
        else {
            static unsigned handle;
            unsigned at = (unsigned)(f - u->flow);
            memset(f, 0, sizeof *f);
            f->on = 1; f->handle = ++handle; f->slots = slots; f->samples = rd16(d + ext + 4); f->port = rd16(d + to + 2);
            if (u->most_samples && f->samples > u->most_samples) f->samples = u->most_samples;
            f->from = 40000 + at + ((unsigned)rand() % 100) * 32; f->heard = f->start = world.ms;
            assert(f->port >= PORT_RX_MEDIA && f->port < PORT_RX_MEDIA + RX_FLOWS);
            for (unsigned s = 0; s < slots; s++) f->id[s] = rd16(d + 26 + 2 * s);
            u->started++;
            w16(a + 10, at); w16(a + 12, f->handle >> 16); w16(a + 14, f->handle);
            n = 16;
        }
    } else {
        unsigned at = rd16(d + 10), handle = rd32(d + 12);
        assert(op == 0x0101 || op == 0x0102);
        f += at;
        if (at >= UNIT_FLOWS || !f->on || f->handle != handle) result = 0x0103;
        else if (op == 0x0101) { assert(l->len == 16); f->on = 0; u->stopped++; }
        else if (u->no_change) result = 0x0022;
        else {
            assert(rd16(d + 16) == f->slots && l->len == 18 + 2 * f->slots);
            for (unsigned s = 0; s < f->slots; s++) f->id[s] = rd16(d + 18 + 2 * s);
            u->changed++;
            memcpy(a + 10, d + 10, 6);
            n = 16;
        }
    }
    w16(a + 2, n); w16(a + 8, result);
    post((int)(u - world.unit), 1, u->ip, l->at, l->port, 0, a, n);
}

static void unit_letter(unit_t *u, const letter_t *l)
{
    if (!u->alive) return;
    if (l->group) { if (l->at == 5353) unit_question(u, l); return; }
    if (l->ip != net.ip) return;
    if (l->at == u->port) { unit_request(u, l); return; }
    for (unsigned i = 0; i < UNIT_FLOWS; i++) if (u->flow[i].on && u->flow[i].from == l->at) {
        assert(l->len == 10 && !memcmp(l->data, "KEEPALIVE", 10));
        if (l->port != u->flow[i].port) {                /* for a flow from before a restart that had the same port: ours ends 3 s
                                                            after it, not counting the time without a clock, when nobody can judge */
            uint32_t since = world.ms - u->flow[i].start, locked = world.ms - unlocked;
            assert((since < locked ? since : locked) <= 3300 + world.slow);
            continue;
        }
        u->flow[i].heard = world.ms;
        world.alive_signs++;
    }
}

/* ---- time */
/* Audio of 1 ms: counts it at the flows of the audio block, and checks what the outputs get. */
static void audio(void)
{
    for (unsigned i = 0; i < UNITS; i++) {
        unit_t *u = &world.unit[i];
        if (!u->alive) continue;
        for (unsigned k = 0; k < UNIT_FLOWS; k++) {
            unit_flow_t *f = &u->flow[k];
            if (!f->on) continue;
            if (!u->no_expiry && world.ms - f->heard > 4000) { f->on = 0; u->expired++; continue; }
            unsigned at = f->port - PORT_RX_MEDIA;
            if (!hw_flow[at].slots || hw_flow[at].group) continue;
            if (!clk.locked) continue;
            for (f->filled += world.ms % 10 ? dev.rate->hz / 1000 : dev.rate->hz / 1000 + dev.rate->hz / 100 % 10; f->filled >= f->samples; f->filled -= f->samples) hw_flow[at].count++;
            hw_flow[at].from = f->from; hw_flow[at].words = f->slots * f->samples;
        }
        for (unsigned at = 0; at < RX_FLOWS; at++) if (hw_flow[at].slots && u->bundle_port == 4321
                                                       && ((u->bundle && hw_flow[at].group == u->group) || (u->bundle2 && hw_flow[at].group == u->group2))) {
            assert(groups[1 + at] == hw_flow[at].group); /* or no switch would let it through */
            if (clk.locked) { hw_flow[at].count += 3; hw_flow[at].from = 50000; hw_flow[at].words = 4 * 16; }
        }
    }
    show();
    for (unsigned out = 0; out < RX_CHANNELS; out++) if (hw_out[out].on) {
        char name[4];
        for (unsigned i = 0; i < UNITS; i++) for (unsigned k = 0; k < UNIT_FLOWS; k++) {
            const unit_flow_t *f = &world.unit[i].flow[k];
            if (!world.unit[i].alive || !f->on || f->port - PORT_RX_MEDIA != hw_out[out].flow || hw_flow[hw_out[out].flow].group) continue;
            snprintf(name, sizeof name, "%02u", f->id[hw_out[out].slot]);
            if (f->slots != hw_flow[hw_out[out].flow].slots || strcmp(name, rx_out[out].channel) || strcmp(world.unit[i].name, rx_out[out].unit))
                if (!world.wrong++ && !world_tap) printf("at %u ms output %u wants %s of %s, gets %s of %s\n", world.ms, out, rx_out[out].channel, rx_out[out].unit, name, world.unit[i].name);
        }
    }
}

unsigned world_plays(unsigned out, const unit_t **who)
{
    unsigned at = hw_out[out].flow, slot = hw_out[out].slot;
    if (!hw_out[out].on || !hw_flow[at].slots) return 0;
    for (unsigned i = 0; i < UNITS; i++) {
        const unit_t *u = *who = &world.unit[i];
        if (!u->alive) continue;
        if (hw_flow[at].group) {
            if (u->bundle && u->group == hw_flow[at].group) return 4 - slot;
            if (u->bundle2 && u->group2 == hw_flow[at].group) return 1 + slot;
            continue;
        }
        for (unsigned k = 0; k < UNIT_FLOWS; k++) if (u->flow[k].on && u->flow[k].port - PORT_RX_MEDIA == at) return u->flow[k].id[slot];
    }
    return 0;
}

unsigned world_flows(const unit_t *u)
{
    unsigned n = 0;
    for (unsigned k = 0; k < UNIT_FLOWS; k++) n += (unsigned)u->flow[k].on;
    return n;
}

static void collect(void)
{
    for (unsigned i = 0; i < sent_n; i++) {
        const sent_t *s = &sent[i];
        int group = s->ip == GROUP_MDNS;
        world.questions += (unsigned)group;
        for (int u = 0; u < UNITS; u++) if (world.unit[u].name[0] && (group || (s->ip == world.unit[u].ip && s->mac[5] == s->ip >> 24)))
            post(u, 0, net.ip, s->from, s->port, group, s->data, s->len);
    }
    sent_n = 0;
}

void world_run(uint32_t ms)
{
    while (ms--) {
        world.ms++;
        if (!clk.locked) unlocked = world.ms;
        audio();
        for (letter_t **at = &mail; *at; ) {
            letter_t *l = *at;
            if ((int32_t)(world.ms - l->due) < 0) { at = &l->next; continue; }
            *at = l->next;
            if (l->to_unit >= 0) unit_letter(&world.unit[l->to_unit], l);
            else {
                uint8_t *copy = malloc(l->len);          /* of its exact size, for the sanitizer */
                assert(copy);
                memcpy(copy, l->data, l->len);
                if (world_tap) world_tap(copy, l->len);
                udp_in_t in = from(l->ip, l->port, l->at, copy, l->len);
                if (l->at == 5353) rx_mdns(&in, world.ms); else if (l->at == PORT_RX_CONTROL) rx_reply(&in, world.ms);
                assert(!sent_n);                         /* they have no way to say that they sent */
                free(copy);
            }
            free(l);
            at = &mail;                                  /* the list may have grown */
        }
        int says = rx_tick(world.ms);
        assert(sent_n == (unsigned)says);
        collect();
    }
}

/* ---- the controller */
unsigned world_arc(const uint8_t *req, unsigned len, const uint8_t **reply, unsigned *n)
{
    static uint8_t last[PKT_MAX];
    uint8_t *copy = malloc(len);
    assert(copy && !sent_n);
    memcpy(copy, req, len);
    udp_in_t in = from(IPV4(169, 254, 9, 9), 50000, PORT_ARC, copy, len);
    int answered = arc_request(&in, world.ms);           /* the real one: rx_arc() has only a part of the answer */
    free(copy);
    assert(sent_n == (unsigned)answered);
    sent_n = 0;
    if (!answered) return 0;
    assert(sent[0].ip == in.ip && sent[0].len < PKT_MAX && rd16(sent[0].data + 2) == sent[0].len);
    memcpy(last, sent[0].data, sent[0].len);
    if (reply) { *reply = last; *n = sent[0].len; }
    return rd16(last + 8);
}

unsigned world_patch(unsigned out, const char *channel, const char *unit)
{
    /* As the controller orders it: room for two entries, the texts from byte 52 on (docs/protocol-notes.md). */
    uint8_t r[128] = { 0x28, 0x09, 0, 0, 0, 7, 0x30, 0x10, 0, 0, 2, 1 };
    unsigned n = 52;
    w16(r + 12, out + 1);
    if (channel) {
        w16(r + 14, n); strcpy((char *)r + n, channel); n += (unsigned)strlen(channel) + 1;
        w16(r + 16, n); strcpy((char *)r + n, unit); n += (unsigned)strlen(unit) + 1;
    }
    w16(r + 2, n);
    return world_arc(r, n, 0, 0);
}

/* ---- set-up */
void world_reset(unsigned seed)
{
    static const uint8_t mac[6] = { 2, 0x53, 0x3d, 0xa0, 0x0b, 0xff };
    srand(seed);
    while (mail) { letter_t *l = mail; mail = l->next; free(l); }
    memset(&world, 0, sizeof world); memset(hw_flow, 0, sizeof hw_flow); memset(hw_out, 0, sizeof hw_out); memset(groups, 0, sizeof groups);
    memset(rx_out, 0, sizeof rx_out); memset(rx_flow, 0, sizeof rx_flow);
    world.ms = (uint32_t)rand() * 2u;                    /* also near the wrap */
    if (seed % 4 == 1) world.ms = 0u - 5000;
    for (unsigned u = 0; u < UNITS; u++) last[u][0] = last[u][1] = world.ms;
    clk.locked = 1;
    aud_hook = hw_write; sent_n = 0; hw_latency = 0;
    device_init(mac, OUT_1_8);
    names_clear();
    dev.rate = rate_find(world_hz);
    assert(dev.rate);
    net.ip = IPV4(169, 254, 7, 9);
    rx_tick(world.ms);
    rx_reset();
}

void world_rate(unsigned hz)
{
    dev.rate = rate_find(hz);
    assert(dev.rate);
    if (dev.rate->dbl && dev.latency_ns > LATENCY_MOST_DBL) dev.latency_ns = LATENCY_MOST_DBL;
    rx_reset();
}

unit_t *world_unit(unsigned i, const char *name, unsigned last_byte)
{
    unit_t *u = &world.unit[i];
    *u = (unit_t){ .ip = IPV4(169, 254, 1, last_byte), .alive = 1, .channels = 16, .nchan = 8, .max_flows = UNIT_FLOWS, .port = 4455,
                   .fpp = "8,2", .enc = "24", .rate = dev.rate->hz, .latency_ns = 1000000, .bundle_port = 4321 };
    strcpy(u->name, name);
    return u;
}

void world_power(unit_t *u, int on)
{
    u->alive = on;
    memset(u->flow, 0, sizeof u->flow);
}
