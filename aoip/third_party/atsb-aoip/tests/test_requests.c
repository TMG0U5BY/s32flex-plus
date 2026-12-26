/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Right, damaged and random datagrams for every parser of discovery, transmit control and settings. Each lies in memory of its exact size,
 * so that the sanitizers see a read outside of it. Whatever they do, every setting stays one that can be, and gain and 48 V, which
 * the real files of the unit keep here, stay as they were. Argument: number of datagrams. */
#include "address.h"
#include "arc.h"
#include "device.h"
#include "hal.h"
#include "info.h"
#include "mdns.h"
#include "names.h"
#include "net.h"
#include "platform.h"
#include "sg.h"
#include "sg_gain.h"
#include "sg_mute.h"
#include "txflow.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned preamp_changes, levels;
void sg_preamp_changed(void) { preamp_changes++; }
int sg_preamp_taken(void) { return 1; }
void sg_level(unsigned ch, unsigned level) { (void)ch; (void)level; levels++; }

static uint32_t seed = 1;
static unsigned rnd(unsigned n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }

/* Requests that are right, to be damaged. */
static const uint8_t start[] =
    "\x11\x02\x00\x48\x00\x01\x01\x00\x00\x00\x00\x38\x00\x00\xbb\x80\x00\x00\x00\x18\x00\x01\x00\x04\x00\x40\x00\x01\x00\x02\x00\x00\x00\x03"
    "\x00\x24\x0a\x00\x00\x02\x00\x08\x00\x3c\0\0\0\0\0\0\0\0\0\0\0\0amp\0a1\0\0\x08\x02\x38\x01\xa9\xfe\x3c\xf9";
static const uint8_t latency[] =
    "\x28\x09\x00\x28\x00\x01\x11\x01\x00\x00\x05\x04\x82\x05\x00\x20\x02\x11\x00\x10\x83\x01\x00\x24\x03\x10\x00\x10\0\0\0\0\x00\x1e\x84\x80\x00\x1e\x84\x80";
static const uint8_t list[] = "\x28\x09\x00\x10\x00\x01\x20\x00\x00\x00\x00\x01\x00\x01\x00\x00";
static const uint8_t change[] = "\x11\x02\x00\x1a\x00\x01\x01\x02\x00\x00\x00\x01\x00\x00\x00\x01\x00\x04\x00\x05\x00\x06\x00\x07\x00\x08";
static const uint8_t question[] = "\0\0\0\0\0\2\0\0\0\0\0\0\x0e" "01@" "SD16-a00bff" "\x0e_netaudio-chan\x04_udp\x05local\0\0\x10\0\1\xc0\x1b\0\x0c\0\1";
static const uint8_t record[] = "\xff\xff\x00\x20\x00\x01\0\0\0\x1d\xc1\xff\xfe\xa1\x72\x3c" "Audinate" "\x07\x3e\x00\x21\0\0\0\x64";
/* Orders on port 8700 and for names: right ones, which are carried out. */
#define ORDER(length, type) "\xff\xff\x00" length "\x00\x01\0\0\0\x1d\xc1\xff\xfe\xa1\x72\x3c" "Audinate" "\x07\x3e\x00" type "\0\0\0\x64"
static const uint8_t address[] = ORDER("\x44", "\x13") "\x01\x1c\x0f\x10\0\0\0\0" "\0\0\0\2" "\x0a\1\2\3" "\xff\xff\0\0" "\0\0\0\0" "\x0a\1\0\1" "\0\2\0\0\0\0\0\0";
static const uint8_t sample_rate[] = ORDER("\x28", "\x81") "\0\0\0\1" "\0\1\x77\0";
static const uint8_t preferred[] = ORDER("\x28", "\x21") "\0\2\0\0" "\1\0\0\0";
static const uint8_t restart[] = ORDER("\x24", "\x90") "\0\1\0\1";
static const uint8_t clear[] = ORDER("\x24", "\x77") "\0\0\0\1";
static const uint8_t unit_name[] = "\x28\x09\x00\x11\x00\x01\x10\x01\x00\x00" "Stage1";
static const uint8_t in_names[] = "\x28\x09\x00\x20\x00\x01\x20\x13\x00\x00\x02\x02\0\0\0\1\0\x18\0\0\0\2\0\x1c" "Vox\0Kik";
static const uint8_t out_names[] = "\x28\x09\x00\x1c\x00\x01\x30\x01\x00\x00\x02\x02\0\1\0\x14\0\x0c\0\x18" "Lef\0Rig";
/* A controller makes multicast flow 8 of inputs 1 to 4, and ends it (docs/protocol-notes.md). */
static const uint8_t make_group[] =
    "\x27\x29\x00\x40\x00\x01\x22\x01\x00\x00\x01\x01\x00\x10\x00\x00\x00\x08\x00\x02\0\0\0\0\0\0\0\0\0\0\x00\x04"
    "\x00\x01\x00\x02\x00\x03\x00\x04\x00\x2c\x00\x00\x0a\x00\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x00\x01\x00\x00";
