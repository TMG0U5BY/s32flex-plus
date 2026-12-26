/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Peaks for two readers. See peaks.h. */
#include "device.h"
#include "peaks.h"
#include "sg.h"

#define PEAK 0xffffffu                    /* a peak has 24 bits */
static uint32_t pk_host[TX_CHANNELS + RX_CHANNELS];      /* bits 31:24: what peaks_db() gives, there because the RAM is short */
static uint16_t pk_web[TX_CHANNELS + RX_CHANNELS];
static uint64_t pk_clipped;
static uint16_t pk_taken;                /* when the values for the web were taken, low half of the ms */
static uint8_t pk_fresh;

void peaks_look(unsigned ch)
{
    uint32_t v = peaks_take(ch), h = pk_host[ch];
    if (v >= 0x7fffff) pk_clipped |= 1ull << ch;
    if (v > (h & PEAK)) pk_host[ch] = (h & ~PEAK) | v;
    if (v >> 8 > pk_web[ch]) pk_web[ch] = (uint16_t)(v >> 8);
}

uint64_t peaks_clipped(void)
{
    uint64_t c = pk_clipped;
    pk_clipped = 0;
    return c;
}

uint32_t peaks_host(unsigned ch)
{
    peaks_look(ch);
    uint32_t v = pk_host[ch];
    pk_host[ch] = v & ~PEAK;
    return v & PEAK;
}

/* dB below full scale of a peak of 16 bits: 6 for each doubling that is missing, then the rest from the next 3 bits. */
static unsigned attenuation(unsigned v)
{
    static const uint8_t rest[8] = { 5, 4, 4, 3, 2, 2, 1, 1 };
    if (v >= 32767) return 0;
    unsigned db = 0;
    if (!v) return PEAKS_NONE;
    if (v < 128) { v <<= 8; db = 48; }                   /* a quiet input must not take much longer than a loud one */
    for (; v < 16384; v <<= 1) db += 6;
    return db + rest[v >> 11 & 7];
}

unsigned peaks_db(unsigned ch, uint32_t ms)
{
    if (!ch) {
        pk_fresh = (uint16_t)(ms - pk_taken) >= PEAKS_MS;
        if (pk_fresh) pk_taken = (uint16_t)ms;
    }
    if (pk_fresh) {
        peaks_look(ch);
        pk_host[ch] = (pk_host[ch] & PEAK) | (uint32_t)attenuation(pk_web[ch]) << 24;
        pk_web[ch] = 0;
    }
    return pk_host[ch] >> 24;
}
