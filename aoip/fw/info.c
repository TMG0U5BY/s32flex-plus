/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
 * Adapted from Inferno-FPGA, Copyright 2025-2026 Nick, Apache-2.0: LICENSES/Inferno-FPGA-NOTICE.txt */
/* Records that the unit repeats. See info.h. Fields: docs/protocol-notes.md. The bytes with an unknown meaning are those that
 * Inferno-FPGA (Apache-2.0, its info file) copied from real units and tried with a controller. */
#include "info.h"
#include "address.h"
#include "clock.h"
#include "device.h"
#include "net.h"
#include "peaks.h"
#include "ptp1.h"
#include "rx.h"
#include "sg.h"
#include "stencil.h"
#include "util.h"
#include "version.h"

/* What changes in the records, in the order in which values() writes it. */
enum {
    V_MAC = 0, V_ID = 6, V_LEAD_MAC = 14, V_LEAD_ID = 20, V_IP = 28, V_ROUTER = 32, V_MASK = 36, V_SEQ = 40, V_PPB = 42, V_ERR = 46,
    V_DELAY = 50, V_RATE = 54, V_STATE = 58, V_SERVO = 59, V_MUTE = 60, V_PORT = 61, V_STRATUM = 62, V_PREFERRED = 63, V_ADDRESS = 64, V_CLEARED = 65, V_MAKER = 66, V_MODEL = 75, V_BUILD = 84, V_PEAKS = V_BUILD + sizeof FW_BUILD,
    V_ALL = V_PEAKS + TX_CHANNELS + RX_CHANNELS
};
/* What version.h says, as the values copy it: maker and model in 8 bytes each, filled up with zeros, and the text of the build. */
static const struct { char maker[9], model[9], build[sizeof FW_BUILD]; } ident = { FW_MAKER, FW_MODEL, FW_BUILD };
#define V(at, n) STENCIL_VALUE(at, n)
#define Z(n)     STENCIL_ZEROS(n)
#define SEQ      V(V_SEQ, 2), Z(2)

/* Records in the heartbeat: length, type, 4, length of the content, number, 0, content. */
static const uint8_t heartbeat[] = {
    8, 0, 16, 0x80, 1, 0, 4, 0, 4, SEQ, V(V_PPB, 4),                 /* deviation of our clock, parts in 10^9 */
    8, 0, 36, 0x80, 0, 0, 4, 0, 4, SEQ, 8, 0, 16, 0, 0, 0, 1, 0, 16, V(V_ERR, 4), V(V_DELAY, 4), Z(8),   /* ns */
    8, 0, 24 + TX_CHANNELS + RX_CHANNELS, 0x80, 2, 0, 4, 0, 12 + TX_CHANNELS + RX_CHANNELS, SEQ, 12, 0, TX_CHANNELS, 0, 0, 0, RX_CHANNELS, 0, 0, 0, 24, 0, 0, V(V_PEAKS, TX_CHANNELS + RX_CHANNELS),
    /* Delay and late packets of each receive flow: not known, 0. */
    8, 0, 24 + 4 * RX_FLOWS, 0x80, 3, 0, 4, 0, 12 + 4 * RX_FLOWS, SEQ, 8, 0, RX_FLOWS, 0, 0, 0, 24, 0, 0, V(V_RATE, 4), Z(4 * RX_FLOWS),
    8, 0, 20 + 4 * RX_FLOWS, 0x80, 4, 0, 4, 0, 8 + 4 * RX_FLOWS, SEQ, 8, 0, RX_FLOWS, 0, 0, 0, 20, 0, 0, Z(4 * RX_FLOWS), 0
};

/* Versions of the network part, as real units have them: they say what we speak, not which firmware this is. Then the model, abilities:
 * can blink (1), restart (2), has a rate to choose (8), can go back to its defaults (0x40), has a maker (0x1000), can have a fixed address (0x4000); leads and follows PTPv1; name of the model; 0x1f: what the heartbeat has. */
static const uint8_t board[] = {
    12, 4, 1, 0, 6, 4, 1, 0, 3, 0, 0, 0, 0, V(V_MODEL, 8), 4, 0, 0, 0x50, 0x4b, Z(11), 1, 2, Z(3), 2, 1, 1, Z(6), 1, 1, Z(8),
    V(V_MODEL, 8), Z(61), Z(61), 2, 0, 0x1f, Z(12), 0
};
/* The product, all of it from version.h: maker, model and our Ethernet address as the serial number, 8 bytes each; version of software
 * and of firmware; maker and model once more in 128 bytes each; version of the product, and the same as a text, with the build. */
