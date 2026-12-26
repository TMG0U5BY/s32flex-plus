/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* DHCP client. See net_dhcp.h.
 *
 * The age of a lease is kept in seconds, because it can be longer than the milliseconds count, and follows the clock: calls
 * can be missing for a while (net_turn() in main.c). The pauses between questions count calls: they only get longer then.
 * A server is believed as it is, like everywhere: DHCP has no protection. */
#include "net_dhcp.h"
#include "crc32.h"
#include "net.h"
#include "util.h"

enum { D_OFF = 0, D_DISCOVER, D_REQUEST, D_BOUND };
enum { M_DISCOVER = 1, M_OFFER = 2, M_REQUEST = 3, M_ACK = 5, M_NAK = 6 };
/* Places in a message. */
enum { B_XID = 4, B_CIADDR = 12, B_YIADDR = 16, B_CHADDR = 28, B_MAGIC = 236, B_OPT = 240, B_LEN = 300 };
#define DHCP_MAGIC     0x63538263u
#define RENEW_MIN_S    60                /* between two questions while the lease runs */

static uint8_t d_state, d_tries, d_wait;
static uint8_t d_asked, d_silent;        /* a renewal is on its way; no server has answered since the link came */
static uint8_t d_mac[6];                 /* where the server's answer came from: the renewal goes there */
static uint32_t d_xid, d_server, d_offer;
static uint32_t d_age, d_lease, d_t2, d_next;      /* seconds since the lease began */
static uint32_t d_ms;                    /* the moment that d_age stands for */
static uint32_t d_mask, d_router;        /* for the web page only: every answer goes back the way the question came */

int dhcp_unanswered(void) { return d_silent; }

uint32_t dhcp_lease(uint32_t *mask, uint32_t *router)
{
    if (d_state != D_BOUND) return 0;
    *mask = d_mask; *router = d_router;
    return d_lease - d_age;
}

/* Looks for a server, with the first question at the next second. */
static void d_start(void)
{
    d_state = D_DISCOVER; d_tries = 0; d_wait = 0; d_asked = 0;
    /* Unlike those of other stageboxes, and new each time. */
    d_xid = (d_xid ? d_xid : crc32_eth(net.dev->mac, 6)) + 1;
}

static uint8_t *d_option(uint8_t *p, unsigned code, uint32_t v)
{
    p[0] = (uint8_t)code; p[1] = 4; put32(p + 2, v);
    return p + 6;
}

static void d_send(unsigned type)
{
    static const uint8_t all[6] = { 255, 255, 255, 255, 255, 255 };
    uint8_t *b = (uint8_t *)net.buf + L4, *m = b + 8, *p = m + B_OPT;
    int renew = d_state == D_BOUND, direct = renew && d_age < d_t2;
    uint32_t ip = net.ip;
    memset(m, 0, B_LEN);
    if (!renew) net.ip = 0;                              /* source 0.0.0.0, even with an address of our own choice */
    net_ip_head(direct ? d_mac : all, direct ? d_server : 0xffffffff, PROTO_UDP, 8 + B_LEN);
    net.ip = ip;
    put32(b, 0x43004400); put32(b + 4, swap16(8 + B_LEN));       /* ports 68 to 67; no checksum, as IPv4 allows */
    put32(m, 0x00060101); put32(m + B_XID, d_xid);
    if (renew) put32(m + B_CIADDR, ip);
    memcpy(m + B_CHADDR, net.dev->mac, 6);
    put32(m + B_MAGIC, DHCP_MAGIC);
    p[0] = 53; p[1] = 1; p[2] = (uint8_t)type;
    p[3] = 55; p[4] = 2; p[5] = 1; p[6] = 3;             /* asks for netmask and router: some servers send them only then */
    p = d_option(p + 7, 12, 0x36314453);                 /* host name "SD16", for the list of the router */
    if (d_state == D_REQUEST) { p = d_option(p, 50, d_offer); p = d_option(p, 54, d_server); }
    *p = 255;
    net_send(net.buf, 0, net.buf, L4 + 8 + B_LEN);
}