static const uint8_t end_group[] = "\x27\x29\x00\x10\x00\x01\x22\x02\x00\x00\x00\x01\x00\x00\x00\x08";
static const struct { const uint8_t *p; unsigned len, port; } model[] = {
    { start, sizeof start - 1, PORT_FLOW }, { change, sizeof change - 1, PORT_FLOW }, { latency, sizeof latency - 1, PORT_ARC },
    { list, sizeof list - 1, PORT_ARC }, { list, sizeof list - 1, PORT_CMC }, { question, sizeof question - 1, PORT_MDNS },
    { record, sizeof record - 1, PORT_INFO }, { address, sizeof address - 1, PORT_INFO }, { sample_rate, sizeof sample_rate - 1, PORT_INFO },
    { preferred, sizeof preferred - 1, PORT_INFO }, { restart, sizeof restart - 1, PORT_INFO }, { clear, sizeof clear - 1, PORT_INFO },
    { unit_name, sizeof unit_name, PORT_ARC }, { in_names, sizeof in_names, PORT_ARC }, { out_names, sizeof out_names, PORT_ARC },
    { make_group, sizeof make_group - 1, PORT_ARC }, { end_group, sizeof end_group - 1, PORT_ARC }
};
#define MODELS (sizeof model / sizeof *model)
static const uint16_t codes[] = {
    0x1000, 0x1001, 0x1002, 0x1003, 0x1100, 0x1101, 0x1102, 0x2000, 0x2010, 0x2013, 0x2032, 0x2200, 0x2201, 0x2202, 0x2204, 0x2320, 0x3000, 0x3001, 0x3010,
    0x3300, 0x3401, 0x4100, 0x0100, 0x0101, 0x0102
};

static unsigned flow_slots(void)
{
    unsigned all = 0;
    for (unsigned k = 0; k < TX_FLOWS; k++) {
        const txflow_t *f = &txflow[k];
        assert(f->slots <= TX_SLOTS && (!f->slots || ((f->samples == 8 || f->samples == 16) && f->port && (f->group ? (f->ip & 0xffff) == IPV4(239, 255, 0, 0) : f->cookie))));
        for (unsigned i = 0; i < f->slots; i++) assert(f->input[i] <= TX_CHANNELS);
        all += f->slots;
    }
    return all;
}

