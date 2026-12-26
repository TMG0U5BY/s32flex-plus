/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
 * Adapted from Inferno-FPGA, Copyright 2025-2026 Nick, Apache-2.0: LICENSES/Inferno-FPGA-NOTICE.txt */
/* Discovery. See mdns.h. The records are those of real units (docs/protocol-notes.md); which of them go together in a packet follows
 * Inferno-FPGA (Apache-2.0, firmware/mdns.c), where units of Focusrite and Audinate accepted them.
 *
 * What is asked sets a bit per packet to send, so a storm of questions costs one answer each. Questions are answered to the group,
 * whatever type of record they ask for: a packet has all records of the service anyway. Most questions on a network are about other
 * units: such a one costs a look at its first label and no more (sim/cost.c measures it). */
#include "mdns.h"
#include "device.h"
#include "dns.h"
#include "msg.h"
#include "names.h"
#include "net.h"
#include "txflow.h"
#include "util.h"
#include "version.h"

/* The packets: one per channel (bits 0 to 31), these, and one per multicast flow (from BUND on). */
enum { ARC = TX_CHANNELS, CMC, CHANNELS, SERVICES, HOST, BUND };
enum { S_ARC, S_CMC, S_CHAN, S_HOST, S_BUND };
#define QUESTIONS_MAX 32                 /* looked at in one packet: they cost time */

static const char suffix[5][26] = { "_netaudio-arc._udp.local", "_netaudio-cmc._udp.local", "_netaudio-chan._udp.local", "local", "_netaudio-bund._udp.local" };
static const char services[] = "_services._dns-sd._udp.local";
/* Entries separated by |; # is the number of the channel or flow, ! the sample rate, % the identity and $ the 8 bytes of the model in hexadecimal;
 * ~ is the multicast flow that the channel is in and its position there, no entry at all if it is in none; & and ^ are the channels and the last two
 * bytes of the group of a flow. Maker and model are those of the records of info.c (version.h); the versions say which protocols we speak, as a
 * real unit says them. */
#define MAKER "mf=" FW_MAKER "|model=_$"
static const char model[9] = FW_MODEL;
static const char txt_arc[] = "arcp_vers=2.8.9|arcp_min=0.2.4|router_vers=4.4.0|router_info=" FW_MODEL "|" MAKER;
static const char txt_cmc[] = "id=%|process=0|cmcp_vers=1.2.0|cmcp_min=1.0.0|server_vers=4.1.0|channels=0x6000004d|" MAKER;
static const char txt_chan[] = "txtvers=2|dbcp1=0x1200|id=#|dbcp=0x1004|rate=!|en=24|pcm=3 4|enc=24|latency_ns=1000000|fpp=8,8|nchan=8|~|at2";
/* The record of a multicast flow, <number>@<unit>, as a real unit has it: receivers join the group and ask us for nothing. */
static const char txt_bund[] = "txtvers=1|id=#|nchan=&|latency_ns=1000000|fpp=16|rate=!|enc=24|at2|a.0=239.255.^|p.0=4321";
_Static_assert(TX_LATENCY_NS == 1000000 && TX_SLOTS == 8 && SAMPLE_BITS == 24, "text of the channel record");

static uint64_t due, gone;               /* packets to send; those to send with an old name, to take it back */
static uint32_t said;                    /* time of the last announcement */
static uint64_t due_own;                 /* channels asked for by their default name although they have another one */
static uint8_t announce;                 /* announcements left; 3: the first of them at once */
enum { SOON = 4 };                       /* `announce`: three, but the first not within a second of the last one */
static uint8_t listed;                   /* channels that the list has said already: with long names it needs two packets */
static uint8_t old_ch;                   /* the names to take back: of input `old_ch` (from 1) and of the unit, empty: as now */
static char old_label[NAME_MAX_LEN], old_unit[NAME_MAX_LEN];
static enum { AS_NOW, AS_OWN, AS_BEFORE } with;          /* the names in the packet that is being built */

/* ---- names */
#define NAME_TEXT (2 * NAME_MAX_LEN + 26)

static char *cat(char *d, const char *s) { while ((*d = *s++)) d++; return d; }

/* The multicast flows that there are, as bits of their packets. */
static uint64_t bundles(void)
{
    uint64_t all = 0;
    for (unsigned k = 0; k < TX_FLOWS; k++) if (txflow[k].group) all |= 1ull << (BUND + k);
    return all;
}