void dhcp_second(int link)
{
    if (!link) {
        if (net.ip) net_set_ip(0);
        d_state = D_OFF; d_asked = 0; d_silent = 0;
        return;
    }
    if (d_state == D_OFF) d_start();
    if (d_state == D_BOUND) {
        uint32_t passed = (net.ms - d_ms) / NET_SECOND_MS;
        d_age += passed; d_ms += passed * NET_SECOND_MS;
        if (d_age >= d_lease) { net_set_ip(0); d_start(); return; }
        if (d_age < d_next) return;
        uint32_t half = ((d_age < d_t2 ? d_t2 : d_lease) - d_age) / 2;
        d_next = d_age + (half < RENEW_MIN_S ? RENEW_MIN_S : half);
        if (d_age < d_t2 && d_next > d_t2) d_next = d_t2;
        d_asked = 1;
        d_send(M_REQUEST);
        return;
    }
    if (d_wait && --d_wait) return;
    if (d_state == D_REQUEST && d_tries == 3) d_start();
    d_wait = (uint8_t)(2 << d_tries);                    /* 2, 4, 8, 16, then every 32 s */
    if (d_tries < 4) d_tries++;
    if (d_tries == 3 && d_state == D_DISCOVER) d_silent = 1;
    d_send(d_state == D_REQUEST ? M_REQUEST : M_DISCOVER);
}

void dhcp_reply(const uint8_t *f, unsigned n)
{
    const uint8_t *m = f + L4 + 8;
    unsigned type = 0;
    uint32_t server = 0, lease = 0, t1 = 0, t2 = 0, mask = 0, router = 0;
    if (n < B_OPT || m[0] != 2 || get32(m + B_XID) != d_xid || memcmp(m + B_CHADDR, net.dev->mac, 6) || get32(m + B_MAGIC) != DHCP_MAGIC)
        return;
    for (unsigned i = B_OPT; i < n && m[i] != 255; ) {
        if (!m[i]) { i++; continue; }                    /* padding */
        if (i + 2 > n || i + 2 + m[i + 1] > n) return;
        const uint8_t *v = m + i + 2;
        if (m[i] == 53 && m[i + 1] == 1) type = v[0];
        if (m[i] == 3 && m[i + 1] >= 4) router = get32(v);       /* the first of a list */
        if (m[i + 1] == 4) switch (m[i]) {
            case 1: mask = get32(v); break;
            case 54: server = get32(v); break;
            case 51: lease = be32(v); break;
            case 58: t1 = be32(v); break;
            case 59: t2 = be32(v); break;
            default: break;
        }
        i += 2 + m[i + 1];
    }
    uint32_t ip = get32(m + B_YIADDR);
    unsigned first = ip & 255;
    int usable = first && first != 127 && first < 224;
    if (d_state == D_DISCOVER && type == M_OFFER && server && usable) {
        d_offer = ip; d_server = server;
        d_state = D_REQUEST; d_tries = 0; d_wait = 0;    /* asked for at the next second */
    } else if (d_state == D_REQUEST ? server == d_server : d_asked) {
        if (type == M_NAK) {
            if (d_state == D_BOUND) net_set_ip(0);       /* else it is that of net_linklocal.c, or none */
            d_start();
        }
        else if (type == M_ACK && lease && usable) {
            d_state = D_BOUND; d_asked = 0; d_silent = 0; d_age = 0; d_ms = net.ms;
            if (server) d_server = server;
            memcpy(d_mac, f + ETH_SRC, 6);
            if (!t2 || t2 > lease) t2 = lease - lease / 8;
            if (!t1 || t1 > t2) t1 = lease / 2 < t2 ? lease / 2 : t2;
            d_mask = mask; d_router = router;
            d_lease = lease; d_t2 = t2; d_next = t1;
            if (ip != net.ip) net_set_ip(ip);
        }
    }
}
