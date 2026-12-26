/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* DHCP client (RFC 2131): our address, its renewal, and a new start when it is refused, runs out or the cable was out. */
#ifndef NET_DHCP_H
#define NET_DHCP_H
#include <stdint.h>

/* Once a second. */
void dhcp_second(int link);
/* A UDP datagram from port 67 to port 68, in a frame whose lengths are checked: `n` bytes of data. */
void dhcp_reply(const uint8_t *frame, unsigned n);
/* No server has answered three questions: time for an address of our own. */
int dhcp_unanswered(void);

/* Seconds left of the lease in use, with its netmask and router as they lie in a frame (0: the server named none). Without a lease
 * 0, and nothing is written. */
uint32_t dhcp_lease(uint32_t *mask, uint32_t *router);

#endif