/* The full name of our service `s`, of channel `ch` of it if not 0; of S_BUND: of flow `ch`, whose name is its number. */
static const char *full(char *d, unsigned ch, unsigned s)
{
    char *p = d, own[3];
    if (s == S_BUND) { *p++ = (char)('0' + ch); *p++ = '@'; }
    else if (ch) {
        const char *label = names_label(NAMES_IN + ch - 1, own);
        if (with == AS_OWN) { channel_name(ch, own); label = own; }
        if (with == AS_BEFORE && ch == old_ch) label = old_label;
        p = cat(cat(p, label), "@");
    }
    p = cat(cat(p, with == AS_BEFORE && old_unit[0] ? old_unit : dev.name), ".");
    cat(p, suffix[s]);
    return d;
}

/* Places of names written in this packet: every name goes on at the longest end that is there already. */
static uint16_t known[8];
static uint8_t known_n;

static void put_name(msg_t *m, const char *t)
{
    while (*t) {
        for (unsigned i = 0; i < known_n; i++) if (dns_is(m->p, m->n, known[i], t)) { msg_put(m, 0xc000 | known[i], 2); return; }
        if (known_n < 8) known[known_n++] = (uint16_t)m->n;
        unsigned n = 0;
        while (t[n] && t[n] != '.') n++;
        msg_put(m, n, 1); msg_bytes(m, t, n);
        t += n;
        if (*t) t++;
    }
    msg_put(m, 0, 1);
}

/* ---- records */

/* Begins a record. Returns the place of its length for rr_end(). */
static unsigned rr(msg_t *m, const char *name, unsigned type)
{
    put_name(m, name);
    msg_put(m, type << 16 | (type == DNS_PTR ? 1 : 0x8001), 4);   /* what only we have replaces what others remember */
    msg_put(m, with == AS_BEFORE ? 0 : type == DNS_PTR ? 4500 : 120, 4);      /* 0 takes it back. A text says which multicast flow a channel is
                                                                                 in: whoever missed the change must not believe it for long */
    msg_put(m, 0, 2);
    return m->n - 2;
}
static void rr_end(msg_t *m, unsigned at) { msg_at16(m, at, m->n - at - 2); }

static void ptr(msg_t *m, const char *name, const char *to)
{
    unsigned at = rr(m, name, DNS_PTR);
    put_name(m, to);
    rr_end(m, at);
}

static void address(msg_t *m)
{
    char host[NAME_TEXT];
    unsigned at = rr(m, full(host, 0, S_HOST), DNS_A);
    msg_bytes(m, &net.ip, 4);
    rr_end(m, at);
}

/* Appends `v`, up to 255, in decimal. */
static void decimal(msg_t *m, unsigned v)
{
    unsigned h = 0, t = 0;
    while (v >= 100) { v -= 100; h++; }
    while (v >= 10) { v -= 10; t++; }
    if (h) msg_put(m, '0' + h, 1);
    if (h || t) msg_put(m, '0' + t, 1);
    msg_put(m, '0' + v, 1);
}

static void srv_txt(msg_t *m, const char *name, unsigned port, const char *t, unsigned ch)
{
    char host[NAME_TEXT];
    unsigned at = rr(m, name, DNS_SRV);
    msg_put(m, 0, 4); msg_put(m, port, 2);
    put_name(m, full(host, 0, S_HOST));
    rr_end(m, at);
    at = rr(m, name, DNS_TXT);
    for (; *t; t += *t == '|') {
        unsigned entry = m->n;
        msg_put(m, 0, 1);
        for (; *t && *t != '|'; t++) {
            if (*t == '#') decimal(m, ch);
            else if (*t == '&') decimal(m, txflow[ch - 1].slots);
            else if (*t == '^') { uint32_t ip = txflow[ch - 1].ip; decimal(m, ip >> 16 & 255); msg_put(m, '.', 1); decimal(m, ip >> 24); }
            else if (*t == '~') {
                unsigned pos, flow = txflow_group_of(ch, &pos);
                if (flow) { msg_put(m, 'b' << 8 | '.', 2); msg_put(m, ('0' + flow) << 16 | '=' << 8 | ('0' + pos), 3); }
            }
            else if (*t == '!') msg_bytes(m, dev.rate->text, 5);
            else if (*t == '%' || *t == '$') {
                const uint8_t *id = *t == '%' ? dev.id : (const uint8_t *)model;
                for (unsigned i = 0; i < 16; i++) msg_put(m, "0123456789abcdef"[id[i >> 1] >> (i & 1 ? 0 : 4) & 15], 1);
            }
            else {                       /* all that is plain text, in one piece: byte by byte it took 1 ms for a record */
                unsigned run = 1;
                while (t[run] > '&' && t[run] != '|' && t[run] != '~' && t[run] != '^') run++;      /* the marks # $ % & and ! are below */
                msg_bytes(m, t, run);
                t += run - 1;
            }
        }
        if (m->n == entry + 1) m->n = entry;             /* in no flow: no entry */
        else m->p[entry] = (uint8_t)(m->n - entry - 1);
    }
    rr_end(m, at);
}

