/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
 * Adapted from Inferno-FPGA, Copyright 2025-2026 Nick, Apache-2.0: LICENSES/Inferno-FPGA-NOTICE.txt */
/* Requests of a controller. See arc.h. Which codes there are and what the fields mean: docs/protocol-notes.md. The answers follow
 * Inferno-FPGA (Apache-2.0, its Arc and CMC files), where they were checked against real units and a controller;
 * the bytes are rearranged as tables, and the values are ours. */
#include "arc.h"
#include "device.h"
#include "names.h"
#include "net.h"
#include "rx.h"
#include "stencil.h"
#include "txflow.h"
#include "version.h"
#include <stddef.h>
#include <string.h>

enum { ARC_NO_FRONTEND = 0x0030 };       /* what real units answer when a service is not there */
enum { UNIT_NAME = offsetof(device_t, name) };

/* ---- answers without lists; values from `dev` */

/* 0x1000: how much of everything there is, and what it can do: 0x0010, the inputs can be renamed; 0x0020, a controller can make multicast
 * flows of them (0x2201). No 0x1000: that would be the newer requests for flows (0x2601). */
static const uint8_t counts[] = {
    22, 0, 0x30, 0, TX_CHANNELS, 0, RX_CHANNELS, 0, 4, 0, TX_SLOTS, 0, RX_SLOTS, 0, TX_FLOWS, 0, RX_FLOWS, 0, TX_CHANNELS + RX_CHANNELS, 0, 1, 0, 1,
    STENCIL_ZEROS(24), 0
};
/* 0x1003: 48 bytes of offsets and versions (the same as in the arc record of mdns.c), then the name twice in 32 bytes each. answer()
 * puts the model (version.h) and the revision behind them. */
static const uint8_t names[] = {
    10, 0, 0x1c, 0, 0x1c, 0, 0x28, 0, 124, 0, 124 + sizeof FW_MODEL, STENCIL_ZEROS(8),
    8, 5, 0, 0, 60, 0, 92, 0, 60, STENCIL_ZEROS(4),
    16, 0x0a, 0x0a, 0, 0, 0x04, 0x04, 0, 0, 0x28, 0x09, 0x02, 0x04, 0x12, 0, 0x10, 0x04, STENCIL_ZEROS(4),
    STENCIL_VALUE(UNIT_NAME, NAME_MAX_LEN), STENCIL_VALUE(UNIT_NAME, NAME_MAX_LEN), 0
};
/* 0x1100: properties, each with a value of 16 bits, or with bit 15 of its number set the offset of a longer one behind the list.
 * 0x1102: the same list with the access to each: 3 can be set. Properties of AES67 are left out. */
