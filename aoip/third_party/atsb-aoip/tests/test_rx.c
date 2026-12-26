/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The receive side against the simulated senders of rx_world.c: scenes with one fault each, then random ones with all of them. */
#include "clock.h"
#include "hal.h"
#include "msg.h"
#include "platform.h"
#include "rx_parts.h"
#include "rx_world.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Output `out` plays `channel` of `u` and says so. */
static int plays(unsigned out, const unit_t *u, unsigned channel)
{
    const unit_t *who = 0;
    return rx_out[out].state == RX_RUN && world_plays(out, &who) == channel && who == u;
}

static uint32_t status(unsigned out)
{
    const uint8_t req[16] = { 0x28, 0x09, 0, 16, 0, 1, 0x30, 0, 0, 0, 0, 1, 0, (uint8_t)(out + 1), 0, 0 };
    const uint8_t *a; unsigned n;
    unsigned result = world_arc(req, 16, &a, &n);
    assert((result == MSG_OK || result == MSG_MORE) && a[11] >= 1 && rd16(a + 12) == out + 1);
    return rd32(a + 12 + 12);
}

static void patch_and_play(void)
{
    world_reset(1);
    unit_t *a = world_unit(0, "Mixer", 1), *b = world_unit(1, "Box-2", 2);
    assert(world_latency() == 48);                       /* 1 ms */
    for (unsigned i = 0; i < RX_CHANNELS; i++) assert(status(i) == 0);
    assert(world_patch(0, "05", "Mixer") == MSG_OK && status(0) == 1);
    world_run(1000);
    assert(plays(0, a, 5) && status(0) == 0x01010009 && a->started == 1 && a->flow[0].slots == 4 && a->flow[0].samples == 16);
    /* The next ones of the same sender: the flow is changed, not made again. */
    world_patch(1, "06", "Mixer"); world_patch(2, "07", "Mixer"); world_run(1500);
    assert(plays(0, a, 5) && plays(1, a, 6) && plays(2, a, 7) && a->started == 1 && a->changed >= 1);
    /* One channel at two outputs needs one slot; another sender another flow. */
    world_patch(3, "05", "Mixer"); world_patch(4, "16", "Box-2"); world_run(1500);
    assert(plays(3, a, 5) && plays(4, b, 16) && a->started == 1 && b->started == 1);
    /* More than four: a second flow. The digital outputs are outputs like the others. */
    world_patch(5, "01", "Mixer"); world_patch(11, "02", "Mixer"); world_run(1500);
    assert(plays(5, a, 1) && plays(11, a, 2) && a->started == 2);
    /* The same order again changes nothing. */
    unsigned asked = a->asked + a->changed; uint8_t changes = rx_changes;
    world_patch(0, "05", "Mixer"); world_run(1000);
    assert(a->asked + a->changed == asked && rx_changes == changes && plays(0, a, 5));
    /* Another channel at an output, then the end of all. */
    world_patch(0, "09", "Mixer"); world_run(1500);
    assert(plays(0, a, 9) && plays(3, a, 5));
    for (unsigned i = 0; i < RX_CHANNELS; i++) assert(world_patch(i, 0, 0) == MSG_OK);
    assert(world_patch(RX_CHANNELS, 0, 0) == 0x8101);    /* done, but for an output that we do not have */
    const unit_t *who;
    assert(!world_plays(0, &who) && status(0) == 0);
    world_run(1500);
    assert(!world_flows(a) && !world_flows(b) && a->stopped == 2 && !a->expired && !world.wrong);
}

static void all_at_once(void)
{
    world_reset(2);
    unit_t *a = world_unit(0, "Mixer", 1);
    char name[4];
    for (unsigned i = 0; i < RX_CHANNELS; i++) { snprintf(name, sizeof name, "%02u", 16 - i); world_patch(i, name, "Mixer"); }
    world_run(1000);
    for (unsigned i = 0; i < RX_CHANNELS; i++) assert(plays(i, a, 16 - i));
    assert(a->started == 4 && !a->changed);
    uint32_t before = world.alive_signs;
    world_run(10000);
    assert(world.alive_signs - before >= 152 && world.alive_signs - before <= 168 && a->started == 4);   /* 4 a second for each flow */
}