/* Longest PTR record of the list of channels, its names compressed, and longest address record behind it. */
#define LIST_ITEM (2 + 10 + 1 + 63 + 2)
#define LIST_END  (1 + NAME_MAX_LEN + 1 + 10 + 4)

/* Builds packet `k`. One that takes names back has no address but that of the old host: ours goes on. */
static void build(msg_t *m, unsigned k)
{
    char name[NAME_TEXT];
    unsigned answers = 1, more = 1;
    known_n = 0;
    msg_start(m);
    msg_put(m, 0x8400, 4);
    msg_bytes(m, 0, 8);
    if (k < TX_CHANNELS) {               /* SRV answers, TXT and the address come along, as from real units */
        full(name, k + 1, S_CHAN);
        if (with == AS_BEFORE) ptr(m, suffix[S_CHAN], name);
        srv_txt(m, name, PORT_FLOW, txt_chan, k + 1);
        more = 2;
    } else if (k <= CMC || k >= BUND) {
        static const struct { uint16_t port; const char *txt; } of[] = { { PORT_ARC, txt_arc }, { PORT_CMC, txt_cmc }, { PORT_MEDIA_GROUP, txt_bund } };
        unsigned s = k >= BUND ? S_BUND : k - ARC, i = k >= BUND ? 2 : s, id = k >= BUND ? k - BUND + 1 : 0;
        ptr(m, suffix[s], full(name, id, s));
        srv_txt(m, name, of[i].port, of[i].txt, id);
        answers = 3;
    } else if (k == CHANNELS) {
        for (answers = 0; listed < TX_CHANNELS && m->n < PKT_MAX - LIST_ITEM - LIST_END; answers++) ptr(m, suffix[S_CHAN], full(name, ++listed, S_CHAN));
        if (listed < TX_CHANNELS) due |= 1ull << CHANNELS; else listed = 0;
    } else if (k == SERVICES) {
        for (answers = 0; answers < 3; answers++) ptr(m, services, suffix[answers]);
        if (bundles()) { ptr(m, services, suffix[S_BUND]); answers++; }
    } else more = 0;
    if (with == AS_BEFORE && k != HOST) { answers = 3; more = 0; }
    else address(m);
    msg_at16(m, 6, answers);
    msg_at16(m, 10, more);
}

/* ---- questions */

/* Notes what the question at `at` is about: a service as such, or a record of ours. All of these begin with our name, a channel
 * with its name and @ before it, so only a name that does is compared in full, and with the one record that it can be. */