enum { PROPERTIES = 27, VALUES = MSG_HEAD + 2 + 4 * PROPERTIES, AT_LATENCY = VALUES + 24, AT_MOST = VALUES + 28 };
static const uint8_t properties[] = {
    2 + 4 * PROPERTIES, PROPERTIES, PROPERTIES,      /* places, and how many are used: values begin behind the places */
    0x80, 0x20, 0, VALUES,       0x80, 0x21, 0, VALUES + 4,           /* sample rate, clock domain (the default one: zeros) */
    0x00, 0x22, 0, 1,            0x00, 0x23, 0, SAMPLE_BITS,  0x00, 0x24, 0, 1,
    0x02, 0x01, 0, 1,            0x82, 0x04, 0, VALUES + 20,          /* latency of multicast flows */
    0x82, 0x05, 0, AT_LATENCY,   0x02, 0x0a, 0, 0,            0x02, 0x0b, 0, 0,
    0x02, 0x10, 0, 16,           0x02, 0x11, 0, 16,           0x02, 0x12, 0, 48,
    0x02, 0x13, 0, 8,            0x02, 0x14, 0, 16,                   /* fewest and most samples a packet that we send */
    0x83, 0x01, 0, AT_LATENCY,   0x83, 0x06, 0, VALUES + 20,          /* latency of our outputs, the least possible, */
    0x83, 0x02, 0, AT_MOST,      0x83, 0x21, 0, VALUES + 32,          /* the most */
    0x03, 0x10, 0, 16,           0x03, 0x11, 0, 8,            0x03, 0x12, 0, 48,
    0x03, 0x03, 0, 4,            0x83, 0xf0, 0, VALUES + 36,  0x06, 0x01, 0, 0,   0x03, 0x09, 0, 3,   0x02, 0x09, 0, 1,
    STENCIL_ZEROS(20),                                                /* the rate: answer() */
    20, 0, 0x0f, 0x42, 0x40, 0, 0, 0, 0, 0, 0x4c, 0x4b, 0x40, 0, 0x1e, 0x84, 0x80, 0, 0, 0, 5, 0
};
static const uint8_t property_access[] = {
    2 + 4 * PROPERTIES, 0, PROPERTIES,
    0x80, 0x20, 0, 1,  0x80, 0x21, 0, 3,  0x00, 0x22, 0, 3,  0x00, 0x23, 0, 3,  0x00, 0x24, 0, 1,  0x02, 0x01, 0, 3,  0x82, 0x04, 0, 3,
    0x82, 0x05, 0, 3,  0x02, 0x0a, 0, 1,  0x02, 0x0b, 0, 1,  0x02, 0x10, 0, 3,  0x02, 0x11, 0, 3,  0x02, 0x12, 0, 3,  0x02, 0x13, 0, 1,
    0x02, 0x14, 0, 1,  0x83, 0x01, 0, 3,  0x83, 0x06, 0, 1,  0x83, 0x02, 0, 1,  0x83, 0x21, 0, 1,  0x03, 0x10, 0, 1,  0x03, 0x11, 0, 1,
    0x03, 0x12, 0, 1,  0x03, 0x03, 0, 3,  0x83, 0xf0, 0, 1,  0x06, 0x01, 0, 1,  0x03, 0x09, 0, 1,  0x02, 0x09, 0, 1, 0
};
/* 0x3300: the UDP ports that receivers use, 14336 to 14589 for unicast. Without it a controller speaks of different clock domains. */
static const uint8_t rx_ports[] = { 8, 0x38, 0, 0x38, 0xfd, 0x38, 0xfe, 0x38, 0xff, 0 };
static const uint8_t empty[] = { STENCIL_ZEROS(2), 0 };
static const uint8_t nothing[] = { 0 };

static const struct { uint16_t op, result; const uint8_t *content; } fixed[] = {
    { 0x1000, MSG_OK, counts }, { 0x1003, MSG_OK, names }, { 0x1100, MSG_OK, properties },
    { 0x1102, MSG_OK, property_access }, { 0x3300, MSG_OK, rx_ports },
    { 0x2032, MSG_OK, empty }, { 0x2204, MSG_OK, empty },            /* formats and labels: none beyond what 0x2000 says */
    { 0x2320, ARC_NO_FRONTEND, nothing }, { 0x4100, ARC_NO_FRONTEND, nothing }
};

/* ---- lists */
unsigned arc_format(msg_t *m)
{
    static const uint8_t format[] = { 12, 1, 1, 0, SAMPLE_BITS, 4, 0, 0, SAMPLE_BITS, 0, SAMPLE_BITS, 0, 4, 0 };
    unsigned at = m->n;
    msg_put(m, dev.rate->hz, 4);
    stencil_put(m, format, 0);
    return at;
}

unsigned arc_list(msg_t *m, unsigned items, unsigned size)
{
    msg_put(m, items << 8 | items, 2);
    unsigned at = m->n;
    while (items--) msg_bytes(m, 0, size);
    return at;
}

/* First item that a request for a list wants, 1 if it does not say. */
static unsigned first_item(const uint8_t *req, unsigned len)
{
    unsigned first = len >= 14 ? rd16(req + 12) : 1;
    return first ? first : 1;
}