static void eight_senders(void)
{
    world_reset(3);
    unit_t *u[UNITS]; char name[8];
    for (unsigned i = 0; i < UNITS; i++) { snprintf(name, sizeof name, "U-%u", i); u[i] = world_unit(i, name, 10 + i); u[i]->nchan = 1 + i; }
    u[5]->port = 5555;                                   /* the port comes from the record */
    u[4]->latency_ns = 4000000; u[3]->fpp = "60,2"; u[2]->enc = "16 24 32"; u[1]->plain_names = 1;
    for (unsigned i = 0; i < 8; i++) { snprintf(name, sizeof name, "U-%u", i % UNITS); world_patch(i, i < UNITS ? "03" : "04", name); }
    world_run(2000);
    for (unsigned i = 0; i < 8; i++) assert(plays(i, u[i % UNITS], i < UNITS ? 3 : 4));
    assert(u[0]->started == 2 && u[1]->started == 1 && u[3]->flow[0].samples == 60 && world_latency() == 192);
    world_patch(4, 0, 0); world_run(500);
    assert(world_latency() == 84);                       /* 60 samples need more than the 1 ms chosen */
    dev.latency_ns = 2000000; world_run(100);
    assert(world_latency() == 96);
}

static void multicast(void)
{
    world_reset(4);
    unit_t *a = world_unit(0, "Stage", 1);
    a->bundle = 32; a->group = IPV4(239, 255, 201, 92);
    world_patch(0, "01", "Stage"); world_patch(1, "04", "Stage"); world_patch(2, "09", "Stage"); world_run(1500);
    assert(plays(0, a, 1) && plays(1, a, 4) && plays(2, a, 9) && a->started == 1 && status(0) == 0x0101000a && status(2) == 0x01010009);
    unsigned f = rx_out[0].flow;
    assert(rx_out[1].flow == f && world_group(1 + f) == a->group && world.alive_signs);
    world_patch(0, 0, 0); assert(world_group(1 + f)); world_patch(1, 0, 0); assert(!world_group(1 + f));
    /* The bundle goes: the channel comes by unicast. */
    world_patch(0, "01", "Stage"); world_run(1500); assert(status(0) == 0x0101000a);
    a->bundle = 0; world_run(6000);
    assert(plays(0, a, 1) && status(0) == 0x01010009 && !world_group(1 + rx_out[0].flow));
    /* A bundle that we cannot receive is none. */
    a->bundle = 7; a->group = IPV4(239, 69, 1, 1); world_patch(3, "02", "Stage"); world_run(3000);
    assert(plays(3, a, 2) && status(3) == 0x01010009);
    /* A channel in two bundles: one of them is taken, with its own position. The name of the second with the position of the first
     * once made an output play another channel, and say that it plays its own. */
    world_reset(14);
    a = world_unit(0, "Stage", 1);
    a->bundle = 345; a->group = IPV4(239, 255, 201, 92); a->bundle2 = 12; a->group2 = IPV4(239, 255, 9, 9);
    world_patch(0, "01", "Stage"); world_patch(1, "03", "Stage"); world_run(1500);
    assert(plays(0, a, 1) && plays(1, a, 3) && status(0) == 0x0101000a && world_group(1 + rx_out[0].flow) == a->group2);
}

