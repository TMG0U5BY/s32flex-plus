/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Names given by a controller. See names.h. The rules for them: docs/interfaces.md, section 6. */
#include "names.h"
#include "dns.h"
#include "mdns.h"
#include "msg.h"
#include "udp.h"
#include "util.h"

static char label[TX_CHANNELS + RX_CHANNELS][NAME_MAX_LEN];              /* empty: the default */

int names_given(unsigned ch) { return label[ch][0] != 0; }

const char *names_label(unsigned ch, char *own)
{
    if (names_given(ch)) return label[ch];
    channel_name(ch < NAMES_OUT ? ch + 1 : ch + 1 - NAMES_OUT, own);
    return own;
}

/* ---- the unit */
int names_unit(const char *name)
{
    char old[NAME_MAX_LEN];
    unsigned n = 0;
    for (; name[n]; n++) {
        unsigned c = dns_lower((uint8_t)name[n]);
        if (c - 'a' > 25u && c - '0' > 9u && (c != '-' || !n || !name[n + 1])) return 0;
    }
    memcpy(old, dev.name, sizeof old);
    if (n) memcpy(dev.name, name, n + 1); else device_default_name();
    if (memcmp(old, dev.name, strlen(old) + 1)) mdns_renamed(0, old);
    return 1;
}

/* ---- the channels */

/* Capital letters count as small ones, as in the names of discovery. */
static int same(const char *a, const char *b)
{
    while (*a && dns_lower((uint8_t)*a) == dns_lower((uint8_t)*b)) { a++; b++; }
    return !*a && !*b;
}

/* The text at offset `at`: a name, or nothing for the default. An offset right behind the request is nothing too: so a controller takes
 * a name back (docs/protocol-notes.md). */
static int name_at(char *d, const uint8_t *req, unsigned len, unsigned at)
{
    memset(d, 0, NAME_MAX_LEN);
    if (!at || at == len) return 1;
    if (!msg_copy_text(d, req, len, at) && (at > len || req[at])) return 0;
    for (; *d; d++) if (*d < ' ' || *d > '~' || *d == '=' || *d == '.' || *d == '@') return 0;
    return 1;
}

/* The name that channel `ch` would have after the request: its last item, or the name it has now. */
static int proposed_name(const struct names_list *l, const uint8_t *req, unsigned len, unsigned ch, char *d)
{
    const uint8_t *found = 0;
    for (unsigned i = 0; i < l->n; i++) {
        const uint8_t *item = req + l->at + i * l->size;
        if (rd16(item + l->channel) - 1 == ch) found = item;
    }
    if (found) return name_at(d, req, len, rd16(found + l->size - 2));
    memcpy(d, label[l->base + ch], NAME_MAX_LEN);
    return 1;
}

int names_list(const struct names_list *l, const uint8_t *req, unsigned len)
{
    unsigned count = l->base == NAMES_IN ? TX_CHANNELS : RX_CHANNELS;
    char a[NAME_MAX_LEN], b[NAME_MAX_LEN], own[3];
    if (l->at + l->n * l->size > len) return 0;
    /* Validate every item before anything changes. */
    for (unsigned i = 0; i < l->n; i++) {
        const uint8_t *item = req + l->at + i * l->size;
        unsigned ch = rd16(item + l->channel) - 1;
        if (ch >= count || !name_at(a, req, len, rd16(item + l->size - 2))) return 0;
    }
    /* No two of `count` channels may have the same name. The default of a channel stays its own when it has another name: it can still
     * be asked for (mdns.c). */
    for (unsigned i = 0; i < count; i++) {
        if (!proposed_name(l, req, len, i, a) || !a[0]) continue;
        for (unsigned k = 0; k < count; k++) {
            if (k == i) continue;
            channel_name(k + 1, own);
            if (same(a, own)) return 0;
            if (!proposed_name(l, req, len, k, b)) return 0;
            if (b[0] && same(a, b)) return 0;
        }
    }
    /* Apply the final name of every channel that the request touches. */
    for (unsigned i = 0; i < count; i++) {
        if (!proposed_name(l, req, len, i, a)) return 0;
        if (same(a, label[l->base + i])) continue;
        if (l->base == NAMES_IN) mdns_renamed(i + 1, label[l->base + i]);
        memset(label[l->base + i], 0, NAME_MAX_LEN);
        memcpy(label[l->base + i], a, NAME_MAX_LEN);
    }
    return 1;
}

void names_clear(void)
{
    memset(label, 0, sizeof label);
    names_unit("");
}
