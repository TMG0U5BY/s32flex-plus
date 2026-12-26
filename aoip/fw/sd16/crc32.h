/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* CRC-32 of Ethernet, used to spread a few bytes over 32 bits: the Ethernet address from the Device DNA (mode.c), and with
 * the web page the first link-local address, the DHCP transaction and the TCP sequence numbers. No protection against anybody. */
#ifndef CRC32_H
#define CRC32_H
#include <stdint.h>

/* CRC-32 over `n` bytes. */
uint32_t crc32_eth(const uint8_t *p, unsigned n);

#endif