static void sender_comes_and_goes(void)
{
    world_reset(5);
    unit_t *a = world_unit(0, "Mixer", 1);
    world_power(a, 0);
    world_patch(0, "01", "Mixer"); world_patch(1, "02", "Mixer"); world_run(60000);
    assert(status(0) == 1 && world.questions >= 14 && world.questions <= 18);      /* 0, 1, 3, 7, 15, 31, 47 s */
    world_power(a, 1); world_run(17000);
    assert(plays(0, a, 1) && plays(1, a, 2));
    /* A restart: found again in a few seconds. */
    world_power(a, 0); world_run(1000); world_power(a, 1); world_run(6000);
    assert(plays(0, a, 1) && plays(1, a, 2) && world_flows(a) == 1);
    /* Another address. */
    world_power(a, 0); world_run(5000); assert(status(0) == 1);
    a->ip = IPV4(169, 254, 1, 77); world_power(a, 1); world_run(17000);
    assert(plays(0, a, 1) && plays(1, a, 2) && world_flows(a) == 1);
    /* Our link was away. */
    rx_reset(); assert(rx_out[0].state == RX_SEARCH); world_run(3000);
    assert(plays(0, a, 1) && plays(1, a, 2) && world_flows(a) == 1 && !world.wrong);
}

static void refusals(void)
{
    world_reset(6);
    unit_t *a = world_unit(0, "Mixer", 1), *b = world_unit(1, "Other", 2), *c = world_unit(2, "Odd", 3);
    a->refuse = 0x0315; world_patch(0, "01", "Mixer"); world_run(500);
    assert(rx_out[0].state == RX_REFUSED && status(0) == 0x14);
    world_run(60000); assert(a->asked >= 4 && a->asked <= 8);
    a->refuse = 0; world_run(17000); assert(plays(0, a, 1) && status(0) == 0x01010009);
    b->rate = 96000; world_patch(1, "01", "Other"); world_run(500); assert(status(1) == 0x10);
    b->rate = 48000; b->enc = "16"; world_patch(1, "01", "Other"); world_run(500); assert(status(1) == 0x10 && !b->asked);
    b->enc = "24"; world_patch(1, "01", "Other"); world_run(1000); assert(plays(1, b, 1));
    /* Takes no other packet size than its first number: the second attempt keeps to it. */
    c->only_samples = 8; world_patch(2, "03", "Odd"); world_run(5000); assert(plays(2, c, 3) && c->asked == 2);
    /* A sender that cannot change a flow: a new one for all channels, the others are back at once. */
    a->no_change = 1; world_patch(3, "02", "Mixer"); world_run(3000);
    assert(plays(0, a, 1) && plays(3, a, 2) && world_flows(a) == 1 && !world.wrong);
}

/* Without a locked clock no audio is taken: nothing is asked for, and what is there survives. */
static void no_clock(void)
{
    world_reset(9);
    unit_t *a = world_unit(0, "Mixer", 1);
    clk.locked = 0; world_patch(0, "01", "Mixer"); world_run(40000);
    assert(!a->asked && status(0) == 8);
    clk.locked = 1; world_run(1000); assert(plays(0, a, 1));
    clk.locked = 0; world_run(20000); clk.locked = 1; world_run(100);
    assert(plays(0, a, 1) && a->started == 1 && !a->stopped && !a->expired);
}

/* The answer is lost, the clock too, and the repeated request has one more channel: two flows with different channels to one port. */
static void asked_twice(void)
{
    world_reset(10);
    unit_t *a = world_unit(0, "Mixer", 1);
    world_patch(0, "04", "Mixer");
    while (rx_flow[0].state != FLOW_ASKED) world_run(1);
    world.lose = 100; clk.locked = 0; world_run(5); world.lose = 0;
    world_patch(1, "12", "Mixer"); world_run(1500);
    assert(a->started == 2);
    clk.locked = 1; world_run(12000);
    assert(plays(0, a, 4) && plays(1, a, 12) && world_flows(a) == 1 && !world.wrong);
}

/* The network repeats a request, one of the two answers is lost, and the clock too: only the count of packets can tell afterwards. */
static void made_twice(void)
{
    world_reset(11);
    unit_t *a = world_unit(0, "Mixer", 1);
    world_patch(0, "03", "Mixer"); world_run(1000); assert(plays(0, a, 3));
    clk.locked = 0; world_run(500);
    a->flow[1] = a->flow[0]; a->flow[1].handle = 99; a->flow[1].from = 45000;
    world_patch(1, "09", "Mixer"); world_run(1000);
    assert(!a->changed);
    clk.locked = 1; world_run(12000);
    assert(plays(0, a, 3) && plays(1, a, 9) && world_flows(a) == 1 && !a->changed && !world.wrong);
}