/* 0x2000: our inputs, number, format and default name; 0x2010: their names as given by a controller. The list is cut at the
 * packet limit and the controller asks again from the next channel (MSG_MORE). */
static unsigned channels(msg_t *m, int friendly, const uint8_t *req, unsigned len)
{
    unsigned ch = first_item(req, len), size = friendly ? 6 : 8, format = 0;
    unsigned room = PKT_MAX - MSG_HEAD - 2 - (friendly ? 4 : ARC_FORMAT), items = 0;
    char own[3];
    for (unsigned c = ch; c <= TX_CHANNELS; c++) {
        const char *name = names_label(NAMES_IN + c - 1, own);
        if (!friendly) { channel_name(c, own); name = own; }
        unsigned need = size + (unsigned)strlen(name) + 1;
        if (need > room) break;
        room -= need;
        items++;
    }
    unsigned at = arc_list(m, items, size);
    if (friendly) msg_put(m, 0, 4);
    else format = arc_format(m);
    for (unsigned i = 0; i < items; i++, ch++, at += size) {
        char own2[3];
        const char *name = names_label(NAMES_IN + ch - 1, own2);
        if (!friendly) { channel_name(ch, own2); name = own2; }
        msg_at16(m, at, ch);
        msg_at16(m, at + 2, friendly ? ch : 7);
        if (!friendly) msg_at16(m, at + 4, format);
        msg_at16(m, at + size - 2, msg_text(m, name));
    }
    return ch <= TX_CHANNELS ? MSG_MORE : MSG_OK;
}

/* 0x2200: the transmit flows in use. All of them fit: 8 of 4 channels, or 4 of 8. So no list of this file has a second page. */
static unsigned flows(msg_t *m, const uint8_t *req, unsigned len)
{
    unsigned list = arc_list(m, TX_FLOWS, 2), n = 0;
    for (unsigned k = first_item(req, len) - 1; k < TX_FLOWS; k++) {
        const txflow_t *f = &txflow[k];
        char name[3];
        if (!f->slots) continue;
        channel_name(k + 1, name);
        unsigned text = msg_text(m, name);
        msg_align(m);
        unsigned at = m->n, more = at + 18 + 2 * f->slots;
        msg_put(m, (k + 1) << 16 | (f->group ? 0x02 : 0x11), 4);     /* 0x11: made by a receiver, unicast; 0x02: by a controller */
        msg_put(m, dev.rate->hz, 4);
        msg_put(m, SAMPLE_BITS, 4);
        msg_put(m, 1 << 16 | f->slots, 4);           /* one target */
        msg_put(m, 0, 2);
        for (unsigned i = 0; i < f->slots; i++) msg_put(m, f->input[i], 2);
        msg_put(m, 0, 2);
        msg_align(m);
        msg_at16(m, at + 16, m->n);
        msg_put(m, 0x0802u << 16 | f->port, 4); msg_bytes(m, &f->ip, 4);
        msg_at16(m, more, m->n);
        msg_put(m, 0x0a000001, 4); msg_put(m, 0, 4); /* 20 bytes; sends; names of receiver and of its flow: not kept */
        msg_put(m, (uint32_t)f->samples << 16 | text, 4);
        msg_put(m, TX_LATENCY_NS, 4); msg_put(m, 0, 4);
        msg_at16(m, list + 2 * n++, at);
    }
    m->p[list - 1] = (uint8_t)n;
    return MSG_OK;
}

/* 0x2201: a controller makes multicast flows. A list of records as in 0x2200: number, 0x0002, rate and sample size (0: ours), targets (0: the
 * unit chooses the group), channels. Answer: how many were made, 0, their numbers. 0x2202 ends flows: how many, 0, their numbers. */