static void question(const uint8_t *q, unsigned len, unsigned at)
{
    char name[NAME_TEXT], own[3];
    unsigned tail, first;
    /* A service as such begins with "_", unless its name goes on elsewhere at once: all other questions are spared these comparisons. */
    if (q[at] >= 0xc0 || q[at + 1] == '_') {
        if (dns_is(q, len, at, services)) due |= 1ull << SERVICES;
        for (unsigned s = 0; s < 3; s++) if (dns_is(q, len, at, suffix[s])) due |= 1ull << (ARC + s);
        if (dns_is(q, len, at, suffix[S_BUND])) due |= bundles();
    }
    if ((tail = dns_label_ends(q, len, at, dev.name)) <= DNS_HEAD) return;       /* a name that goes on in the head is none; what stands before it is read below */
    const uint8_t *unit = q + tail;      /* from here on backwards, so that the sanitizers see a read before the datagram: q[tail - 2] would wrap to 4 GB */
    /* <number>@<unit>, a label of two bytes and our name: a multicast flow, if there is that one. Before the channels: one of them may be called so. */
    first = unit[-2] - '1';
    if (unit[-1] == '@' && unit[-3] == strlen(dev.name) + 2 && first < TX_FLOWS && txflow[first].group && dns_is(q, len, at, full(name, first + 1, S_BUND))) {
        due |= 1ull << (BUND + first);
        return;
    }
    if (unit[-1] != '@') {
        for (unsigned s = 0; s < 4; s++) if (s != S_CHAN && dns_is(q, len, at, full(name, 0, s))) due |= 1ull << (s == S_HOST ? HOST : ARC + s);
        return;
    }
    /* The label is <channel>@<unit>, and its length stands before it. A channel is known by its default name too. */
    first = tail + (unsigned)strlen(dev.name);
    for (unsigned ch = 0; ch < TX_CHANNELS; ch++) for (unsigned k = 0; k <= (unsigned)names_given(NAMES_IN + ch); k++) {
        const char *s = names_label(NAMES_IN + ch, own);
        if (k) { channel_name(ch + 1, own); s = own; }
        unsigned l = (unsigned)strlen(s), i = 0;
        if (tail < l + 2 || unit[-(int)l - 2] != first - (tail - l - 1)) continue;
        while (i < l && dns_lower(unit[(int)i - (int)l - 1]) == dns_lower((uint8_t)s[i])) i++;
        if (i < l) continue;
        with = k ? AS_OWN : AS_NOW;
        if (!dns_is(q, len, at, full(name, ch + 1, S_CHAN))) return;
        if (k) due_own |= 1ull << ch; else due |= 1ull << ch;
        return;
    }
}

void mdns_query(const udp_in_t *in, uint32_t ms)
{
    (void)ms;
    unsigned at = DNS_HEAD, n = in->len < DNS_HEAD ? 0 : rd16(in->data + 4);
    if (n > QUESTIONS_MAX) n = QUESTIONS_MAX;
    while (n--) {
        unsigned next_at = dns_skip(in->data, in->len, at);
        if (!next_at || next_at + 4 > in->len) return;
        question(in->data, in->len, at);
        at = next_at + 4;
    }
}

void mdns_announce(void) { announce = 3; }

void mdns_renamed(unsigned ch, const char *old)
{
    if (!ch) {
        memcpy(old_unit, old, NAME_MAX_LEN);
        gone |= ((1ull << CHANNELS) - 1 + (1ull << HOST)) | bundles();    /* every packet but the lists: a channel takes its own entry back */
        mdns_announce();
        return;
    }
    due |= 1ull << (ch - 1);
    if (!*old) return;                   /* the default name, which stays */
    if (old_ch && !old_unit[0]) gone &= ~0ull << BUND;   /* one name waits at a time: the one before lives on until its time is over */
    old_ch = (uint8_t)ch;
    memcpy(old_label, old, NAME_MAX_LEN);
    gone |= 1ull << (ch - 1);
}

void mdns_group(unsigned k, int there)
{
    if (!there) { gone |= 1ull << (BUND + k); due &= ~(1ull << (BUND + k)); }  /* an answer that still waited would say it again */
    if (announce != 3) announce = SOON;  /* an announcement costs 60 ms of the processor: whoever makes and ends flows in a loop gets one a second */
}

int mdns_tick(uint32_t ms)
{
    msg_t m;
    unsigned k = 0;
    if (announce && (announce == 3 || ms - said >= 1000)) { announce = announce == SOON ? 2 : announce - 1; said = ms; due = ((1ull << HOST) - 1) | bundles(); }
    uint64_t *of = gone ? &gone : &due, own = due_own;
    with = gone ? AS_BEFORE : AS_NOW;
    if (!*of) { of = &own; with = AS_OWN; }
    if (!*of) return 0;
    while (!(*of >> k & 1)) k++;
    *of &= ~(1ull << k);
    if (with == AS_OWN) due_own = own;
    build(&m, k);
    if (with == AS_BEFORE && !gone) { old_ch = 0; old_unit[0] = 0; }
    udp_group(GROUP_MDNS, PORT_MDNS, PORT_MDNS, m.n);
    return 1;
}