static const uint8_t product[] = {
    V(V_MAKER, 8), V(V_MODEL, 8), V(V_ID, 8), 8, FW_VERSION_BYTES, FW_VERSION_BYTES, Z(12),
    V(V_MAKER, 8), Z(60), Z(60), V(V_MODEL, 8), Z(60), Z(60), 4, FW_VERSION_BYTES, V(V_BUILD, sizeof FW_BUILD - 1), Z(33 - sizeof FW_BUILD), 0
};
/* One interface, 100 Mb/s: the gateware speaks at no other speed, so no record leaves at another one. Address found by itself (1) or fixed (3). In the zeros at the end
 * would be an address that waits for a restart: ours is in force at once. No name server: nothing here asks one. */
static const uint8_t interface[] = {
    9, 0, 1, 0, 0, 0, 0, 0, 100, 0, V(V_ADDRESS, 1), V(V_MAC, 6), V(V_IP, 4), V(V_MASK, 4), Z(4), V(V_ROUTER, 4), 4, 0, 24, 0, 48, Z(28), 0
};
/* State of the clock, PTPv1: is it right, control loop, stratum of the leader, deviation, we, leader twice, state of our port, outputs muted, and
 * the same units once more in the longer form. */
/* 0x0214: without 0x0020, which says that we only follow, or nobody could prefer us. */
static const uint8_t clock_state[] = {
    1, 0, V(V_STATE, 1), 1, 0, V(V_SERVO, 1), Z(2), V(V_PREFERRED, 1), V(V_STRATUM, 1), V(V_PPB, 4),
    V(V_MAC, 6), Z(2), V(V_LEAD_MAC, 6), Z(2), V(V_LEAD_MAC, 6), Z(2),
    5, 0, 1, 0, 0x34, 0, V(V_PORT, 1), 4, 0, 0, 0x02, 0x14, Z(9), 1, 2, Z(17), V(V_MUTE, 1),
    46, 0, 0, 0, 0x60, 0x0c, 0, 0, 0, 0, 0x0c, 0, 0x78, 0, 0x20, 0, 1, 0, 0, 0, 0x68, 0x10, 0, 0, 0, 0, 1, 1, 2, 1, 0, 0, 0, 0, 4,
    0, 9, 0, 7, 0, 1, 0, 7, 0, 0x98, 0, 4,
    V(V_ID, 8), V(V_LEAD_ID, 8), V(V_LEAD_ID, 8), 4, 0, 1, 0, 0, 0
};
/* What can be chosen. The rate: number of rates, the one in use, the one wanted, which is the same, and that it can be changed; send() puts the
 * rates behind it. One format. The pull-ups are the same in every real unit, also in those without any. */
static const uint8_t rate_state[] = { 4, 0, 24, 0, RATES, V(V_RATE, 4), V(V_RATE, 4), 4, 0, 2, 0, 0, 0 };
static const uint8_t formats[] = { 8, 0, 24, 0, 1, 0, 0, 0, 24, Z(4), 8, 0, 2, 0, 0, 0, 0, 0, 24, 0 };
static const uint8_t pull_ups[] = {
    4, 0, 48, 0, 5, Z(8), 8, 0, 2, 0, 0, 0, 0, 0, 1, Z(27), 13, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0
};
static const uint8_t lock[] = { Z(16), 0 };
/* Something about our outputs has changed: 2 bytes with a bit per output, 1 to 8 in the first. */
static const uint8_t outputs_changed[] = { 4, 0, 2, 0xff, (1 << (RX_CHANNELS - 8)) - 1, 0 };
static const uint8_t changed[] = { 0 };  /* the others say no more than their type */
/* Back to the defaults: both ways are possible, with and without the address; the one that was gone. */
static const uint8_t cleared[] = { 7, 0, 0, 0, 3, 0, 0, 0, V(V_CLEARED, 1), 0 };

/* The records: the request that asks for each, 0: none, its own number, its content. The first ones are repeated. */
static const struct { uint16_t ask, type; const uint8_t *content; } records[] = {
    { 0x61, 0x60, board }, { 0xc1, 0xc0, product }, { 0x13, 0x11, interface }, { 0x21, 0x20, clock_state },
    { 0x81, 0x80, rate_state }, { 0x83, 0x82, formats }, { 0x85, 0x84, pull_ups }, { 0x1008, 0x1009, lock },
    { 0, 0x0102, outputs_changed }, { 0, 0x0103, changed }, { 0, 0x0104, changed }, { 0, 0x0106, changed }, { 0, 0x0120, changed }, { 0x77, 0x78, cleared }
};
enum { RECORDS = sizeof records / sizeof *records, REPEATED = 8, IDENTIFY = 0x63 };

static uint32_t next_beat, next_record;
static uint16_t number[2], asked;        /* of the last packet: record, heartbeat; records asked for, a bit each */
static uint8_t turn, rx_seen;            /* record to repeat next; rx_changes when last reported */

