/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* TCP for the web page. See net_tcp.h.
 *
 * A browser opens connections ahead of time and leaves them idle. With a single place they would keep the page away, so a
 * connection takes the place only when its request arrives: SYN is answered without remembering anything. Our first
 * sequence number is worked out from the addresses, the ports and the sequence number of the other side, and the first
 * data must confirm it. While the place is taken, the request of another connection is dropped; its sender repeats it
 * after some 0.2 to 0.3 s, and by then the place is mostly free. The number is no secret worth the name for a host that
 * sees our answers: there is no protection against hosts of the same network anyway.
 *
 * It is good for 4 to 8 s. A request may change something, and a host that never hears the answer repeats it for minutes: it must not
 * be carried out once more by then, when somebody else may have switched 48 V off. Until it is too old, `given_up` keeps it out: the next one
 * takes longer than that to give up. A request that comes too late gets a reset, so that a browser that had opened the connection ahead
 * of time opens another one.
 *
 * The request is read as it comes, in order, without being kept (web.c). The answer goes out one segment at a time, always
 * from tcp_tick(): the turn that read a frame does not make the answer too. The next segment follows when the last is
 * acknowledged as a whole; the last one closes the connection. So the other side always has the
 * whole answer when we forget the connection, and its own end is acknowledged without one.
 *
 * The window of the other side is not looked at: one segment of 512 bytes at most is on its way, and a host that has no
 * room for it drops it and gets it again. */
#include "net_tcp.h"
#include "crc32.h"
#include "net.h"
#include "util.h"
#include "web.h"

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
enum { T_FREE = 0, T_REQUEST, T_ANSWER };
#define T_REPEAT_MS    300               /* first repetition, then twice as long each time */
#define T_REPEATS      3
#define T_REQUEST_MS   3000              /* for the whole request */

struct tcp_peer { uint32_t ip; uint8_t mac[6], port[2]; };
static struct {
    struct tcp_peer peer;
    uint32_t start;                      /* our first sequence number, kept after the end: see below */
    uint32_t given_up;                   /* that of the last connection whose answer nobody acknowledged */
    uint32_t rcv, snd;                   /* next byte expected; first byte of the segment on its way */
    uint32_t due;
    uint16_t len;                        /* what that segment counts for, its end included */
    uint8_t state, part, last;
    uint8_t tries;                       /* times that segment has been sent */
} tcp;

void tcp_forget(void) { tcp.state = T_FREE; }

static void t_send(const struct tcp_peer *to, uint32_t seq, uint32_t ack, unsigned flags, const struct web_part *p)
{
    static const struct web_part none;
    uint8_t *t = (uint8_t *)net.buf + L4;
    if (!p) p = &none;
    unsigned head = flags & SYN ? 24 : 20, l4 = head + p->len;
    net_ip_head(to->mac, to->ip, PROTO_TCP, l4);
    put16(t, 0x5000); memcpy(t + 2, to->port, 2);        /* port 80 */
    put16(t + 4, swap16(seq >> 16)); put16(t + 6, swap16(seq));
    put16(t + 8, swap16(ack >> 16)); put16(t + 10, swap16(ack));
    t[12] = (uint8_t)(head << 2); t[13] = (uint8_t)flags;
    put16(t + 14, swap16(NET_MSS)); put32(t + 16, 0);    /* window: one full segment */
    if (flags & SYN) put32(t + 20, 0x0402 | swap16(NET_MSS) << 16);
    put16(t + 16, ~net_sum(t - 8, 8 + head, p->sum + (PROTO_TCP << 8) + swap16(l4)));
    /* The data starts in the middle of a word, as it lies in p->data: that half goes with the headers. */
    if (p->len) net.buf[13] = (net.buf[13] & 0xffff) | (p->data[0] & 0xffff0000u);
    net_send(net.buf, 14, p->len ? p->data + 1 : net.buf + 14, L4 + l4);
}

/* Our first sequence number for the connection of the received segment, whose first number is `seq`, but for its age: t_age() goes on top. */
static uint32_t t_start(const uint8_t *f, uint32_t seq)
{
    uint8_t k[16];
    memcpy(k, f + IP_SRC, 12); put32(k + 12, seq);
    return crc32_eth(k, 16) ^ net.secret;
}

