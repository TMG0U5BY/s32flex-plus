/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* UDP on top of the IPv4 of ../base/sd16/fw/net.c, which has no UDP of its own but for DHCP.
 *
 * One rule, the one of net.h: a call handles one frame, sends ONE frame at most, and never waits. Every function of this
 * program that may send says so by its result, 1 if it did, and is only called when the transmitter is free (main.c).
 *
 * No address table: an answer goes back to the Ethernet address that the question came from, and a multicast frame of
 * another unit tells us its address too. */
#ifndef UDP_H
#define UDP_H
#include <stdint.h>

/* A received datagram. It lies in the receive queue and is gone after the call. */
typedef struct {
    const uint8_t *mac;                  /* Ethernet address of the sender, 6 bytes */
    uint32_t ip, to;                     /* sender and target, see IPV4() in device.h */
    uint16_t port, at;                   /* port of the sender, port at our side */
    const uint8_t *data; unsigned len;
    uint64_t pos;                        /* when its first byte came: local position, see clock.h */
} udp_in_t;

/* A received frame of `len` bytes without the FCS. Returns 1 if it was UDP or IGMP and is done, else 0: it is for
 * net_frame(), as are all datagrams to port 68. Lengths, IPv4 header and UDP checksum (0 is right) are checked here; what is wrong
 * is dropped, and everything while we have no address. The table of who gets which port: docs/interfaces.md. */
int udp_frame(const uint8_t *frame, unsigned len, uint64_t pos, uint32_t ms);

/* Where the next datagram is built: PKT_MAX bytes (msg.h). There is one place for the whole program, so its content is gone
 * after the next frame that anybody sends. The 42 bytes before it belong to the headers and begin on a word: net.c builds its own
 * frames there. */
uint8_t *udp_data(void);

/* Send `len` bytes from udp_data(). `from`: port at our side. What goes to ports 319 and 320 gets the priority of the clock. */
void udp_send(const uint8_t *mac, uint32_t ip, unsigned port, unsigned from, unsigned len);
/* The same to a multicast group: its Ethernet address follows from the group. */
void udp_group(uint32_t group, unsigned port, unsigned from, unsigned len);
/* The same back to the sender of `in`, from the port that it wrote to. */
void udp_reply(const udp_in_t *in, unsigned len);

/* For igmp.c, on the frame in net.buf. */
#define PROTO_IGMP 2
/* Ethernet and IPv4 headers for `l4` bytes behind the first 20 of IPv4. `mac` = 0: to the group `ip`, time to live 1, or 255 for mDNS.
 * `start`: the first two bytes of the header as they lie in the frame, 0x0045, or 0xc046 with the option that makes routers and switches look
 * at the packet: its 4 bytes are the first of the `l4`. */
void ip_head(const uint8_t *mac, uint32_t ip, unsigned proto, unsigned l4, unsigned start);
/* Sends it. */
void ip_send(unsigned l4);

#endif