/* A sender may take a request and send smaller packets than asked for, as our own does above 48 kHz: 16 samples, not 32. More packets, but one
 * flow: the next channel is added to it, and the output that plays hears nothing of that. A flow made twice is still told apart. */
static void smaller_packets(void)
{
    static const struct { unsigned hz, most; } r[] = { { 44100, 8 }, { 48000, 8 }, { 88200, 16 }, { 96000, 16 }, { 96000, 8 } };
    for (unsigned i = 0; i < 5; i++) {
        world_hz = r[i].hz;
        world_reset(40 + i);
        unit_t *a = world_unit(0, "Box-2", 1);
        a->fpp = "8,8"; a->most_samples = r[i].most;
        world_patch(0, "05", "Box-2"); world_run(2000);
        assert(plays(0, a, 5) && a->flow[0].samples == r[i].most);
        world_patch(1, "06", "Box-2");
        for (unsigned t = 0; t < 3000; t++) { world_run(1); assert(plays(0, a, 5)); }
        assert(plays(1, a, 6) && a->started == 1 && a->changed >= 1 && !a->stopped);
        a->flow[1] = a->flow[0]; a->flow[1].handle = 99; a->flow[1].from = 45000;
        world_run(1000);
        unsigned changed = a->changed;
        world_patch(2, "09", "Box-2"); world_run(12000);
        assert(plays(0, a, 5) && plays(1, a, 6) && plays(2, a, 9) && world_flows(a) == 1 && a->changed == changed && !world.wrong);
    }
    world_hz = 48000;
}

/* We restart while a sender goes on sending to a port of ours: its audio reaches nobody. */
static void old_audio(void)
{
    world_reset(8);
    unit_t *a = world_unit(0, "Mixer", 1), *b = world_unit(1, "Other", 2);
    a->no_expiry = 1; clk.locked = 0;
    a->flow[0] = (unit_flow_t){ .on = 1, .handle = 1, .slots = 4, .samples = 16, .from = 40000, .port = PORT_RX_MEDIA, .id = { 1, 2, 3, 4 } };
    world_patch(0, "02", "Other"); world_patch(1, "09", "Mixer"); world_run(3000); clk.locked = 1; world_run(3000);
    assert(plays(0, b, 2) && plays(1, a, 9) && !world.wrong && rx_out[0].flow && rx_out[1].flow);
}

/* An answer that does not come, or late: the audio comes all the same; and what an old sender still sends goes to nobody. */
static void lost_answers(void)
{
    world_reset(7);
    unit_t *a = world_unit(0, "Mixer", 1), *b = world_unit(1, "Other", 2);
    world.slow = 1500;
    world_patch(0, "01", "Mixer"); world_run(20000); assert(plays(0, a, 1));
    world.slow = 0; a->no_expiry = 1; world_run(6000);
    world.lose = 100;                                    /* it never hears that it should stop */
    world_patch(0, 0, 0); world_run(20000); assert(world_flows(a));
    world.lose = 0;
    for (unsigned i = 0; i < RX_CHANNELS; i++) world_patch(i, "02", "Other");
    world_run(3000);
    for (unsigned i = 0; i < RX_CHANNELS; i++) assert(plays(i, b, 2));
    assert(!world.wrong);
}

