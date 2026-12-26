/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The TCP side of the web page: port 80, one connection at a time, one answer per connection. */
#ifndef NET_TCP_H
#define NET_TCP_H
#include <stdint.h>

/* A received segment: frame with checked IPv4 header and TCP checksum, `n` bytes from the TCP header on, 20 at least. */
void tcp_segment(const uint8_t *frame, unsigned n, uint32_t ms);
/* Sends the answer, repeats what was not acknowledged, and gives up a connection that does not go on. Returns 1 if it sent a frame. */
int tcp_tick(uint32_t ms);
/* Forgets the connection, without a word to the other side: our address is gone. */
void tcp_forget(void);

#endif
