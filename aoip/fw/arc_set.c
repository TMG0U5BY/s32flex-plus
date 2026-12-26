/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What a controller changes through port 4440: names of the unit and of its channels, and the latency of the outputs. Each request is checked
 * completely before anything changes. The layouts: docs/protocol-notes.md. None of them has a password, so nothing here may reach gain or
 * 48 V. */
#include "arc.h"
#include "device.h"
#include "info.h"
#include "names.h"
#include "rx.h"

enum { SET_UNIT = 0x1001, SET_PROPERTIES = 0x1101, SET_INPUTS = 0x2013, SET_OUTPUTS = 0x3001, SET_OUTPUT = 0x3401 };
enum { LATENCY_UNICAST = 0x8205, LATENCY_OUTPUTS = 0x8301 };             /* properties; both have the same value */
enum { ITEMS = MSG_HEAD + 2 };           /* places and number of the items, then the items */

static int unit(const uint8_t *req, unsigned len)
{
    char name[NAME_MAX_LEN];
    if (!msg_copy_text(name, req, len, MSG_HEAD) && len > MSG_HEAD && req[MSG_HEAD]) return 0;
    return names_unit(name);
}

static int names(unsigned op, const uint8_t *req, unsigned len)
{
    static const struct names_list
        one = { NAMES_OUT, 20, 1, 6, 0 };                /* the form for a single output: channel, 3, offset */
    struct names_list l = one;
    if (op != SET_OUTPUT) {
        l.at = ITEMS; l.n = len > MSG_HEAD + 1 ? req[MSG_HEAD + 1] : 0;
        if (op == SET_OUTPUTS) l.size = 4;
        else { l.base = NAMES_IN; l.channel = 2; }
        if (!l.n) return 0;
    }
    return names_list(&l, req, len);
}

/* A list of properties like the one of 0x1100. The others that a controller sends along are passed over. */
static int latency(const uint8_t *req, unsigned len)
{
    uint32_t ns = 0;
    for (unsigned at = ITEMS, left = len > MSG_HEAD + 1 ? req[MSG_HEAD + 1] : 0; left; left--, at += 4) {
        if (at + 4 > len) return 0;
        unsigned key = rd16(req + at), value = rd16(req + at + 2);
        if (key != LATENCY_UNICAST && key != LATENCY_OUTPUTS) continue;
        if (value < ITEMS || value + 4 > len) return 0;
        ns = rd32(req + value);
        if (ns != 1000000 && ns != 2000000 && (dev.rate->dbl || (ns != 4000000 && ns != 5000000))) return 0;
    }
    if (!ns) return 0;
    dev.latency_ns = ns;
    return 1;
}

unsigned arc_set(msg_t *m, unsigned op, const uint8_t *req, unsigned len)
{
    unsigned record;
    if (op == SET_UNIT) { if (!unit(req, len)) return MSG_UNKNOWN; record = 0x0120; }
    else if (op == SET_PROPERTIES) {
        if (!latency(req, len)) return MSG_UNKNOWN;
        msg_bytes(m, req + MSG_HEAD, len - MSG_HEAD);    /* the content again */
        record = 0x0106;
    } else {
        if (!names(op, req, len)) return MSG_UNKNOWN;
        if (op == SET_INPUTS) msg_put(m, 0, 2);
        record = op == SET_INPUTS ? 0x0103 : 0x0102;
    }
    info_changed(record);
    return MSG_OK;
}

int arc_sets(unsigned op)
{
    return op == SET_UNIT || op == SET_PROPERTIES || op == SET_INPUTS || op == SET_OUTPUTS || op == SET_OUTPUT;
}
