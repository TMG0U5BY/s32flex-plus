/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* ARP: answers for our address, and the questions with which an address is tried and announced. */
#ifndef NET_ARP_H
#define NET_ARP_H
#include <stdint.h>

/* A received ARP frame of `len` bytes. */
void arp_frame(const uint8_t *frame, unsigned len);
/* Asks the network who has `target`, in the name of `sender`: 0 tries an address before it is used, the address itself
 * announces it (RFC 5227). */
void arp_ask(uint32_t sender, uint32_t target);

#endif
