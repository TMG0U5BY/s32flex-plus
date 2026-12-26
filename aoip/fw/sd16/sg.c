/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő
 * Partly a port of WavesProtocol, Copyright (c) 2026 shaneyake, MIT licence: THIRD_PARTY_NOTICES.md */
/* SoundGrid control plane. See sg.h. The section numbers (§) refer to
 * third_party/WavesProtocol/FPGA_control_spec.md. All the fields are little-endian. */
#include "sg.h"
#include "sg_config.h"
#include "sg_preamp.h"
#include "sg_status.h"
#include "sg_tables.h"
#include "identity.h"
#include "util.h"

enum { OK = 0, E_BUSY = 0x14, E_CLAIMED = 0x17, E_SAME_CONFIG = 0x25, E_REFUSED = 0x27 };
enum { S_DEV = 0, S_STREAM = 1, S_CLOCK = 2, S_FW = 4, S_IOC = 6, S_SYNC = 9, S_DISC = 10, S_16 = 16 };

#define SYNC_EXCHANGES     10
#define SYNC_INTERVAL_MS   100
#define BEACON_INTERVAL_MS 100
#ifndef ACTIVATE_LEAD                /* shorter in the full-system simulation */
#define ACTIVATE_LEAD      11264     /* samples at 48 kHz */
#endif
#define CLOCK_SWITCH_LEAD  11264
#define HDR                22        /* common SoundGrid header */

