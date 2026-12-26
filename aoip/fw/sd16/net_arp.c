/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* ARP. See net_arp.h. */
#include "net_arp.h"
#include "net.h"
#include "net_linklocal.h"
#include "util.h"

/* Places in the frame: operation, then sender and target, each an Ethernet and an IPv4 address. */
enum { ARP_OP = 20, ARP_SHA = 22, ARP_SPA = 28, ARP_THA = 32, ARP_TPA = 38, ARP_LEN = 42 };

static void arp_send(const uint8_t *to, unsigned op, uint32_t sender, const uint8_t *tha, uint32_t target)
{
    uint8_t *b = (uint8_t *)net.buf;
    memcpy(b, to, 6); memcpy(b + ETH_SRC, net.dev->mac, 6);
    put32(b + ETH_TYPE, 0x01000608); put32(b + 16, 0x04060008); put16(b + ARP_OP, op << 8);
    memcpy(b + ARP_SHA, net.dev->mac, 6); put32(b + ARP_SPA, sender);
    memcpy(b + ARP_THA, tha, 6); put32(b + ARP_TPA, target);
    net_send(net.buf, 0, net.buf, ARP_LEN);
}

void arp_ask(uint32_t sender, uint32_t target)
{
    static const uint8_t all[6] = { 255, 255, 255, 255, 255, 255 }, nobody[6];
    arp_send(all, 1, sender, nobody, target);
}

void arp_frame(const uint8_t *f, unsigned len)
{
    if (len < ARP_LEN || get32(f + ETH_TYPE) != 0x01000608 || get32(f + 16) != 0x04060008) return;
    uint32_t sender = get32(f + ARP_SPA), target = get32(f + ARP_TPA);
    int asks = get16(f + ARP_OP) == 0x0100;
    if (memcmp(f + ARP_SHA, net.dev->mac, 6) == 0 || linklocal_conflict(sender, asks ? target : 0)) return;
    if (asks && net.ip && target == net.ip) arp_send(f + ETH_SRC, 2, target, f + ARP_SHA, sender);
}
