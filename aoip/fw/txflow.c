/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Transmit flows. See txflow.h. The layout of the requests: docs/protocol-notes.md. */
#include "txflow.h"
#include "device.h"
#include "hal.h"
#include "info.h"
#include "mdns.h"
#include "msg.h"
#include "net.h"
#include "util.h"

#define ALIVE_MS    4000                 /* a receiver that gives signs of life does so every 250 ms */
#define FORGET_MS   120000               /* one that gives none repeats its request at least every 38 s (docs/protocol-notes.md):
                                            three of them may be lost. Shorter than the 5 minutes after which a switch forgets
                                            where the receiver was and sends our audio to every port */

#define ROUND_MOST  1300                 /* bytes: see fits() */
#define LINE_MOST   1400

enum { START = 0x0100, STOP = 0x0101, REMAP = 0x0102 };
/* Results; the receiver shows its user a text for each. */
enum { NO_FLOW = 0x0102, OLD_FLOW = 0x0103, BAD_FORMAT = 0x0301, OTHER_SLOTS = 0x0312, NO_ROOM = 0x0315, BAD_ADDRESS = 0x0321 };

txflow_t txflow[TX_FLOWS];

static void off(unsigned k)
{
    aud_write(AUD_TX_FLOW, aud_tx_flow(k, 0, 0));
    txflow[k].slots = 0;
}

/* Writes the headers of flow `k` and its channels. The packet buffer serves as scratch. */
static void program(unsigned k, const uint8_t *mac)
{
    const txflow_t *f = &txflow[k];
    unsigned bytes = 9 + f->slots * f->samples * 3;
    uint32_t sum = 0;
    msg_t m;
    msg_start(&m);
    msg_bytes(&m, mac, 6); msg_bytes(&m, dev.mac, 6);
    msg_put(&m, 0x080045b8, 4);          /* IPv4, DSCP 46 */
    msg_put(&m, 28 + bytes, 2);
    msg_put(&m, 0x4000, 4);              /* number 0, do not cut */
    msg_put(&m, 32 << 24 | 17 << 16, 4); /* 32 hops, UDP; sum: below */
    msg_bytes(&m, &net.ip, 4); msg_bytes(&m, &f->ip, 4);
    msg_put(&m, (uint32_t)(PORT_TX_MEDIA + k) << 16 | f->port, 4);
    msg_put(&m, (8 + bytes) << 16, 4);   /* no UDP checksum */
    msg_put(&m, 2, 1);
    /* Not net_sum() of net.c: the tests on the computer build this file without net.c, and so check the sum that the unit makes.
     * The carries are added twice: adding them once can carry again. */
    for (unsigned i = 14; i < 34; i += 2) sum += rd16(m.p + i);
    sum = (sum & 0xffff) + (sum >> 16);
    msg_at16(&m, 24, ~(sum + (sum >> 16)));
    for (unsigned i = 0; i < AUD_HEAD_LEN; i++) aud_write(AUD_TX_HEAD, aud_tx_head(k, i, m.p[i]));
    for (unsigned i = 0; i < f->slots; i++) aud_write(AUD_TX_SLOT, aud_tx_slot(k, i, f->input[i]));
}

/* The `n` channel numbers at `p` are ours, and not all of them 0. */
static int channels_right(const uint8_t *p, unsigned n)
{
    unsigned any = 0;
    for (; n--; p += 2) { unsigned ch = rd16(p); if (ch > TX_CHANNELS) return 0; any |= ch; }
    return any != 0;
}

/* Bytes on the line of a packet with `n` samples in all, the gap between two included. */
static unsigned wire(unsigned n) { return 75 + 3 * n; }

/* The line has time for a flow of `slots` channels in packets of `samples` beside those that are there, the places of the bits in `but` not
 * counted. Up to 48 kHz that is a matter of the slots alone. Above, all packets of a round must have begun before the input ring writes
 * over their samples (ROUND_MOST), and what leaves in the time of 16 samples, small packets twice, may not fill the line (LINE_MOST). */
static int fits(unsigned slots, unsigned samples, unsigned but)
{
    unsigned round = wire(slots * samples), line = round << (samples == 8);
    for (unsigned k = 0; k < TX_FLOWS; k++) {
        const txflow_t *f = &txflow[k];
        if (!f->slots || but >> k & 1) continue;
        unsigned bytes = wire(f->slots * f->samples);
        slots += f->slots; round += bytes; line += bytes << (f->samples == 8);
    }
    return slots <= TX_SLOTS_ALL && !(dev.rate->dbl && (round > ROUND_MOST || line > LINE_MOST));
}

/* A place for `slots` channels in packets of `samples` to `ip` and `port`: the flow that goes there already, or the lowest free one.
 * TX_FLOWS: there is none, or the line has no time for it. */