static const uint8_t BCAST[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

/* Buffer of the frame being built. */
static uint8_t out[SG_MAXREPLY + 8];
#define OUT_END (out + SG_MAXREPLY)

static int32_t s32(uint32_t x) { return (int32_t)x; }

/* ------------------------------------------------------------------ outgoing frames */

/* Ethernet header; returns the address of the SoundGrid payload. */
static uint8_t *eth(const sg_t *s, const uint8_t *dst, int vlan)
{
    uint8_t *p = out;
    memcpy(p, dst, 6); memcpy(p + 6, s->mac, 6); p += 12;
    if (vlan) { p[0] = 0x81; p[1] = 0x00; p[2] = 0xe0; p[3] = 0x00; p += 4; }   /* priority 7, VLAN 0 */
    p[0] = 0x89; p[1] = 0x08;
    return p + 2;
}

static void emit_at(sg_t *s, const uint8_t *end, const uint8_t *stamp)
{
    s->n_tx++;
    sg_send_at(out, (unsigned)(end - out), stamp ? (unsigned)(stamp - out) >> 2 : 0);
}
static void emit(sg_t *s, const uint8_t *end) { emit_at(s, end, 0); }

/* Header of a frame that we initiate (§3.4); returns the address of the body. `ctx`: context, 0 for a beacon, 3 for the rest;
 * `svc_minor`: version of the service, 2 discovery, 4 clock; `port`: the service, at both ends; `mc`: its message class. */
static uint8_t *own_hdr(uint8_t *p, unsigned ctx, unsigned svc_minor, unsigned port, unsigned op, unsigned mc)
{
    memset(p, 0, HDR);
    p[0] = 0x01; p[1] = 0x05;
    put16(p + 2, ctx);
    p[4] = 0x01; p[5] = (uint8_t)svc_minor;
    put16(p + 6, port); put16(p + 8, port);
    p[10] = (uint8_t)op; p[11] = (uint8_t)mc;
    return p + HDR;
}

/* Start of a reply to the request `req` (§3.3); returns the address of the body. */
static uint8_t *reply(const sg_t *s, const uint8_t *src, const uint8_t *req)
{
    uint8_t *p = eth(s, src, 0);
    memcpy(p, req, HDR);
    p[6] = req[8]; p[7] = req[9]; p[8] = req[6]; p[9] = req[7];
    p[11] = req[11] | 0x80;
    p[12] = p[13] = 0;
    return p + HDR;
}

static void reply_status(sg_t *s, const uint8_t *src, const uint8_t *req, uint32_t code)
{
    uint8_t *b = reply(s, src, req);
    put32(b, code);
    emit(s, b + 4);
}

/* ------------------------------------------------------------------ clock */

static uint32_t master_st(const sg_t *s, uint32_t st) { return s->has_mref ? st + s->moff : st; }
static int locked(const sg_t *s) { return s->has_master && (s->synced || s->is_master); }
/* The counter that we report: the master's once locked, ours before. */
static uint32_t now_st(const sg_t *s, uint32_t st) { return locked(s) ? master_st(s, st) : st; }

int sg_clock_state(const sg_t *s)
{
    if (!s->has_master) return 0;
    return locked(s) ? 1 : 2;
}

/* Time left until a due date, converted from one rate to another: the due dates are kept in local samples but stand
 * for an instant, which does not move when the rate changes. */
static uint32_t rescale(uint32_t at, uint32_t st, uint32_t from, uint32_t to)
{
    int32_t left = s32(at - st);                         /* a few tenths of a second at most */
    if (left > 1000000) left = 1000000;
    if (left < -1000000) left = -1000000;
    return st + (uint32_t)(left * (int32_t)(to / 100) / (int32_t)(from / 100));
}

/* The rates that exist here, and those of stream.get_caps: all four in SG_NORMAL, the first two in SG_SAFE. There the
 * clock and the control still follow the network at 88.2 and 96 kHz, and the audio is cut (sg_audio_program): staying
 * behind at 48 kHz would play and send samples of the wrong rate. */
static const uint32_t RATES[] = { 44100, 48000, 88200, 96000 };

/* A rate that a controller or a master may set. Any other one, 0 included, leaves the clock as it is. */
static int rate_ok(uint32_t rate)
{
    for (unsigned i = 0; i < 4; i++) if (rate == RATES[i]) return 1;
    return 0;
}

/* The change takes some ms, the fade of the outputs, during which our counter goes on at the former rate: dates taken before
 * it, that of the frame that asked for it too, do not go with those that come after. */
static void set_rate(sg_t *s, uint32_t rate)
{
    if (rate_ok(rate) && rate != s->rate) {
        sg_set_rate(rate);
        uint32_t st = sg_now();                          /* the instant of the change */
        if (s->has_pending) s->pending_at = rescale(s->pending_at, st, s->rate, rate);
        if (s->has_switch) s->switch_at = rescale(s->switch_at, st, s->rate, rate);
        if (s->trans_state == 5) s->unmute_at = rescale(s->unmute_at, st, s->rate, rate);
        s->rate = rate;
        s->changed_st = st; s->has_changed = 1;
        servo_reset(&s->servo); sg_clock_trim(0);
        con_puts("clock: "); con_hex(rate, 5); con_puts(" Hz\n");
    }
}

/* A clock frame stamped before our counter changed its rate, or at that instant, and handled after it: its stamp says nothing
 * about the time now. The first frame with a later stamp ends the search. The span, 0.7 s at 96 kHz, is far more than a fade and
 * a full queue: without it, a master silent since the change would be ignored for hours once the counter is half way round. */
static int stale(sg_t *s, uint32_t st)
{
    if (s->has_changed && s->changed_st - st < 65536) return 1;
    s->has_changed = 0;
    return 0;
}

static void clock_sync(sg_t *s, uint32_t st, uint32_t m_st)
{
    s->moff = m_st - st;
    s->has_mref = 1;
}

static uint32_t align512(uint32_t x) { return (x + 511) & ~511u; }
static uint32_t lead(const sg_t *s, uint32_t samples48k) { return samples48k * (s->rate / 100) / 480; }

/* Starts the pending configuration when its time has passed (§7.4); returns the running token. */
static uint32_t running_token(sg_t *s, uint32_t st)
{
    if (s->has_pending && s32(st - s->pending_at) >= 0) {
        s->running = s->pending_token;
        s->has_pending = 0;
        con_puts("config "); con_hex(s->running, 8); con_puts(" running\n");
    }
    /* Slave: the beacon of the master already carries our token as the running one (its date has passed or was not
     * seen): start at once. */
    if (s->token != s->running && s->has_net && s->net_token == s->token && !s->has_pending && locked(s)) {
        s->running = s->token;
        con_puts("config "); con_hex(s->running, 8); con_puts(" running (beacon)\n");
    }
    return s->running;
}

static void start_sync(sg_t *s, uint32_t ms)
{
    s->sync_left = SYNC_EXCHANGES;
    s->has_t1 = 0;                                       /* an answer still on its way is of the former time base */
    s->sync_next_ms = ms;
    s->synced = 0;
    s->lock_reported = 0;
    s->has_bcorr = 0; s->best_rtt = 0x7fffffff;
    s->bwn = 0; s->bwi = 0; s->blow = 0;                 /* the exchanges are compared with beacons of this time base only */
}

static void stand_down(sg_t *s)
{
    if (s->is_master) {
        con_puts("clock: no longer master\n");
        s->is_master = 0; s->has_switch = 0;
        s->trans_state = 0; s->trans_value = 1;
    }
}

static void follow(sg_t *s, const uint8_t *m, unsigned cls, unsigned prio, uint32_t rate, uint32_t ms)
{
    int is_new = !s->has_master || memcmp(m, s->master, 6) != 0;
    int rate_change = rate_ok(rate) && rate != s->rate;
    if (is_new) { s->heard = 0; s->has_mref = 0; servo_reset(&s->servo); sg_clock_trim(0); }       /* wait for the beacons of the new master */
    memcpy(s->master, m, 6); s->m_class = (uint8_t)cls; s->m_prio = (uint8_t)prio; s->has_master = 1;
    set_rate(s, rate);
    if (is_new || rate_change) {
        con_puts("clock: slave of "); con_mac(m); con_putc('\n');
        start_sync(s, ms);
    }
}

static void become_master(sg_t *s, unsigned cls, unsigned prio, uint32_t rate, uint32_t st, uint32_t ms)
{
    int taking = !s->is_master;
    if (taking) {
        /* Keep the time base followed until now; otherwise ours. */
        if (!s->has_mref) { s->moff = 0; s->has_mref = 1; }
        con_puts("clock: we are the MASTER\n");
        s->is_master = 1; s->has_switch = 0;
        s->sync_left = 0; s->synced = 1;
        servo_reset(&s->servo); sg_clock_trim(0);          /* our crystal becomes the reference */
        s->next_beacon_ms = ms; s->sticky = 2;
        /* The former role says nothing about what runs now: as a slave, configurations start without
         * activate_config, and the last beacon heard is not ours. Kept, the token of an earlier master
         * period made activate_config answer 0x25 and the configuration never started, and the
         * token of the former master started a configuration at set_config, before its date. */
        s->activated = 0; s->has_net = 0;
    }
    memcpy(s->master, s->mac, 6); s->m_class = (uint8_t)cls; s->m_prio = (uint8_t)prio; s->has_master = 1;
    set_rate(s, rate);
    if (taking) {
        /* The former master announced "muted at such a date" (word 10 = 2, then 1): its slaves are muted and wait for
         * the new master to give "sound back at such a date" (bit 4). A commercial device publishes it with the date of the
         * activate_config that LV1 sends it; LV1 sends none to a stagebox that becomes master: we set the date
         * ourselves. Without that, it stayed muted. */
        uint32_t cur = now_st(s, st), at = align512(cur + lead(s, ACTIVATE_LEAD));
        s->trans_state = 5; s->trans_value = at; s->unmute_at = st + (at - cur);
    }
}

static void schedule_switch(sg_t *s, uint32_t st)
{
    uint32_t cur = now_st(s, st);
    uint32_t at = align512(cur + lead(s, CLOCK_SWITCH_LEAD));
    s->has_switch = 1; s->switch_at = st + (at - cur);
    s->trans_state = 2; s->trans_value = at;
}

/* sync.03 of the master: status, t1 (ours), t2 and t3 (reception and transmission on its side) (§6.3). */
static void sync_reply(sg_t *s, const uint8_t *b, uint32_t st)
{
    uint32_t status = get32(b), t1 = get32(b + 4), t2 = get32(b + 12), t3 = get32(b + 20);
    if (status || (!s->sync_left && !s->synced) || s->is_master) return;
    if (!s->has_t1 || t1 != s->sync_t1) return;          /* not the expected reply, or a duplicate */
    s->has_t1 = 0;
    int32_t rtt = s32((st - t1) - (t3 - t2));            /* wraps, whatever the times of the answer are */
    uint32_t moff = t3 + (uint32_t)(rtt >> 1) - st;
    /* Correction to add to the difference of the beacons: these take neither the travel time nor the transmission
     * delay of the master into account (commercial device: about 3 ms, measured). The exchange with the
     * shortest round trip is kept; after that, a slow average. */
    if (s->bwn) {
        int32_t c = s32(moff - s->bfilt);
        if (!s->has_bcorr || rtt < s->best_rtt) { s->bcorr = c; s->has_bcorr = 1; }
        else if ((uint32_t)rtt - (uint32_t)s->best_rtt <= 4) s->bcorr += s32((uint32_t)c - (uint32_t)s->bcorr) / 8;
        if (rtt < s->best_rtt) s->best_rtt = rtt;
    }
    if (s->synced) { if (s->has_bcorr) s->moff = s->bfilt + (uint32_t)s->bcorr; return; }
    clock_sync(s, st, t3 + (uint32_t)(rtt >> 1));
    if (--s->sync_left == 0) {
        s->synced = 1;
        con_puts("clock LOCKED, round trip "); con_hex((uint32_t)rtt, 8); con_putc('\n');
    }
}

/* ------------------------------------------------------------------ properties */

static struct sg_prop *prop_find(sg_t *s, uint32_t id)
{
    for (unsigned i = 0; i < SG_NPROPS; i++)
        if (s->props[i].used && s->props[i].id == id) return &s->props[i];
    return 0;
}

static void prop_store(sg_t *s, uint32_t id, const uint8_t *data, unsigned len)
{
    struct sg_prop *e = prop_find(s, id);
    if (!e) { e = &s->props[s->props_i]; s->props_i = (uint8_t)((s->props_i + 1) % SG_NPROPS); }
    if (len > SG_PROPLEN) len = SG_PROPLEN;
    e->used = 1; e->id = id; e->len = (uint8_t)len;
    memcpy(e->data, data, len);
}

/* ------------------------------------------------------------------ requests */

static int has_service(const sg_t *s, unsigned svc)
{
    for (unsigned i = 0; i < sg_id(s)->nservices; i++) if (sg_id(s)->services[i] == svc) return 1;
    return 0;
}

static const uint8_t CAPS[] = {       /* stream.get_caps of the DiGiGrid D; the I/O counts are replaced */
    0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x04,0x00, 0x04,0x00, 0x08,0x00, 0x20,0x00, 0x08,0x00, 0x20,0x00,
    0x10,0x00, 0xf0,0x01, 0x02,0x00,0x00,0x00, 0x40,0x00, 0xb0,0x04, 0x00,0x00, 0x04,0x00 };
/* Words 8 and 10: transmit and receive streams at most; 12 and 14: samples per transmitted packet, minimum and
 * maximum; 16 and 18: the same in reception (as LV1 reads them; on the D, 4 and 4 happen to match its channels). With
 * hw_limits, the limits of the audio block (8 to 32 samples: the values of the D, kept); otherwise the channels, as
 * the reference does. */
static uint8_t *body_caps(const sg_t *s, uint8_t *b)
{
    unsigned in = sg_id(s)->inputs, outs = sg_id(s)->outputs, nrates = s->mode == SG_NORMAL ? 4 : 2;
    memcpy(b, CAPS, sizeof CAPS);
    if (sg_id(s)->hw_limits) {
        put16(b + 8, SG_MAX_TX); put16(b + 10, SG_MAX_RX);
    } else {
        put16(b + 8, in); put16(b + 10, outs);
    }
    put16(b + sizeof CAPS - 2, nrates);                /* rate_count, last u16 of CAPS */
    b += sizeof CAPS;
    for (unsigned i = 0; i < nrates; i++, b += 16) {
        put32(b, 1); put32(b + 4, RATES[i]);
        put16(b + 8, 0); put16(b + 10, in); put16(b + 12, 0); put16(b + 14, outs);
    }
    return b;
}

static uint8_t *body_firmware(const sg_t *s, uint8_t *b)
{
    const struct sg_identity *id = sg_id(s);
    unsigned n = (unsigned)strlen(id->build) + 1;        /* final zero included */
    uint8_t *start = b;
    put32(b, OK); memcpy(b + 4, id->fw_a, 4); memcpy(b + 8, id->fw_b, 4); b += 12;
    for (unsigned i = 0; i < 9; i++, b += 2) put16(b, id->words[i]);
    *b++ = 0; *b++ = (uint8_t)n;
    memcpy(b, id->build, n); b += n;
    if (id->hw_limits) b[-3] = (uint8_t)('0' + s->mode);
    if (id->pad4) while ((b - start) & 3) *b++ = 0;
    return b;
}

static uint8_t *body_services(const sg_t *s, uint8_t *b)
{
    uint8_t *start = b;
    put32(b, OK); put32(b + 4, sg_id(s)->nservices); b += 8;
    for (unsigned i = 0; i < sg_id(s)->nservices; i++, b += 2) put16(b, sg_id(s)->services[i]);
    while ((b - start) & 3) *b++ = 0;
    return b;
}

/* clock.get_status (§6.1). state 0 no master, 1 locked or master, 2 synchronising. fa: 2 while synchronising and in the first reply after the
 * lock; fc: exchanges left; event: what the beacon announces, as master (trans_state). */
static uint8_t *body_clock_status(sg_t *s, uint8_t *b, uint32_t st)
{
    uint32_t state, fa = 0, fc = 0, event = 0;
    const uint8_t *mid = s->master;
    static const uint8_t none[6] = { 0 };
    unsigned cls = s->m_class, prio = s->m_prio;
    if (s->is_master) { state = 1; mid = s->mac; event = s->trans_state; }
    else if (!s->has_master) { state = 0; mid = none; cls = ID_OWN_CLASS; prio = ID_OWN_PRIO; }
    else if (locked(s)) { state = 1; fa = s->lock_reported ? 0 : 2; s->lock_reported = 1; }
    else { state = 2; fa = 2; fc = s->sync_left; }
    put32(b, OK); put32(b + 4, s->rate); put32(b + 8, state); put32(b + 12, fa);
    put32(b + 16, 0); put32(b + 20, fc); put32(b + 24, 0);
    memcpy(b + 28, mid, 6); b[34] = (uint8_t)cls; b[35] = (uint8_t)prio;
    put32(b + 36, now_st(s, st)); put16(b + 40, 0); b[42] = (uint8_t)cls; b[43] = (uint8_t)prio;
    put32(b + 44, event); put32(b + 48, 0);
    return b + 52;
}

static uint8_t *body_property(sg_t *s, uint8_t *b, const uint8_t *q, unsigned qlen)
{
    const struct sg_identity *id = sg_id(s);
    uint32_t pid = get32(q); unsigned len = get16(q + 4), flags = get16(q + 6);
    const uint8_t *data = 0; unsigned dlen = 0;
    uint8_t def[4];
    if (len > qlen - 8) len = qlen - 8;
    if (len > SG_MAXREPLY - 48) len = SG_MAXREPLY - 48;  /* it goes back; the unit receives no frame as long as that */
    if (id->tunnel == TUN_IONIC && pid == IONIC_MICRO_PROP && len == IONIC_FRAME) {
        put32(b, OK); put32(b + 4, pid); put16(b + 8, len); put16(b + 10, flags);
        memcpy(b + 12, q + 8, len);
        sg_tunnel_ionic(s, b + 12);
        return b + 12 + len;
    }
    if (id->tunnel == TUN_IONIC && pid == IONIC_FPGA_PROP && flags == IONIC_METER_SUB) {
        /* Meters, read continuously: outputs after the announced inputs. Not logged. */
        put32(b, OK); put32(b + 4, pid); put16(b + 8, METER_LEN); put16(b + 10, flags);
        sg_meters(s, b + 12, id->inputs);
        return b + 12 + METER_LEN;
    }
    if (id->tunnel == TUN_IONIC && pid == SG_STATUS_PROP && !len) {
        put32(b, OK); put32(b + 4, pid); put16(b + 8, SG_STATUS_LEN); put16(b + 10, flags);
        sg_status(s, b + 12);
        return b + 12 + SG_STATUS_LEN;
    }
    con_puts("prop "); con_hex(pid, 2); con_puts(" flags "); con_hex(flags, 2); con_puts(" len "); con_hex(len, 2);
    for (unsigned i = 0; i < len && i < 20; i++) { con_putc(i ? ' ' : ':'); con_hex(q[8 + i], 2); }
    con_putc('\n');
    /* Gateways (IONIC): no stored properties; each identifier is a gateway and the "flags" field a sub-command. A
     * command with data is returned as it is, a read without data returns the protocol version. Nothing is kept:
     * storing sub-command 8 (value 1) made the next read return 1 instead of the version, and LV1 then declared the
     * device incompatible. */
    struct sg_prop *e = 0;
    if (!id->prop_gateway) {
        if (flags & 8) prop_store(s, pid, q + 8, len);
        e = prop_find(s, pid);
    }
    if (id->prop_echo && len && (id->prop_gateway || !(flags & 8))) { data = q + 8; dlen = len; }   /* block: returned as it is */
    else if (e && e->len) { data = e->data; dlen = e->len; }
    else if (id->prop_default && len == 0) {
        put32(def, id->prop_value);
        if (!id->prop_gateway) prop_store(s, pid, def, 4);
        data = def; dlen = 4;
    }
    put32(b, OK); put32(b + 4, pid); put16(b + 8, dlen); put16(b + 10, flags);
    if (dlen) memcpy(b + 12, data, dlen);                /* before any other write into `out` */
    return b + 12 + dlen;
}

static uint8_t *body_set_config(sg_t *s, uint8_t *b, const uint8_t *q, unsigned qlen)
{
    uint32_t version = get32(q), token = get32(q + 4);
    if (token == s->token) { put32(b, E_SAME_CONFIG); put32(b + 4, version); return b + 8; }
    s->token = token;
    s->cfg_len = (uint16_t)(qlen > SG_MAXCFG ? SG_MAXCFG : qlen);
    memcpy(s->cfg, q, s->cfg_len);
    /* The rate never comes from set_config, only from the clock commands (§7.1). */
    struct cfg_it it; const uint8_t *e; unsigned n, ntx, nrx;
    cfg_begin(s, &it); ntx = it.ntx; nrx = it.nrx;
    con_puts("set_config "); con_hex(token, 8); con_puts(" tx "); con_hex(ntx, 2); con_puts(" rx "); con_hex(nrx, 2); con_putc('\n');
    put32(b, OK); put32(b + 4, version); put32(b + 8, token); put16(b + 12, ntx); put16(b + 14, nrx);
    b += 16;
    /* Result per stream: 0; 0x0b for a received stream with flags 0x0380 (as the D); with hw_limits,
     * SG_STREAM_REFUSED for a stream that the audio block will not take (same rule as sg_audio_program). An unreadable
     * entry (truncated set_config) is refused too. */
    unsigned taken = 0, hw = sg_id(s)->hw_limits;
    struct tx_rule rule;
    tx_begin(s, &rule);
    for (unsigned i = 0; i < ntx && b + 2 <= OUT_END; i++, b += 2) {
        unsigned res = 0;
        if (hw) {
            if (!cfg_next_tx(&it, &e, &n) || !tx_take(&rule, e, n)) res = SG_STREAM_REFUSED;
        }
        put16(b, res);
    }
    cfg_begin(s, &it); cfg_skip_tx(&it);
    for (unsigned i = 0; i < nrx && b + 2 <= OUT_END; i++, b += 2) {
        unsigned res = 0;
        if (cfg_next_rx(&it, &e, &n)) {
            if (hw && !rx_accepted(e, taken)) res = SG_STREAM_REFUSED;
            else { taken++; if (get16(e + 12) == ROUTED_RX_FLAGS) res = 0x0b; }
        } else if (hw) res = SG_STREAM_REFUSED;
        put16(b, res);
    }
    /* Slave: no activate_config. The start date will come from the beacon of the master (words 8 and 9); a due date
     * from an earlier set_config no longer holds. */
    if (s->has_master && !s->is_master) s->has_pending = 0;
    return b;
}

static uint8_t *body_activate(sg_t *s, uint8_t *b, const uint8_t *q, uint32_t st)
{
    uint32_t token = get32(q);
    if (token == s->activated) { put32(b, E_SAME_CONFIG); return b + 4; }
    s->activated = token;
    uint32_t cur = now_st(s, st);
    uint32_t at = align512(cur + lead(s, ACTIVATE_LEAD));
    s->activation_at = at;
    s->has_pending = 1; s->pending_token = token; s->pending_at = st + (at - cur);
    if (s->is_master) { s->trans_state = 5; s->trans_value = at; s->unmute_at = s->pending_at; }
    con_puts("activate "); con_hex(token, 8); con_puts(" at "); con_hex(at, 8); con_putc('\n');
    put32(b, OK); put32(b + 4, at);
    return b + 8;
}

/* Request of a controller addressed to us. `q`: body, `qlen`: its length. */
static void request(sg_t *s, const uint8_t *src, const uint8_t *p, unsigned svc, unsigned op,
                    const uint8_t *q, unsigned qlen, uint32_t st, uint32_t ms)
{
    uint8_t *b = reply(s, src, p);
    int ping = 0;
    unsigned key = svc << 8 | op, k;
    for (k = 0; k < s->seen_n && s->seen_req[k] != key; k++) ;
    if (k == s->seen_n && k < SG_NSEEN) {                /* first time: noted on the console */
        s->seen_req[s->seen_n++] = (uint16_t)key;
        con_puts("req "); con_hex(svc, 2); con_putc('.'); con_hex(op, 2); con_puts(" len "); con_hex(qlen, 3); con_putc('\n');
    }
    switch (svc << 8 | op) {
    /* The names are those of the specification: device.* for service S_DEV, stream.* for S_STREAM, and so on. */
    case S_DEV << 8 | 0x02: /* get_service_list */ b = body_services(s, b); break;
    case S_DEV << 8 | 0x05:                              /* claim: one host owns us until it releases us */
        if (s->has_owner) { put32(b, E_CLAIMED); }
        else {
            memcpy(s->owner, src, 6); s->has_owner = 1; put32(b, OK);
            con_puts("claimed by "); con_mac(src); con_putc('\n');
        }
        b += 4; break;
    case S_DEV << 8 | 0x08:                              /* set_state */
        if (qlen >= 4) s->dev_state = get32(q);
        s->ident_until = ms + SG_IDENT_MS;               /* 1 = identification */
        con_puts("set_state "); con_hex(s->dev_state, 2); con_putc('\n');
        put32(b, OK); b += 4; break;
    case S_DEV << 8 | 0x0a:                              /* release */
        s->has_owner = 0; con_puts("released\n");
        put32(b, OK); b += 4; break;
    case S_STREAM << 8 | 0x10: /* get_caps */ b = body_caps(s, b); break;
    case S_STREAM << 8 | 0x14: /* get_rx_table */ if (qlen < 4) return; b = sg_rx_table(s, b, OUT_END, q); break;
    case S_STREAM << 8 | 0x17: /* get_rx_status: losses */ if (qlen < 8) return; b = sg_rx_status(s, b, q, st); break;
    case S_STREAM << 8 | 0x18: /* get_tx_table */ if (qlen < 4) return; b = sg_tx_table(s, b, OUT_END, q); break;
    case S_STREAM << 8 | 0x1c: /* activate_config */ if (qlen < 4) return; b = body_activate(s, b, q, st); break;
    case S_STREAM << 8 | 0x1e: /* set_config */ if (qlen < 44) return; b = body_set_config(s, b, q, qlen); break;
    case S_CLOCK << 8 | 0x10: /* not named there: accepted */ put32(b, OK); b += 4; break;
    case S_CLOCK << 8 | 0x11: {                          /* announce_master */
        if (qlen < 16) return;
        uint32_t rate = get32(q + 8);
        if (memcmp(q, s->mac, 6) == 0) become_master(s, q[6], q[7], rate, st, ms);
        else { stand_down(s); follow(s, q, q[6], q[7], rate, ms); }
        put32(b, OK); b += 4; break;
    }
    case S_CLOCK << 8 | 0x12: /* get_status */ b = body_clock_status(s, b, st); break;
    case S_CLOCK << 8 | 0x16: /* property */ if (qlen < 8) return; b = body_property(s, b, q, qlen); break;
    case S_CLOCK << 8 | 0x20: {                          /* set_master */
        if (qlen < 16) return;
        uint32_t rate = get32(q + 8), code = OK;
        /* Master, whoever is named: schedule a switch, answer 0 until it is done, then 0x14. To move the
         * master elsewhere, LV1 sends the old master set_master(new, rate 0) until 0x14, then only
         * announce_master(new); the old master keeps its beacons until then
         * (https://github.com/normanalie/OpenStagebox/issues/9). Rate 0 = unchanged. */
        if (memcmp(q, s->mac, 6) == 0 || s->is_master) {
            if (!s->is_master) code = E_REFUSED;         /* refused as long as announce_master(us) has not come */
            else if (s->trans_state == 2) code = OK;
            else if (s->trans_state == 1) code = E_BUSY;
            else schedule_switch(s, st);
        } else if (s->has_master && memcmp(q, s->master, 6) == 0 && (!rate || s->rate == rate)) code = E_BUSY;
        else follow(s, q, q[6], q[7], rate, ms);
        put32(b, code); b += 4; break;
    }
    case S_FW << 8 | 0x01: /* get_version */ b = body_firmware(s, b); break;
    case S_IOC << 8 | 0x10: case S_IOC << 8 | 0x11: case S_IOC << 8 | 0x12:
        put32(b, OK); b += 4; break;
    case S_SYNC << 8 | 0x04: put32(b, OK); put32(b + 4, 1); b += 8; break;
    case S_DISC << 8 | 0x01: put32(b, OK); b += 4; ping = 1; break;
    case S_DISC << 8 | 0x03: put32(b, OK); put32(b + 4, 0); b += 8; break;
    case S_16 << 8 | 0x30: put32(b, OK); put32(b + 4, 0); put16(b + 8, 1); put16(b + 10, 1); b += 12; break;
    default:
        if (svc == S_FW) {
            /* Firmware update by LV1 (iobox_firmware_reflash_initialize, flash_erase, flash_write...): refused cleanly,
             * the flash is never written. The numbers of these operations are not known: any operation of service 4
             * other than get_version gets an error. */
            s->n_refused++;
            con_puts("firmware: update refused (op "); con_hex(op, 2); con_puts(")\n");
            put32(b, E_REFUSED); b += 4; break;
        }
        /* Unknown: no reply (§5.1), but it is noted, this is how the model is learned. */
        s->n_unknown++;
        con_puts("unknown request svc "); con_hex(svc, 2); con_puts(" op "); con_hex(op, 2);
        for (unsigned i = 0; i < qlen && i < 16; i++) { con_putc(' '); con_hex(q[i], 2); }
        con_putc('\n');
        return;
    }
    emit(s, b);
    if (ping) {                                          /* discovery.op01: then a broadcast ping */
        b = own_hdr(eth(s, BCAST, 0), 3, 0x02, S_DISC, 0x02, 0x0a);
        emit(s, b);
    }
}

/* ------------------------------------------------------------------ entry points */

void sg_init(sg_t *s, const uint8_t mac[6], const struct sg_identity *id, unsigned mode)
{
    memset(s, 0, sizeof *s);
    memcpy(s->mac, mac, 6);
    s->id = id;
    s->rate = 48000;
    s->mode = (uint8_t)mode;
    s->trans_value = 1;
    if (sg_id(s)->prop_id) {
        uint8_t v[4] = { id->prop_value, 0, 0, 0 };
        prop_store(s, id->prop_id, v, 4);
    }
}

void sg_handle(sg_t *s, const uint8_t *f, unsigned len, uint32_t st, uint32_t ms)
{
    if (len < 14) return;
    const uint8_t *dst = f, *src = f + 6, *p = f + 14;
    unsigned et = f[12] << 8 | f[13];
    if (et == 0x8100) {
        if (len < 18) return;
        et = f[16] << 8 | f[17]; p = f + 18;
    }
    if (et != 0x8908) return;
    unsigned plen = len - (unsigned)(p - f);
    if (plen < HDR || memcmp(src, s->mac, 6) == 0) return;
    s->n_rx++;
    unsigned sp = get16(p + 6), dp = get16(p + 8), op = p[10], is_reply = p[11] & 0x80;
    int to_us = memcmp(dst, s->mac, 6) == 0;

    /* Clock traffic between peers (§6) */
    if (sp == S_SYNC && dp == S_SYNC && !is_reply) {
        int from_master = s->has_master && memcmp(src, s->master, 6) == 0;
        if (op == 0x01 && plen >= 42) {                  /* beacon of the master */
            if (!from_master) return;
            uint32_t m_st = get32(p + 22), rate = get32(p + 38);
            if (rate_ok(rate) && rate != s->rate) { set_rate(s, rate); start_sync(s, ms); }
            if (stale(s, st)) {                          /* the one that changed the rate too: the next is the first reference */
                s->heard = 1; s->beacon_ms = ms; s->has_beacon = 1;
                return;
            }
            uint32_t bo = m_st - st;
            int32_t jump = 64 << sg_hi(s);                /* the same time at every rate */
            int32_t off = s->bwn ? s32(bo - s->bfilt) : 0;
            /* The network can only delay a beacon, which lowers the difference: a low one is an outlier that the filter
             * below ignores, until a whole window of them says that the master did change its time base. A high one says so
             * at once. */
            int late = off < -jump;
            s->blow = late ? s->blow + 1 : 0;
            if (off > jump || s->blow == 8) {
                s->bwn = 0; s->bwi = 0; s->blow = 0; late = 0;
                if (s->synced && !s->is_master) start_sync(s, ms);
            }
            s->bwin[s->bwi++ & 7] = bo;
            if (s->bwn < 8) s->bwn++;
            s->bfilt = bo;
            for (unsigned i = 0; i < s->bwn; i++) if (s32(s->bwin[i] - s->bfilt) > 0) s->bfilt = s->bwin[i];
            if (s->synced && s->has_bcorr && !s->is_master) { s->moff = s->bfilt + (uint32_t)s->bcorr; s->has_mref = 1; }
            else clock_sync(s, st, m_st);
            /* The rate loop would take a late beacon for a new reference, and the next one again. */
            if (!s->is_master && !late) sg_clock_trim(servo_step(&s->servo, m_st - st, ms, sg_hi(s)));
            s->heard = 1;
            s->beacon_ms = ms; s->has_beacon = 1;
            if (plen >= 70) {
                /* Word 7: running token at the master; word 8: next token; word 9: its start date on the master counter,
                 * 1 as long as it is not set (the Waves driver and the SGS server read these words; words 10 and 11
                 * only concern the mute at a change of master). */
                uint32_t tok = get32(p + 50), next = get32(p + 54), at = get32(p + 58);
                if (!s->is_master && next == s->token && s->running != s->token && at != 1 &&
                    !(s->has_pending && s->pending_token == next && s->activation_at == at)) {
                    s->has_pending = 1; s->pending_token = next; s->activation_at = at;
                    s->pending_at = st + (at - m_st);
                    con_puts("start "); con_hex(next, 8); con_puts(" at "); con_hex(at, 8); con_putc('\n');
                }
                s->net_token = tok; s->has_net = 1;
                running_token(s, st);
            }
        } else if (op == 0x03 && to_us && plen >= 46 && from_master) {
            if (!stale(s, st)) sync_reply(s, p + HDR, st);
        } else if (op == 0x02 && to_us && s->is_master && plen >= 26) {
            /* Request of a slave: answer only once per (slave, t1) (§6.4). */
            uint32_t t1 = get32(p + HDR);
            struct sg_seen *e = 0;
            for (unsigned i = 0; i < 4; i++)
                if (s->seen[i].used && memcmp(s->seen[i].mac, src, 6) == 0) e = &s->seen[i];
            if (e && e->t1 == t1 && ms - e->ms < 500) return;
            if (!e) { e = &s->seen[s->seen_i]; s->seen_i = (uint8_t)((s->seen_i + 1) & 3); }
            e->used = 1; memcpy(e->mac, src, 6); e->t1 = t1; e->ms = ms;
            uint32_t t2 = now_st(s, st);                  /* arrival: hardware time stamp */
            uint8_t *b = own_hdr(eth(s, src, 0), 3, 0x04, S_SYNC, 0x03, 0x09);
            memset(b, 0, 28);
            /* Cookie of the request sent back: a commercial device as slave numbers its requests (bursts of 10) and recognises a reply
             * only by its number; with 0, it started again for ever. */
            memcpy(b - 8, p + 14, 8);
            /* departure: written by the hardware at the start of the transmission (sg_send_at); the software value is
             * only used by the host bench */
            uint32_t t3 = now_st(s, sg_now());
            if (s32(t3 - t2) < 1) t3 = t2 + 1;
            put32(b + 4, t1); put32(b + 12, t2); put32(b + 20, t3);
            emit_at(s, b + 28, b + 20);
        }
        return;
    }
    /* Discovery ping of any node: always answer (§5.3) */
    if (sp == S_DISC && dp == S_DISC && op == 0x02 && !is_reply) { reply_status(s, src, p, OK); return; }
    if (is_reply || dp != 0x64 + sp) return;
    if (!to_us && memcmp(dst, BCAST, 6) != 0) return;

    if (sp == S_DEV && op == 0x06) {                     /* presence of a controller, 5 times per second */
        uint8_t *b = reply(s, src, p);
        unsigned n = sg_id(s)->name_len;
        int ours = s->has_owner && memcmp(src, s->owner, 6) == 0;
        if (ours) { s->ctrl_ms = ms; s->has_ctrl = 1; }
        put32(b, OK); put32(b + 4, ours); put32(b + 8, n);
        memcpy(b + 12, sg_id(s)->name, n);
        emit(s, b + 12 + n);
        return;
    }
    if (!to_us) return;
    if (!has_service(s, sp)) {                              /* service not announced: ignored, but noted once */
        unsigned key = 0x8000 | (sp & 0x7f) << 8 | op, k;
        for (k = 0; k < s->seen_n && s->seen_req[k] != key; k++) ;
        if (k == s->seen_n && k < SG_NSEEN) {
            s->seen_req[s->seen_n++] = (uint16_t)key;
            con_puts("ignored svc "); con_hex(sp, 4); con_puts(" op "); con_hex(op, 2); con_puts(" len "); con_hex(plen - HDR, 3);
            for (unsigned i = HDR; i < plen && i < HDR + 12; i++) { con_putc(' '); con_hex(p[i], 2); }
            con_putc('\n');
        }
        return;
    }
    /* No request is reserved for the owner: with several LV1 systems, the one that manages the stagebox commands it
     * (clock, configuration, state) without having claimed it, and the guest identifies it
     * (https://github.com/normanalie/OpenStagebox/issues/6). */
    request(s, src, p, sp, op, p + HDR, plen - HDR, st, ms);
}

uint32_t sg_running(sg_t *s, uint32_t st) { return running_token(s, st); }

int sg_switch_pending(const sg_t *s, uint32_t *token, uint32_t *at)
{
    if (!s->has_pending) return 0;
    *token = s->pending_token; *at = s->pending_at;
    return 1;
}

void sg_tick(sg_t *s, uint32_t st, uint32_t ms)
{
    /* Over for good: the comparison alone would be true again when the milliseconds have gone half way round. */
    if (s->dev_state == 1 && s32(ms - s->ident_until) >= 0) s->dev_state = 0;
    if (!s->has_master) return;
    running_token(s, st);
    if (s->is_master) {
        if (s->has_switch && s32(st - s->switch_at) >= 0) { s->has_switch = 0; s->trans_state = 1; s->trans_value = 1; }
        if (s->trans_state == 5 && !s->has_pending && s32(st - s->unmute_at) >= 0) { s->trans_state = 0; s->trans_value = 1; }
        if (s32(ms - s->next_beacon_ms) >= 0) {          /* beacon, 10 times per second */
            s->next_beacon_ms += BEACON_INTERVAL_MS;
            if (s32(ms - BEACON_INTERVAL_MS - s->next_beacon_ms) > 0) s->next_beacon_ms = ms - BEACON_INTERVAL_MS;
            uint8_t *b = own_hdr(eth(s, BCAST, 1), 0, 0x04, S_SYNC, 0x01, 0x09);
            memset(b, 0, 48);
            /* Word 5 ("SOE Master Sticky") at 1 in the first two beacons after the role is taken, as a commercial
             * device does: a
             * slave Mac driver then resets its estimate. Words 8 and 9: configuration activated and its date, as long
             * as it has not started (1 = no date). */
            put32(b + 16, s->rate);
            if (s->sticky) { s->sticky--; put32(b + 20, 1); }
            put32(b + 28, s->running);
            if (s->has_pending) { put32(b + 32, s->pending_token); put32(b + 36, s->activation_at); }
            else put32(b + 36, 1);
            put32(b + 40, s->trans_state); put32(b + 44, s->trans_value);
            /* Word 0 written by the hardware when the frame leaves, as on a commercial device (its words 0 advance by exactly
             * 4,800): read at the start of the loop, it lagged by several samples, a variable number (copy, wait
             * behind the audio), and such a device as slave synchronises again from 8 samples of difference. The software value
             * is only used by the host bench. */
            put32(b, now_st(s, st));
            emit_at(s, b + 48, b);
        }
        return;
    }
    /* synchronisation exchange: 10 at the lock, then one per second to follow the correction */
    if ((s->sync_left || s->synced) && s32(ms - s->sync_next_ms) >= 0 && s->heard) {
        s->sync_next_ms = ms + (s->sync_left ? SYNC_INTERVAL_MS : 1000);
        s->sync_t1 = st; s->has_t1 = 1;
        uint8_t *b = own_hdr(eth(s, s->master, 1), 3, 0x04, S_SYNC, 0x02, 0x09);
        memset(b, 0, 20);
        put32(b, st);
        emit(s, b + 20);
    }
}

/* ------------------------------------------------------------------ hardware audio block */

/* Offset between our counter and the time base of the network: the same as in now_st(), so as in the beacons and the
 * synchronisation replies. Master after having been a slave, we keep the time base followed (moff not zero): the audio
 * must be dated in that base too (otherwise the packets are off by moff; measured on the board with a commercial
 * device). */
uint32_t sg_audio_offset(const sg_t *s) { return (locked(s) && s->has_mref) ? s->moff : 0; }