/* A position in ns, without its sign. */
static uint32_t distance(int32_t v)
{
    v = rate_diff(v);
    return (uint32_t)(v < 0 ? -v : v);
}

/* Writes the values of now to `d`, V_ALL bytes; the peaks only for the heartbeat, a read of them by others would take them away. */
static void values(uint8_t *d, int beat, uint32_t ms)
{
    static const uint8_t port_state[] = { 4, 9, 6 };     /* by role: listens, follows, leads */
    msg_t m = { d, 0 };
    address_t a;
    address_now(&a);
    msg_bytes(&m, dev.mac, 6); msg_bytes(&m, dev.id, 8);
    msg_bytes(&m, clk.leader, 6);
    msg_bytes(&m, clk.leader, 3); msg_put(&m, 0xfffe, 2); msg_bytes(&m, clk.leader + 3, 3);
    msg_bytes(&m, &net.ip, 4); msg_bytes(&m, &a.router, 4); msg_bytes(&m, &a.mask, 4);
    msg_put(&m, ++number[beat], 2);
    msg_put(&m, (uint32_t)rate_diff(4 * clk.trim), 4);
    msg_put(&m, distance(clk.err), 4); msg_put(&m, distance(clk.delay), 4);
    msg_put(&m, dev.rate->hz, 4);
    msg_put(&m, clk.locked ? 0x0303 : clk.role == CLOCK_SEARCH ? 0x0201 : 0x0202, 2);
    msg_put(&m, !clk.locked, 1);
    msg_put(&m, port_state[clk.role], 1);
    msg_put(&m, clk.role == CLOCK_LEADER ? PTP1_STRATUM : 0xff, 1);
    msg_put(&m, dev.preferred, 1); msg_put(&m, a.by >= ADDRESS_FIXED ? 3 : 1, 1); msg_put(&m, info_cleared, 1);
    msg_bytes(&m, &ident, sizeof ident);
    for (unsigned ch = 0; beat && ch < TX_CHANNELS + RX_CHANNELS; ch++) {
        unsigned db = peaks_db(ch, ms);
        msg_put(&m, db == PEAKS_NONE ? 253 : 2 * db, 1);  /* half dB below full scale; 0: a clip */
    }
}

/* Sends one packet: header, then `content`. */
static void send(uint32_t group, unsigned port, unsigned start, uint32_t type, const uint8_t *content, uint32_t ms)
{
    uint8_t v[V_ALL];
    msg_t m;
    values(v, port == PORT_HEARTBEAT, ms);
    msg_start(&m);
    msg_put(&m, start << 16, 4);
    msg_bytes(&m, v + V_SEQ, 2); msg_put(&m, 0, 2);      /* process 0 */
    msg_bytes(&m, dev.id, 8);
    msg_bytes(&m, "Audinate", 8);        /* names the protocol, in the packets of every maker */
    msg_put(&m, type, 4); msg_put(&m, port == PORT_HEARTBEAT ? 0x10000000 : 0, 4);
    stencil_put(&m, content, v);
    if (content == rate_state) for (unsigned i = 0; i < RATES; i++) msg_put(&m, rates[i].hz, 4);
    msg_at16(&m, 2, m.n);
    udp_group(group, port, PORT_INFO, m.n);
}

int info_request(const udp_in_t *in, uint32_t ms)
{
    unsigned len = in->len < 32 || rd16(in->data) != 0xffff ? 0 : rd16(in->data + 2), type;
    if (len < 32 || len > in->len || !(type = rd16(in->data + 26))) return 0;
    if (type == IDENTIFY) sg_identify(&dev, ms);
    info_order(type, in->data, len, ms);
    for (unsigned i = 0; i < RECORDS; i++) if (records[i].ask == type) asked |= (uint16_t)(1u << i);
    return 0;
}

void info_changed(unsigned type)
{
    for (unsigned i = 0; i < RECORDS; i++) if (records[i].type == type) asked |= (uint16_t)(1u << i);
}

int info_tick(uint32_t ms)
{
    if ((int32_t)(ms - next_beat) >= 0) {
        next_beat = ms + 1000;
        send(GROUP_HEARTBEAT, PORT_HEARTBEAT, 0xfffe, 0x00080001, heartbeat, ms);
        return 1;
    }
    if (rx_seen != rx_changes) { rx_seen = rx_changes; info_changed(0x0102); }
    unsigned i = 0;
    if (asked) while (!(asked >> i & 1)) i++;
    else if ((int32_t)(ms - next_record) >= 0) {
        next_record = ms + 250;
        i = turn = (uint8_t)(turn + 1) % REPEATED;
    } else return 0;
    asked &= (uint16_t)~(1u << i);
    send(GROUP_INFO, PORT_INFO_GROUP, 0xffff, 0x072a0000 | records[i].type, records[i].content, ms);
    return 1;
}
