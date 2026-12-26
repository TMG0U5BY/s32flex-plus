/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Names in DNS messages. See dns.h. */
#include "dns.h"

unsigned dns_skip(const uint8_t *m, unsigned len, unsigned at)
{
    while (at < len) {
        unsigned l = m[at];
        if (!l) return at + 1;
        if (l >= 0xc0) return at + 2 <= len ? at + 2 : 0;
        if (l > 63) return 0;
        at += l + 1;
    }
    return 0;
}

int dns_is(const uint8_t *m, unsigned len, unsigned at, const char *text)
{
    for (unsigned jumps = 0; at < len; ) {
        unsigned l = m[at++];
        if (l >= 0xc0) {                                 /* goes on elsewhere; a loop ends after a few jumps */
            if (at >= len || ++jumps > 8) return 0;
            at = (l & 63) << 8 | m[at];
            continue;
        }
        if (!l) return !*text;
        if (l > 63 || at + l > len) return 0;
        while (l--) if (!*text || dns_lower(m[at++]) != dns_lower((uint8_t)*text++)) return 0;
        if (*text == '.') { if (!*++text) return 0; }
        else if (*text) return 0;                        /* the label ends, the text's does not */
        else return at < len && !m[at];
    }
    return 0;
}

unsigned dns_label_ends(const uint8_t *m, unsigned len, unsigned at, const char *text)
{
    unsigned l = 0xc0, n = 0;
    for (unsigned jumps = 0; at < len && (l = m[at]) >= 0xc0; at = (l & 63) << 8 | m[at + 1])
        if (at + 1 >= len || ++jumps > 8) return 0;
    while (text[n]) n++;
    if (l > 63 || l < n || at + l >= len) return 0;
    at += 1 + l - n;
    while (n--) if (dns_lower(m[at + n]) != dns_lower((uint8_t)text[n])) return 0;
    return at;
}

unsigned dns_put(uint8_t *d, const char *text)
{
    unsigned n = 0;
    while (*text) {
        unsigned at = n++;
        while (*text && *text != '.') d[n++] = (uint8_t)*text++;
        d[at] = (uint8_t)(n - at - 1);
        if (*text) text++;
    }
    d[n++] = 0;
    return n;
}
