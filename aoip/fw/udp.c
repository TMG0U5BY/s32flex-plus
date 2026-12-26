/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* UDP: received datagrams checked and handed out, headers of those that leave. See udp.h. */
/* Moving it to another processor: this file and everything that it hands datagrams to know nothing of the hardware. They get a frame as bytes and the time when it
 * came, and give a frame as bytes back. See docs/porting.md. */
#include "udp.h"
#include "arc.h"
#include "clock.h"
#include "igmp.h"
#include "info.h"
#include "mdns.h"
#include "net.h"
#include "rx.h"
#include "txflow.h"
#include "util.h"

static uint32_t frame[(42 + PKT_MAX + 3) / 4 + 1];

uint8_t *udp_data(void) { return (uint8_t *)frame + L4 + 8; }

/* The table of docs/interfaces.md, section 6. */
static void hand_out(const udp_in_t *in, uint32_t ms)
{
    switch (in->at) {
    case PORT_PTP_EVENT: case PORT_PTP_GENERAL: clock_packet(in, ms); return;
    case PORT_ARC: case PORT_CMC: arc_request(in, ms); return;
    case PORT_FLOW: txflow_request(in, ms); return;
    case PORT_MDNS: if (in->len > 2 && in->data[2] >> 7) rx_mdns(in, ms); else mdns_query(in, ms); return;
    case PORT_INFO: info_request(in, ms); return;
    case PORT_RX_CONTROL: rx_reply(in, ms); return;
    }
    unsigned flow = in->at - (unsigned)PORT_TX_MEDIA;
    if (flow < TX_FLOWS) txflow_alive(flow, in, ms);
}

int udp_frame(const uint8_t *f, unsigned len, uint64_t pos, uint32_t ms)
{
    if (len < L4 + 8 || get16(f + ETH_TYPE) != 0x0008 || (f[ETH_SRC] & 1) || !memcmp(f + ETH_SRC, dev.mac, 6)) return 0;
    unsigned head = (f[IP] & 15) * 4u, total = be16(f + IP + 2), proto = f[IP + 9], first = f[IP_SRC];
    int igmp = proto == PROTO_IGMP;
    if (!igmp && proto != PROTO_UDP) return 0;
    if (f[IP] >> 4 != 4 || head < 20 || total < head + 8 || total > len - IP || (be16(f + IP + 6) & 0x3fff)) return 0;
    const uint8_t *p = f + IP + head;
    unsigned l4 = total - head;
    if (!igmp && be16(p + 2) == 68) return 0;            /* DHCP: net.c */
    /* What is wrong is dropped here: net.c has no use for it either. An IGMP query may come from 0.0.0.0. */
    if (!net.ip || net_sum(f + IP, head, 0) != 0xffff || (!first && !igmp) || first == 127 || first >= 224) return 1;
    udp_in_t in = { f + ETH_SRC, get32(f + IP_SRC), get32(f + IP_DST), (uint16_t)be16(p), (uint16_t)be16(p + 2), p + 8, l4 - 8, pos };
    if (igmp) {
        if (net_sum(p, l4, 0) == 0xffff) igmp_message(p, l4, ms);
        return 1;
    }
    /* To us, or to a group; nothing here is for everybody. */
    if (head != 20 || be16(p + 4) != l4 || !(f[0] & 1 ? (f[IP_DST] & 0xf0) == 224 : in.to == net.ip)) return 1;
    if (get16(p + 6) && net_sum(f + IP_SRC, 8 + l4, (PROTO_UDP << 8) + swap16(l4)) != 0xffff) return 1;
    hand_out(&in, ms);
    return 1;
}

void ip_head(const uint8_t *mac, uint32_t ip, unsigned proto, unsigned l4, unsigned start)
{
    uint8_t *b = (uint8_t *)net.buf, group[6] = { 0x01, 0x00, 0x5e, ip >> 8 & 0x7f, (uint8_t)(ip >> 16), (uint8_t)(ip >> 24) };
    net_ip_head(mac ? mac : group, ip, proto, l4);
    put16(b + IP, start);
    if (!mac) b[IP + 8] = ip == GROUP_MDNS ? 255 : 1;
    put16(b + IP + 10, 0);
    if (start & 2) put32(b + L4, 0x0494);                /* 6 words: the option "router alert" */
    put16(b + IP + 10, ~net_sum(b + IP, (start & 15) * 4, 0));
}

void ip_send(unsigned l4) { net_send(net.buf, (L4 + l4 + 3) / 4, 0, L4 + l4); }

static void out(const uint8_t *mac, uint32_t ip, unsigned port, unsigned from, unsigned len)
{
    uint8_t *p = (uint8_t *)net.buf + L4;
    unsigned l4 = 8 + len;
    ip_head(mac, ip, PROTO_UDP, l4, port == PORT_PTP_EVENT || port == PORT_PTP_GENERAL ? 0xe045 : 0x0045);
    put16(p, swap16(from)); put16(p + 2, swap16(port));
    put16(p + 4, swap16(l4)); put16(p + 6, 0);
    unsigned sum = net_sum(p - 8, 8 + l4, (PROTO_UDP << 8) + swap16(l4)) ^ 0xffff;
    put16(p + 6, sum ? sum : 0xffff);                    /* 0 would mean: none */
    ip_send(l4);
}

void udp_send(const uint8_t *mac, uint32_t ip, unsigned port, unsigned from, unsigned len) { out(mac, ip, port, from, len); }
void udp_group(uint32_t group, unsigned port, unsigned from, unsigned len) { out(0, group, port, from, len); }
void udp_reply(const udp_in_t *in, unsigned len) { out(in->mac, in->ip, in->port, in->at, len); }