static uint32_t t_age(uint32_t ms) { return ms >> 12; }

/* The segment `part` of the answer is to be sent, at the next turn. */
static void t_next(unsigned part, uint32_t ms) { tcp.part = (uint8_t)part; tcp.tries = 0; tcp.due = ms; }

/* Sends the current segment of the answer, for the first time or again. */
static void t_answer(uint32_t ms)
{
    struct web_part p;
    web_answer(tcp.part, &p, ms);
    tcp.last = p.last; tcp.len = (uint16_t)(p.len + p.last);
    tcp.due = ms + (T_REPEAT_MS << tcp.tries++);
    t_send(&tcp.peer, tcp.snd, tcp.rcv, ACK | PSH | (p.last ? FIN : 0), &p);
}

int tcp_tick(uint32_t ms)
{
    if (!tcp.state || (int32_t)(ms - tcp.due) < 0) return 0;
    if (tcp.state == T_ANSWER) {
        if (tcp.tries <= T_REPEATS) { t_answer(ms); return 1; }
        tcp.given_up = tcp.start;
    }
    tcp_forget();
    t_send(&tcp.peer, tcp.snd, tcp.rcv, RST | ACK, 0);
    return 1;
}

void tcp_segment(const uint8_t *f, unsigned n, uint32_t ms)
{
    const uint8_t *t = f + L4;
    unsigned head = t[12] >> 4 << 2, flags = t[13];
    uint32_t seq = be32(t + 4), ack = be32(t + 8);
    if (get16(t + 2) != 0x5000 || head < 20 || head > n || n - head > NET_MSS) return;
    n -= head;
    struct tcp_peer from;
    from.ip = get32(f + IP_SRC); memcpy(from.mac, f + ETH_SRC, 6); memcpy(from.port, t, 2);
    int ours = tcp.state && from.ip == tcp.peer.ip && memcmp(from.port, tcp.peer.port, 2) == 0;
    if (flags & RST) {
        if (ours && seq == tcp.rcv) tcp_forget();
        return;
    }
    if (flags & SYN) {
        if (!(flags & (ACK | FIN))) t_send(&from, t_start(f, seq) ^ t_age(ms), seq + 1, SYN | ACK, 0);
        return;
    }
    if (!(flags & ACK)) return;
    if (!ours) {
        uint32_t start = ack - 1, given = start ^ t_start(f, seq - 1);       /* t_age() when the number was given out */
        /* No number of ours: also when the second segment of a request comes before the first one, which is then repeated. */
        if (tcp.state || !n || given > t_age(ms)) {
            if (flags & FIN) t_send(&from, ack, seq + n + 1, ACK, 0);
            return;
        }
        /* Too old, or that of the last connection or of the last one given up: a late copy of its request. */
        if (t_age(ms) - given > 1 || start == tcp.start || start == tcp.given_up) {
            t_send(&from, ack, seq + n, RST | ACK, 0);
            return;
        }
        memcpy(&tcp.peer, &from, sizeof from); tcp.start = start; tcp.rcv = seq; tcp.snd = ack;
        tcp.state = T_REQUEST; tcp.due = ms + T_REQUEST_MS;
        web_request();
    }
    if (tcp.state == T_REQUEST) {
        int whole = 0;
        if (seq == tcp.rcv) {
            if (!n && !(flags & FIN)) return;
            tcp.rcv += n + (flags & FIN);
            whole = web_feed(t + head, n);
            if (whole) { tcp.state = T_ANSWER; t_next(0, ms); return; }
            if (flags & FIN) tcp_forget();
        }
        t_send(&from, tcp.snd, tcp.rcv, ACK, 0);         /* also after a gap or a repetition: says what is missing */
        return;
    }
    if (flags & FIN && seq == tcp.rcv && !n) tcp.rcv++;
    if (tcp.tries && ack == tcp.snd + tcp.len) {
        tcp.snd = ack;
        if (!tcp.last) { t_next(tcp.part + 1u, ms); return; }
        tcp_forget();
    }
    if (flags & FIN) t_send(&from, tcp.snd, tcp.rcv, ACK, 0);
}
