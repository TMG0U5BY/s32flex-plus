/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* CRC-32 of Ethernet. See crc32.h. */
#include "crc32.h"

uint32_t crc32_eth(const uint8_t *p, unsigned n)
{
    /* Four bits at a time: bit by bit, the 16 bytes for the number of a connection took 0.28 ms of the 2 that a frame of the web may take. */
    static const uint32_t four[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c };
    uint32_t c = 0xffffffffu;
    while (n--) {
        c ^= *p++;
        c = c >> 4 ^ four[c & 15];
        c = c >> 4 ^ four[c & 15];
    }
    return ~c;
}
