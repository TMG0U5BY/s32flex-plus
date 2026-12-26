/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The unit on the computer. See platform.h. */
#include "platform.h"
#include "hal.h"
#include "net.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

sent_t sent[SENT_MAX];
unsigned sent_n, aud_writes;
uint32_t aud_wrote[32], aud_reads[32];
void (*aud_hook)(unsigned n, uint32_t v);
struct net net = { .dev = &dev, .ip = IPV4(169, 254, 7, 9) };

static uint8_t *buffer;                  /* of its exact size, so that a write behind it is seen */

uint8_t *udp_data(void)
{
    if (!buffer) { buffer = malloc(PKT_MAX); assert(buffer); udp_dirty(); }
    return buffer;
}

void udp_dirty(void) { memset(udp_data(), 0xa5, PKT_MAX); }

void udp_send(const uint8_t *mac, uint32_t ip, unsigned port, unsigned from, unsigned len)
{
    assert(sent_n < SENT_MAX && len <= PKT_MAX);
    sent_t *s = &sent[sent_n++];
    memset(s, 0, sizeof *s);
    if (mac) memcpy(s->mac, mac, 6);
    s->ip = ip; s->port = (uint16_t)port; s->from = (uint16_t)from; s->len = len;
    memcpy(s->data, udp_data(), len);
    udp_dirty();
}

void udp_group(uint32_t group, unsigned port, unsigned from, unsigned len) { udp_send(0, group, port, from, len); }
void udp_reply(const udp_in_t *in, unsigned len) { udp_send(in->mac, in->ip, in->port, in->at, len); }

udp_in_t from(uint32_t ip, unsigned port, unsigned at, const uint8_t *data, unsigned len)
{
    static uint8_t mac[6] = { 2, 0, 0, 0, 0, 0 };
    mac[5] = (uint8_t)(ip >> 24);
    return (udp_in_t){ mac, ip, net.ip, (uint16_t)port, (uint16_t)at, data, len, 0 };
}

void aud_write(unsigned n, uint32_t v)
{
    assert(n < 32);
    aud_wrote[n] = v; aud_writes++;
    if (aud_hook) aud_hook(n, v);
}
uint32_t aud_read(unsigned n) { assert(n < 32); return aud_reads[n]; }
void con_putc(char c) { (void)c; }
