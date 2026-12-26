/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What a controller asks and orders about our outputs on port 4440: their list (0x3000), the flows that feed them (0x3200),
 * a subscription (0x3010) and its end (0x3014). Called from arc_request(), which has begun the answer. The layouts:
 * docs/protocol-notes.md. */
#include "arc.h"
#include "names.h"
#include "net.h"
#include "rx_parts.h"
#include "util.h"

enum { OP_LIST = 0x3000, OP_SET = 0x3010, OP_CLEAR = 0x3014, OP_FLOWS = 0x3200 };
enum { LIST_ITEM = 20, SET_ITEM = 6, CLEAR_ITEM = 4, CONTENT = 12 };
#define NO_SUCH_OUTPUT  0x8101           /* done, but for an output that we do not have */
#define LINK_BITS       0x01010000u      /* audio is expected and comes on our one network port */

/* State of an output with audio: 9 unicast, 10 multicast. */
static uint32_t active(unsigned f) { return rx_flow[f].group ? 10 : 9; }

static uint32_t status(const rx_out_t *o)
{
    if (o->state == RX_FREE) return 0;
    if (o->state == RX_RUN) return LINK_BITS | active(o->flow);
    if (o->state == RX_ASK) return WHY_IN_PROGRESS;
    return o->why ? o->why : WHY_UNRESOLVED;
}

/* 0x3000, from output `first` on: as many as fit, whole. With names of 31 characters twelve need two packets. */
static unsigned list(msg_t *m, unsigned first)
{
    unsigned items = 0, room = PKT_MAX - CONTENT - 3 - ARC_FORMAT, at, format;
    char own[3];
    if (first > RX_CHANNELS) first = RX_CHANNELS + 1;    /* an empty list */
    for (unsigned out = first - 1; out < RX_CHANNELS; out++, items++) {
        unsigned need = LIST_ITEM + 1 + (unsigned)strlen(names_label(NAMES_OUT + out, own));
        if (rx_out[out].state) need += 2 + (unsigned)strlen(rx_out[out].channel) + (unsigned)strlen(rx_out[out].unit);
        if (need >= room) break;
        room -= need;
    }
    at = arc_list(m, items, LIST_ITEM);
    format = items ? arc_format(m) : 0;
    for (const rx_out_t *o = &rx_out[first - 1]; items--; o++, first++, at += LIST_ITEM) {
        uint32_t channel = 0, unit = 0, name, end;
        if (o->state) { channel = msg_text(m, o->channel); unit = msg_text(m, o->unit); }
        name = msg_text(m, names_label(NAMES_OUT + first - 1, own));
        end = m->n; m->n = at;                           /* the texts are at their places, now the item in the list */
        msg_put(m, first << 16, 4); msg_put(m, format << 16 | channel, 4); msg_put(m, unit << 16 | name, 4);
        msg_put(m, status(o), 4);
        m->n = end;
    }
    return first <= RX_CHANNELS ? MSG_MORE : MSG_OK;
}

/* 0x3200. Every 32-bit value lies on a multiple of 4, as in the answers of a genuine unit: with the address and the state two bytes
 * off, the controller asked again right after each answer, without end. All flows fit one packet, so there is no second page. */
_Static_assert(CONTENT + 2 * RX_FLOWS + RX_FLOWS * (22 + 2 * RX_SLOTS + 2 + 8 + 2 * RX_SLOTS + 2 + 16) < PKT_MAX, "all receive flows in one answer");
static unsigned flows(msg_t *m, unsigned first)
{
    unsigned at = arc_list(m, RX_FLOWS, 2);
    m->p[MSG_HEAD + 1] = 0;                              /* of the places, so many are used */
    for (unsigned f = first - 1; f < RX_FLOWS; f++) {
        const rx_flow_t *p = &rx_flow[f];
        if (p->state != FLOW_ON) continue;
        m->p[MSG_HEAD + 1]++;
        msg_align(m);
        unsigned record = m->n, n = p->slots, runs = 0;
        msg_at16(m, at, record); at += 2;
        /* number, kind, rate, bits, network ports, slots, words in a bitmap, then offsets: address, a bitmap for each slot, state */
        msg_put(m, (f + 1) << 16 | 1, 4); msg_put(m, dev.rate->hz, 4); msg_put(m, SAMPLE_BITS, 4);
        msg_put(m, 1 << 16 | n, 4); msg_put(m, 1, 2);
        msg_bytes(m, 0, 4 + 2 * n);
        msg_align(m);
        msg_at16(m, record + 18, m->n);
        msg_put(m, 0x08020000 | (p->group ? PORT_MEDIA_GROUP : PORT_RX_MEDIA + f), 4);
        msg_bytes(m, p->group ? &p->group : &net.ip, 4);
        for (unsigned s = 0; s < n; s++) {
            unsigned bits = 0;
            for (const rx_out_t *o = rx_out; o < rx_out + RX_CHANNELS; o++) if (rx_uses(o, p) && o->slot == s) {
                bits |= 1u << o->place;
                runs |= o->state == RX_RUN;
            }
            msg_at16(m, record + 20 + 2 * s, m->n);
            msg_put(m, bits, 2);
        }
        msg_align(m);
        msg_at16(m, record + 20 + 2 * n, m->n);
        msg_put(m, runs ? active(f) << 16 | 1 : WHY_IN_PROGRESS << 16, 4); msg_put(m, 0x08000000, 4);
        msg_put(m, dev.latency_ns, 4); msg_put(m, 0, 4);
    }
    return MSG_OK;
}

/* A text of an order: 1 if it is whole. No offset or an empty text is right too, it ends a subscription. */
static int text(char *d, const uint8_t *req, unsigned len, unsigned at)
{
    return msg_copy_text(d, req, len, at) || !at || (at < len && !req[at]);
}

/* Subscribes or ends what the order says, in two rounds: nothing is done unless all of it can be read. */
static unsigned order(unsigned op, const uint8_t *req, unsigned len, uint32_t ms)
{
    char channel[NAME_MAX_LEN], unit[NAME_MAX_LEN];
    unsigned items = req[11], size = op == OP_SET ? SET_ITEM : CLEAR_ITEM, result = MSG_OK;
    if (len < CONTENT + items * size) return MSG_UNKNOWN;
    for (unsigned act = 0; act < 2; act++) {
        const uint8_t *p = req + CONTENT;
        for (unsigned i = 0; i < items; i++, p += size) {
            unsigned out = rd16(p);
            channel[0] = unit[0] = 0;
            if (op == OP_CLEAR) out = rd16(p + 2);
            else if (!text(channel, req, len, rd16(p + 2)) || !text(unit, req, len, rd16(p + 4)) || !channel[0] != !unit[0])
                return MSG_UNKNOWN;
            if (!out) continue;
            if (out > RX_CHANNELS) result = NO_SUCH_OUTPUT;
            else if (act) rx_set(out - 1, channel, unit, ms);
        }
    }
    return result;
}

unsigned rx_arc(msg_t *m, unsigned op, const uint8_t *req, unsigned len, uint32_t ms)
{
    unsigned first = len >= CONTENT + 2 ? rd16(req + CONTENT) : 1;
    if (!first) first = 1;
    if (op == OP_LIST) return list(m, first);
    if (op == OP_FLOWS) return flows(m, first);
    if ((op == OP_SET || op == OP_CLEAR) && len >= CONTENT) return order(op, req, len, ms);
    return MSG_UNKNOWN;
}