/* The other sample rates: packets, latency and limits are times. */
static void rates_of_all(void)
{
    static const struct { unsigned hz, samples, ms1, most; } r[] = {
        { 44100, 16, 45, 224 }, { 48000, 16, 48, 224 }, { 88200, 32, 89, 224 }, { 96000, 32, 96, 224 } };
    for (unsigned i = 0; i < 4; i++) {
        world_hz = r[i].hz;
        world_reset(20 + i);
        unit_t *a = world_unit(0, "Mixer", 1), *b = world_unit(1, "Other", 2), *c = world_unit(2, "Slow", 3), *d = world_unit(3, "Odd", 4);
        assert(world_latency() == r[i].ms1);
        world_patch(0, "05", "Mixer"); world_run(1000);
        assert(plays(0, a, 5) && a->flow[0].samples == r[i].samples && world_latency() == r[i].ms1);
        /* One channel to eight outputs. The last one has asked when the others are patched: the answer serves them too, before their first
         * attempt, and the packets are no smaller for it. */
        unit_t *e = world_unit(4, "Shared", 5);
        unsigned before = world.questions;
        world_patch(RX_CHANNELS - 1, "03", "Shared");
        while (world.questions == before) world_run(1);
        for (unsigned out = 4; out < RX_CHANNELS - 1; out++) world_patch(out, "03", "Shared");
        world_run(1000);
        for (unsigned out = 4; out < RX_CHANNELS; out++) assert(plays(out, e, 3));
        assert(e->started == 1 && e->flow[0].samples == r[i].samples);
        for (unsigned out = 4; out < RX_CHANNELS; out++) world_patch(out, 0, 0);
        c->latency_ns = 10000000; world_patch(1, "01", "Slow"); world_run(1000);        /* a computer: more than the outputs remember */
        assert(plays(1, c, 1) && world_latency() == r[i].most);
        world_patch(1, 0, 0); d->only_samples = 8; world_patch(2, "02", "Odd"); world_run(5000);
        assert(plays(2, d, 2) && d->flow[0].samples == 8);
        world_run(20000); assert(a->started == 1 && !a->stopped);         /* not taken for two flows */
        /* The rate changes while it plays: all flows end, senders of the old rate have the wrong format, and are heard again with ours. */
        unsigned to = r[(i + 2) % 4].hz;
        b->rate = to; world_patch(3, "07", "Other"); world_run(1000); assert(status(3) == 0x10);
        world_rate(to); world_run(1000);
        assert(world_latency() == r[(i + 2) % 4].ms1 && plays(3, b, 7) && status(0) == 0x10 && !world_flows(a));
        a->rate = to; world_run(17000);                  /* every second attempt keeps to the smallest packet of the sender */
        assert(plays(0, a, 5) && (a->flow[0].samples == r[(i + 2) % 4].samples || a->flow[0].samples == 8) && plays(3, b, 7) && !world.wrong);
    }
    world_hz = 48000;
}

/* The latency that the outputs take by themselves with 1 ms chosen, for the packets that senders use: 1 ms, or the length of a packet and 0.5 ms for
 * its way if that is more. sim/test_audio_rx.py plays packets that come late by a few switches with these same numbers. */
static void latency_of_packets(void)
{
    static const struct { unsigned hz, latency[3]; } r[] = { { 44100, { 45, 56, 88 } }, { 48000, { 48, 56, 88 } }, { 88200, { 89, 89, 112 } }, { 96000, { 96, 96, 112 } } };
    for (unsigned i = 0; i < 4; i++) for (unsigned k = 0; k < 3; k++) {
        world_hz = r[i].hz;
        world_reset(30 + i);
        unit_t *a = world_unit(0, "Mixer", 1);
        a->only_samples = 16u << k; a->fpp = k == 0 ? "16,16" : k == 1 ? "32,32" : "64,64";
        world_patch(0, "05", "Mixer"); world_run(5000);
        assert(plays(0, a, 5) && a->flow[0].samples == 16u << k && world_latency() == r[i].latency[k] && rx_latency == world_latency());
        world_patch(0, 0, 0); world_run(500);
        assert(world_latency() == r[i].latency[0]);      /* the 1 ms again when the sender is gone */
    }
    world_hz = 48000;
}