static unsigned groups(msg_t *m, int end, const uint8_t *req, unsigned len)
{
    unsigned result = MSG_UNKNOWN, n_made = 0;
    uint8_t made[TX_FLOWS];
    if (end) {
        for (unsigned i = 0; 16 + 2 * i <= len && i < rd16(req + 10); i++) {
            unsigned id = rd16(req + 14 + 2 * i);
            if (id) txflow_group_end(id);        /* 0 is no flow, but all of them for txflow.c */
        }
        return MSG_OK;
    }
    for (unsigned i = 0; 14 + 2 * i <= len && i < req[11]; i++) {
        unsigned at = rd16(req + 12 + 2 * i), n;
        if (at + 16 > len || at + 16 + 2 * (n = rd16(req + at + 14)) > len) continue;
        const uint8_t *r = req + at;
        if (rd16(r + 2) != 2 || rd16(r + 12) || (rd32(r + 4) && rd32(r + 4) != dev.rate->hz) || (rd32(r + 8) && rd32(r + 8) != SAMPLE_BITS)) continue;
        if ((result = txflow_group(rd16(r), r + 16, n)) == MSG_OK && n_made < TX_FLOWS) made[n_made++] = r[1];
    }
    if (!n_made) return result;
    msg_answer(m, req);                  /* again: the headers of a new flow were worked out in the packet buffer */
    msg_put(m, n_made << 16, 4);
    for (unsigned i = 0; i < n_made; i++) msg_put(m, made[i], 2);
    return MSG_OK;
}

/* Appends the content of the answer to code `op`. Returns the result. */
static unsigned answer(msg_t *m, unsigned op, const uint8_t *req, unsigned len, uint32_t ms)
{
    if (op == 0x2000 || op == 0x2010) return channels(m, op == 0x2010, req, len);
    if (op == 0x1002) { msg_text(m, dev.name); return MSG_OK; }
    if (op == 0x2200) return flows(m, req, len);
    if (op == 0x2201 || op == 0x2202) return groups(m, op & 2, req, len);
    if (arc_sets(op)) return arc_set(m, op, req, len);
    if (op >> 12 == 3 && op != 0x3300) return rx_arc(m, op, req, len, ms);
    for (unsigned i = 0; i < sizeof fixed / sizeof *fixed; i++) {
        if (fixed[i].op != op) continue;
        stencil_put(m, fixed[i].content, &dev);
        if (op == 0x1003) msg_bytes(m, FW_MODEL "\0:1", sizeof FW_MODEL + 3);
        if (op == 0x1100) {
            msg_at32(m, VALUES, dev.rate->hz); msg_at32(m, AT_LATENCY, dev.latency_ns);
            if (dev.rate->dbl) msg_at32(m, AT_MOST, LATENCY_MOST_DBL);
        }
        return fixed[i].result;
    }
    return MSG_UNKNOWN;
}

/* Port 8800, code 0x1001: who we are, and where we take requests for records. */
static void identity(msg_t *m)
{
    msg_put(m, 0, 2);                    /* process */
    msg_bytes(m, dev.id, 8);
    msg_put(m, 1 << 16, 4);              /* one address */
    msg_bytes(m, &net.ip, 4);
    msg_put(m, (uint32_t)PORT_INFO << 16, 4);
}

int arc_request(const udp_in_t *in, uint32_t ms)
{
    unsigned len = msg_request(in->data, in->len), op, result = MSG_OK;
    msg_t m;
    if (!len) return 0;
    op = rd16(in->data + 6);
    if (in->at == PORT_CMC && op != 0x1001) return 0;
    msg_answer(&m, in->data);
    if (in->at == PORT_CMC) identity(&m);
    else result = answer(&m, op, in->data, len, ms);
    if ((op == 0x2200 || op == 0x3200) && rd16(m.p) == 0x2809) m.p[1] = 0x01;     /* lists of flows: 0x2801, as genuine units */
    udp_reply(in, msg_end(&m, result));
    return 1;
}
