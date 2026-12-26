/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The search for a sender: one mDNS question for a channel or a multicast bundle, and the reading of its record. The answer comes
 * from the unit itself, so its addresses are those of the frame, and no A record is looked for. The fields of the records:
 * docs/protocol-notes.md. */
#include "dns.h"
#include "rx_parts.h"
#include "util.h"

#define NAME_LEN (2 * NAME_MAX_LEN + 26)

/* The full name of a record, a text with dots of up to NAME_LEN bytes with its end. */
static void full_name(char *d, const char *name, const char *unit, int bundle)
{
    static const char service[] = "._netaudio-chan._udp.local";
    unsigned n = (unsigned)strlen(name), k = (unsigned)strlen(unit);
    memcpy(d, name, n); d[n++] = '@';
    memcpy(d + n, unit, k); n += k;
    memcpy(d + n, service, sizeof service);
    if (bundle) memcpy(d + n + 11, "bund", 4);
}

void rx_ask(const char *name, const char *unit, int bundle)
{
    static const uint8_t tail[] = { 0, DNS_TXT, 0, 1, 0xc0, DNS_HEAD, 0, DNS_SRV, 0, 1 };
    char full[NAME_LEN];
    msg_t m;
    full_name(full, name, unit, bundle);
    msg_start(&m);
    msg_put(&m, 0, 4); msg_put(&m, 2, 2); msg_bytes(&m, 0, 6);
    m.n += dns_put(m.p + m.n, full);
    msg_bytes(&m, tail, sizeof tail);
    udp_group(GROUP_MDNS, PORT_MDNS, PORT_MDNS, m.n);
}

/* The decimal number at *p, which moves behind it. */
static uint32_t number(const uint8_t **p, const uint8_t *end)
{
    uint32_t v = 0;
    for (unsigned c; *p < end && (c = (unsigned)**p - '0') < 10; ++*p) v = (v << 3) + (v << 1) + c;
    return v;
}

/* The entries "key=value" of a TXT record. */
static void read_txt(const uint8_t *p, const uint8_t *end, rx_rec_t *r)
{
    static const char keys[REC_NUMBERS][12] = { "id=", "nchan=", "rate=", "fpp=", "latency_ns=", "p.0=", "a.0=" };
    while (p < end) {
        const uint8_t *s = p + 1, *e = s + *p;
        if (e > end) return;
        p = e;
        for (unsigned k = 0; k < REC_NUMBERS; k++) {
            unsigned l = (unsigned)strlen(keys[k]);
            const uint8_t *v = s + l;
            if (v >= e || memcmp(s, keys[k], l)) continue;
            r->v[k] = number(&v, e);
            if (k == REC_GROUP) for (unsigned i = 8; i < 32 && v < e; i += 8) { v++; r->v[k] |= number(&v, e) << i; }
        }
        if (e - s < 4) continue;
        if (!memcmp(s, "enc=", 4)) {                     /* a list: 24 is in it */
            while (++s < e) if (s[-1] == '2' && *s == '4') r->bits24 = 1;
        } else if (!r->pos && !memcmp(s, "b.", 2)) {     /* b.<bundle>=<position>; the first one is as good as any, and nothing
                                                            of a later one is taken: its name beside the position of the first
                                                            made an output play another channel than its own */
            unsigned n = 0;
            for (s += 2; s < e && *s != '='; s++) if (n < sizeof r->bundle) r->bundle[n++] = (char)*s;
            if (!n || n == sizeof r->bundle || s == e) continue;
            r->bundle[n] = 0; s++;
            uint32_t pos = number(&s, e);
            if (pos <= RX_SLOTS) r->pos = (uint8_t)pos;
        }
    }
}

int rx_read(const udp_in_t *in, const char *name, const char *unit, int bundle, rx_rec_t *r)
{
    const uint8_t *m = in->data;
    unsigned len = in->len, at = DNS_HEAD, found = RX_NOT_THERE, tail;
    char full[NAME_LEN];
    full[0] = 0;                                         /* put together when a record of the unit is there: most responses have none */
    if (len < DNS_HEAD) return RX_NOT_THERE;
    memset(r, 0, sizeof *r);
    r->port = PORT_FLOW;
    for (unsigned q = rd16(m + 4); q--; at += 4) if (!(at = dns_skip(m, len, at))) return RX_NOT_THERE;
    for (;;) {                                           /* until the end of the packet, whatever the counts say */
        unsigned p = dns_skip(m, len, at), type, n;
        if (!p || p + 10 > len) return (int)found;
        type = rd16(m + p); n = rd16(m + p + 8);
        if (p + 10 + n > len) return (int)found;
        /* A time to live of 0 takes the record back. */
        if ((type == DNS_TXT || (type == DNS_SRV && n >= 6)) && rd32(m + p + 4) && (tail = dns_label_ends(m, len, at, unit)) && m[tail - 1] == '@') {
            const uint8_t *d = m + p + 10;
            if (!full[0]) full_name(full, name, unit, bundle);
            if (!found) found = RX_OTHERS;
            if (dns_is(m, len, at, full)) {              /* else it is another channel of the same unit */
                if (type == DNS_TXT) { read_txt(d, d + n, r); found = RX_THERE; }
                else r->port = (uint16_t)rd16(d + 4);
            }
        }
        at = p + 10 + n;
    }
}