/* Everything at random for a minute, then quiet: all must be right in the end. */
static void anything(unsigned seed)
{
    unit_t *u[UNITS]; char name[8], wanted[RX_CHANNELS][2][8];
    world_reset(seed);
    memset(wanted, 0, sizeof wanted);
    for (unsigned i = 0; i < UNITS; i++) {
        snprintf(name, sizeof name, "U-%u", i); u[i] = world_unit(i, name, 10 + i);
        u[i]->nchan = 1u + (unsigned)rand() % 8; u[i]->no_change = !(rand() % 4); u[i]->plain_names = rand() & 1;
        if (!(rand() % 3)) { u[i]->bundle = 32 + i; u[i]->group = IPV4(239, 255, 1, i); }
    }
    world.lose = (unsigned)rand() % 40; world.twice = (unsigned)rand() % 40; world.slow = (unsigned)rand() % 1500;
    for (unsigned k = 0; k < 60; k++) {
        unsigned i = (unsigned)rand() % UNITS, out = (unsigned)rand() % RX_CHANNELS;
        if (!(rand() % 8)) clk.locked ^= 1;
        switch (rand() % 6) {
        case 0: world_power(u[i], !u[i]->alive); break;
        case 1: if (!u[i]->alive) u[i]->ip = IPV4(169, 254, 1, 100 + 20 * i + (unsigned)rand() % 20); break;
        case 2: u[i]->refuse = u[i]->refuse ? 0 : 0x03f0; break;
        case 3: world_patch(out, 0, 0); wanted[out][0][0] = 0; break;
        default:
            snprintf(wanted[out][0], sizeof wanted[out][0], "%02u", 1 + (unsigned)rand() % 16); strcpy(wanted[out][1], u[i]->name);
            world_patch(out, wanted[out][0], wanted[out][1]);
        }
        world_run(1 + (unsigned)rand() % 2000);
    }
    world.lose = world.twice = world.slow = 0; clk.locked = 1;
    for (unsigned i = 0; i < UNITS; i++) { if (!u[i]->alive) world_power(u[i], 1); u[i]->refuse = 0; }
    world_run(45000);
    unsigned taken = 0;                                  /* senders with 1 or 2 channels a flow can need more than there are */
    for (unsigned f = 0; f < RX_FLOWS; f++) taken += rx_flow[f].state == FLOW_ON;
    for (unsigned i = 0; i < RX_CHANNELS; i++) {
        const unit_t *who = 0;
        if (!wanted[i][0][0]) { assert(!world_plays(i, &who) && !status(i)); continue; }
        if (taken == RX_FLOWS && status(i) == WHY_NO_RX) continue;
        if (rx_out[i].state != RX_RUN || world_plays(i, &who) != (unsigned)atoi(wanted[i][0]) || strcmp(who->name, wanted[i][1])) {
            printf("seed %u: output %u state %u status %x\n", seed, i, rx_out[i].state, status(i)); exit(1);
        }
    }
    if (world.wrong) { printf("seed %u: a wrong channel at an output, %u times\n", seed, world.wrong); exit(1); }
    for (unsigned i = 0; i < UNITS; i++) for (unsigned k = 0; k < UNIT_FLOWS; k++) if (u[i]->flow[k].on) {
        unsigned used = 0;                               /* no flow is left behind */
        for (unsigned o = 0; o < RX_CHANNELS; o++) used |= rx_out[o].state == RX_RUN && rx_out[o].flow == u[i]->flow[k].port - PORT_RX_MEDIA;
        if (!used) { printf("seed %u: a flow of nobody\n", seed); exit(1); }
    }
}

int main(int argc, char **argv)
{
    unsigned seeds = argc > 1 ? (unsigned)atoi(argv[1]) : 20, first = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
    patch_and_play(); all_at_once(); eight_senders(); multicast(); sender_comes_and_goes(); refusals(); lost_answers(); old_audio(); no_clock(); asked_twice(); made_twice(); smaller_packets(); rates_of_all(); latency_of_packets();
    static const unsigned hz[] = { 48000, 44100, 48000, 88200, 96000 };
    for (unsigned s = first; s < first + seeds; s++) { world_hz = hz[s % 5]; anything(s); }
    printf("rx: 14 scenes and %u random ones right, at 44.1, 48, 88.2 and 96 kHz\n", seeds);
    return 0;
}