static unsigned place(uint32_t ip, unsigned port, unsigned slots, unsigned samples)
{
    unsigned best = TX_FLOWS, same = 0;
    for (unsigned k = TX_FLOWS; k--; ) {
        const txflow_t *f = &txflow[k];
        if (!f->slots) { if (!same) best = k; }
        else if (f->ip == ip && f->port == port) { same = 1u << k; best = k; }
    }
    return fits(slots, samples, same) ? best : TX_FLOWS;
}

/* START. Everything is checked before a flow is touched. */
static unsigned start(msg_t *m, const udp_in_t *in, const uint8_t *req, unsigned len, uint32_t ms)
{
    unsigned n, target, more, samples, port, k;
    uint32_t ip;
    if (len < 28 || rd16(req + 20) != 1) return BAD_FORMAT;
    n = rd16(req + 22);
    if (n - 1 >= TX_SLOTS) return NO_ROOM;
    if (28 + 2 * n > len) return BAD_FORMAT;
    more = rd16(req + 26 + 2 * n);
    if (!more) more = 28 + 2 * n;        /* the block that has the samples per packet */
    target = rd16(req + 24);
    if (more + 6 > len || target + 8 > len) return BAD_FORMAT;
    samples = rd16(req + more + 4);
    if (rd32(req + 12) != dev.rate->hz || rd32(req + 16) != SAMPLE_BITS || samples < 8 || !channels_right(req + 26, n)) return BAD_FORMAT;
    samples = samples < 16 ? 8 : 16;     /* the receiver sorts by time stamp: smaller packets than asked for are right too */
    /* Only to whoever asks: its Ethernet address is the only one we know, and nobody can point our audio at others. */
    memcpy(&ip, req + target + 4, 4);
    port = rd16(req + target + 2);
    if (rd16(req + target) != 0x0802 || !port || ip != in->ip) return BAD_ADDRESS;

    if ((k = place(ip, port, n, samples)) == TX_FLOWS) return NO_ROOM;
    txflow_t *f = &txflow[k];
    unsigned same = f->slots == n && f->samples == samples && f->ip == ip && f->port == port;
    for (unsigned i = 0; i < n; i++) if (f->input[i] != req[27 + 2 * i]) same = 0;
    f->seen = ms;
    if (!same) {                         /* a repeated request must not disturb the audio */
        off(k);
        f->slots = (uint8_t)n; f->samples = (uint8_t)samples; f->ip = ip; f->port = (uint16_t)port;
        f->cookie = (uint16_t)ms | 1; f->alive = 0;
        for (unsigned i = 0; i < n; i++) f->input[i] = req[27 + 2 * i];
        program(k, in->mac);
        aud_write(AUD_TX_FLOW, aud_tx_flow(k, n, samples));
    } else for (unsigned i = 0; i < 6; i++) aud_write(AUD_TX_HEAD, aud_tx_head(k, i, in->mac[i]));   /* another unit may have got its address */
    msg_answer(m, req);
    msg_put(m, k + 1, 2); msg_put(m, f->cookie, 4);
    msg_put(m, 1 << 16 | 1, 4);          /* one network, which works */
    msg_put(m, 0, 4);
    return MSG_OK;
}

/* STOP and REMAP: for the flow with the handle that START gave. */
static unsigned change(msg_t *m, const udp_in_t *in, const uint8_t *req, unsigned len, int stop, uint32_t ms)
{
    if (len < 16) return NO_FLOW;
    unsigned k = rd16(req + 10) - 1;
    if (k >= TX_FLOWS) return NO_FLOW;
    txflow_t *f = &txflow[k];
    if (!f->slots || f->ip != in->ip) return NO_FLOW;
    if (rd32(req + 12) != f->cookie) return OLD_FLOW;
    if (stop) { off(k); return MSG_OK; }
    if (len < 18u + 2 * f->slots || rd16(req + 16) != f->slots) return OTHER_SLOTS;
    if (!channels_right(req + 18, f->slots)) return BAD_FORMAT;
    f->seen = ms;
    for (unsigned i = 0; i < f->slots; i++) {
        f->input[i] = req[19 + 2 * i];
        aud_write(AUD_TX_SLOT, aud_tx_slot(k, i, f->input[i]));
    }
    msg_bytes(m, req + 10, 6); msg_bytes(m, 0, 6);
    return MSG_OK;
}