/* What must be true of every setting at any time. */
static void settings_right(uint32_t ms)
{
    address_t a;
    char own[2][3];
    assert(dev.rate >= rates && dev.rate < rates + RATES && dev.preferred < 2);
    assert(dev.latency_ns == 1000000 || dev.latency_ns == 2000000 || (!dev.rate->dbl && (dev.latency_ns == 4000000 || dev.latency_ns == 5000000)));
    address_now(&a);
    if (a.by == ADDRESS_FIXED && net.ip) assert((net.ip & 255) && (net.ip & 255) < 224 && (net.ip & 255) != 127 && !(~a.mask & 255) && (net.ip & ~a.mask));
    unsigned n = (unsigned)strlen(dev.name);
    assert(n && n < NAME_MAX_LEN && strspn(dev.name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") == n && dev.name[0] != '-' && dev.name[n - 1] != '-');
    if (ms % 16) return;                                 /* now and then: they are many */
    for (unsigned i = 0; i < TX_CHANNELS + RX_CHANNELS; i++) for (unsigned k = i < NAMES_OUT ? NAMES_IN : NAMES_OUT; k < i; k++) {
        const char *x = names_label(i, own[0]), *y = names_label(k, own[1]);
        assert(*x && strlen(x) < NAME_MAX_LEN && !strpbrk(x, "=.@") && strcmp(x, y));
    }
}

int main(int argc, char **argv)
{
    static const uint8_t mac[6] = { 2, 0x53, 0x3d, 0xa0, 0x0b, 0xff };
    unsigned total = argc > 1 ? (unsigned)atoi(argv[1]) : 100000, answers = 0, flows = 0, longest = 0;
    unsigned done[8] = { 0 };                            /* orders carried out: rate, address, preferred, restart, names of the unit and of inputs,
                                                            a multicast flow made and ended */
    uint32_t ms = 0;
    uint8_t group[TX_FLOWS] = { 0 };
    device_init(mac, OUT_1_8);
    sg_phantom_set(4, 1); sg_gain_want(7, 60);
    for (; ms < 1000; ms++) { sg_mute_tick(ms); sg_gain_tick(ms); }
    unsigned phantom = sg_phantom(), changes = preamp_changes, trims = levels;
    for (unsigned k = 0; k < total; k++) {
        unsigned which = rnd(8) ? rnd(7) : rnd(MODELS),     /* the orders are rarer: many of them end all flows */
                 len = model[which].len;
        if (!rnd(4)) len = rnd(len + 30);
        uint8_t *d = malloc(len + !len);
        assert(d);
        for (unsigned i = 0; i < len; i++) d[i] = i < model[which].len ? model[which].p[i] : (uint8_t)rnd(256);
        for (unsigned n = rnd(4); n-- && len; ) d[rnd(len)] = (uint8_t)(rnd(3) ? rnd(70) : rnd(256));
        if (model[which].port != PORT_MDNS && model[which].port != PORT_INFO && len > 9) {
            if (rnd(8)) { d[2] = (uint8_t)(len >> 8); d[3] = (uint8_t)len; }
            if (!rnd(3)) { unsigned c = codes[rnd(sizeof codes / sizeof *codes)]; d[6] = (uint8_t)(c >> 8); d[7] = (uint8_t)c; }
        }
        if (which == 0 && len > 15 && rnd(8)) for (unsigned i = 0; i < 4; i++) d[12 + i] = (uint8_t)(dev.rate->hz >> (24 - 8 * i));
        if (which == 0 && len > 67 && rnd(2)) d[67] = (uint8_t)rnd(12);      /* other ports: several flows */
        if (which == 1 && len > 15 && rnd(4)) {                              /* the handle of a flow that is there */
            unsigned f = rnd(TX_FLOWS);
            d[11] = (uint8_t)(f + 1); d[14] = (uint8_t)(txflow[f].cookie >> 8); d[15] = (uint8_t)txflow[f].cookie;
        }
        udp_in_t in = from(IPV4(169, 254, 60, 249), 40000, model[which].port, d, len);
        sent_n = 0;
        int said = 0;
        switch (model[which].port) {
        case PORT_ARC: case PORT_CMC: said = arc_request(&in, ms); break;
        case PORT_FLOW: said = txflow_request(&in, ms); break;
        case PORT_MDNS: mdns_query(&in, ms); break;
        default: info_request(&in, ms);
        }
        if (dev.next_rate) { done[0]++; dev.rate = dev.next_rate; dev.next_rate = 0; if (dev.rate->dbl && dev.latency_ns > LATENCY_MOST_DBL) dev.latency_ns = LATENCY_MOST_DBL; txflow_reset(); }
        address_t now;
        address_now(&now);
        done[1] += now.by == ADDRESS_FIXED; done[2] += dev.preferred; done[4] += !strcmp(dev.name, "Stage1"); done[5] += names_given(0);
        for (unsigned f = 0; f < TX_FLOWS; f++) { done[6] += !group[f] && txflow[f].group; done[7] += group[f] && !txflow[f].group; group[f] = txflow[f].group; }
        assert(sg_phantom() == phantom && sg_gain_asked(7) == 60 && preamp_changes == changes && levels == trims);
        assert(sent_n == (unsigned)said);
        if (said) {
            assert(sent[0].len >= MSG_HEAD && sent[0].len < PKT_MAX && rd16(sent[0].data + 2) == sent[0].len && rd16(sent[0].data + 8));
            if (sent[0].len > longest) longest = sent[0].len;
            answers++;
        }
        free(d);
        sent_n = 0;
        int link = address_link(1, ms);
        done[3] += !link;
        address_tick(ms, link);
        settings_right(ms);
        if (!rnd(3) && net.ip) { mdns_tick(ms); info_tick(ms); txflow_tick(ms); }
        for (unsigned i = 0; i < sent_n; i++) assert(sent[i].len < PKT_MAX && (sent[i].ip & 0xf0) == 0xe0);
        if (!rnd(50)) { udp_in_t life = from(IPV4(169, 254, 60, 249), 14337, PORT_TX_MEDIA, (const uint8_t *)"", 0); txflow_alive(rnd(9), &life, ms); }
        unsigned slots = flow_slots();
        assert(slots <= TX_SLOTS_ALL);
        if (slots > flows) flows = slots;
        ms += rnd(200);
    }
    assert(answers > total / 10 && flows > 16);          /* the damage left enough that got through */
    for (unsigned i = 0; i < 8; i++) assert(done[i] > total / 10000);
    printf("requests: %u datagrams, %u answers of up to %u bytes, up to %u channels sent, nothing read or written outside, 48 V and gain untouched\n", total, answers, longest, flows);
    return 0;
}
