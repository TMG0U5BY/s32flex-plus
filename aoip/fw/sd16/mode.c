/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Choice of the operating mode, MAC address and names of the modes. See mode.h. */
#include "mode.h"
#include "crc32.h"
#include "util.h"

int mode_step(struct selector *m, uint32_t nwrites, uint32_t r0e, uint32_t ms)
{
    if (!nwrites) return ms >= MCU_TIMEOUT_MS ? MODE_ERR_MCU : MODE_WAIT;
    unsigned pos = mode_pos(r0e);
    if (!m->have || pos != m->pos) { m->have = 1; m->pos = (uint8_t)pos; m->since = ms; }
    if (ms - m->since < SEL_STABLE_MS) return MODE_WAIT;
    switch (pos) {
    case 0: return MODE_NORMAL;
    case 1: return MODE_NORMAL;                          /* 9-16: here a mode of its own goes, one day */
    default: return MODE_SAFE;
    }
}

void mode_mac(uint8_t mac[6], unsigned mode_byte, uint32_t dna_lo, uint32_t dna_hi)
{
    uint8_t d[8];
    put32(d, dna_lo); put32(d + 4, dna_hi & 0x1ffffffu);
    uint32_t c = crc32_eth(d, 8);
    mac[0] = 0x02; mac[1] = 0x53; mac[2] = (uint8_t)mode_byte;
    mac[3] = (uint8_t)(c >> 16); mac[4] = (uint8_t)(c >> 8); mac[5] = (uint8_t)c;
}

const char *mode_name(int mode)
{
    switch (mode) {
    case MODE_NORMAL: return "IONIC";
    case MODE_SAFE: return "IONIC 17-24, no preamps";
    case MODE_ERR_MCU: return "ERROR: the MCU did not write 0x0E in 15 s";
    case MODE_ERR_DNA: return "ERROR: Device DNA unreadable";
    default: return "waiting for the MCU";
    }
}