int txflow_request(const udp_in_t *in, uint32_t ms)
{
    unsigned len = msg_request(in->data, in->len), op, result;
    msg_t m;
    if (!len) return 0;
    op = rd16(in->data + 6);
    msg_answer(&m, in->data);
    if (op == START) result = start(&m, in, in->data, len, ms);
    else result = op == STOP || op == REMAP ? change(&m, in, in->data, len, op == STOP, ms) : MSG_UNKNOWN;
    udp_reply(in, msg_end(&m, result));
    return 1;
}

void txflow_alive(unsigned flow, const udp_in_t *in, uint32_t ms)
{
    if (flow >= TX_FLOWS || !txflow[flow].slots || txflow[flow].ip != in->ip) return;
    txflow[flow].seen = ms;
    txflow[flow].alive = 1;
}

void txflow_tick(uint32_t ms)
{
    for (unsigned k = 0; k < TX_FLOWS; k++)
        if (txflow[k].slots && !txflow[k].group && ms - txflow[k].seen > (txflow[k].alive ? ALIVE_MS : FORGET_MS)) off(k);
}

/* ---- multicast flows: made and ended by a controller (arc.c), found by receivers in discovery (mdns.c) */

/* Sends the multicast flow in place `k` from the address that we have now; without one it waits. The Ethernet address of a group
 * follows from it. */
static void group_on(unsigned k)
{
    const txflow_t *f = &txflow[k];
    const uint8_t mac[6] = { 0x01, 0x00, 0x5e, f->ip >> 8 & 0x7f, (uint8_t)(f->ip >> 16), (uint8_t)(f->ip >> 24) };
    aud_write(AUD_TX_FLOW, aud_tx_flow(k, 0, 0));
    if (!net.ip) return;
    program(k, mac);
    aud_write(AUD_TX_FLOW, aud_tx_flow(k, f->slots, f->samples));
}

/* Ends the multicast flow in place `k` and takes its record back; whoever watches us reads the flows again. */
static void group_off(unsigned k)
{
    off(k);
    txflow[k].group = 0;
    mdns_group(k, 0);
    info_changed(0x0104);
}

unsigned txflow_group(unsigned id, const uint8_t *ch, unsigned n)
{
    static uint8_t made;                 /* a flow that is made again gets another group: the cure if two units have chosen the same */
    unsigned k = id - 1, gone = 0;
    if (k >= TX_FLOWS || n - 1 >= TX_SLOTS || !channels_right(ch, n)) return BAD_FORMAT;
    if (txflow[k].slots) return NO_ROOM;
    /* A receiver of nothing but these inputs finds them in the group from now on and leaves its own flow (controller manual): such
     * flows end here and now, so that the line has room for the new one. */
    for (unsigned j = 0; j < TX_FLOWS; j++) {
        const txflow_t *f = &txflow[j];
        unsigned all = f->slots && !f->group;
        for (unsigned i = 0; all && i < f->slots; i++) {
            unsigned s = 0;
            while (f->input[i] && s < n && ch[2 * s + 1] != f->input[i]) s++;
            all = s < n;
        }
        gone |= all << j;
    }
    if (!fits(n, 16, gone)) return NO_ROOM;
    for (unsigned j = 0; j < TX_FLOWS; j++) if (gone >> j & 1) off(j);
    txflow_t *f = &txflow[k];
    memset(f, 0, sizeof *f);
    f->slots = (uint8_t)n; f->samples = 16; f->group = 1; f->port = PORT_MEDIA_GROUP;
    /* 239.255.x.y, as real units: x from our address, never 0 or 255, where others have fixed groups; y differs for every place. */
    f->ip = IPV4(239, 255, 64 | (dev.mac[4] & 127), (uint8_t)((dev.mac[5] + made++) << 3 | k));
    for (unsigned i = 0; i < n; i++) f->input[i] = ch[2 * i + 1];
    group_on(k);
    mdns_group(k, 1);
    info_changed(0x0104);
    return MSG_OK;
}

void txflow_group_end(unsigned id)
{
    for (unsigned k = 0; k < TX_FLOWS; k++) if (txflow[k].group && (!id || id == k + 1)) group_off(k);
}

unsigned txflow_group_of(unsigned ch, unsigned *pos)
{
    for (unsigned k = 0; k < TX_FLOWS; k++)
        for (unsigned i = 0; txflow[k].group && i < txflow[k].slots; i++)
            if (txflow[k].input[i] == ch) { *pos = i + 1; return k + 1; }
    return 0;
}

void txflow_reset(void)
{
    for (unsigned k = 0; k < TX_FLOWS; k++) if (!txflow[k].group) off(k);
    /* From the highest number down, which a controller gives first: each one beside those above it. */
    for (unsigned k = TX_FLOWS; k--; ) {
        if (!txflow[k].group) continue;
        if (fits(txflow[k].slots, 16, (2u << k) - 1)) group_on(k); else group_off(k);
    }
}
