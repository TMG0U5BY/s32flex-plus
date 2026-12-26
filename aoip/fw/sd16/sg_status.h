/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The status record: what the unit knows of itself, in one reply that clears nothing. LV1 owns the counters that a read
 * clears (losses, meters), so a second reader, the Manager for example, must leave them alone. Read only. The words are
 * listed in docs/protocols/soundgrid/ionic-16.md and decoded by tools/diagnostics/sd16_status.py. */
#ifndef SG_STATUS_H
#define SG_STATUS_H
#include "sg.h"

#define SG_STATUS_PROP     0x53443136u   /* "SD16", far from the small numbers of LV1 */
#define SG_STATUS_VERSION  1             /* raise it when a word changes its meaning; new words go to the end */
#define SG_STATUS_LEN      (4 * (7 + SG_STATUS_HW))

/* The words that the platform gives, in their order (sg_hw_status()). After HW_PACKETS come, as in the audio block, HW_DAMAGED and
 * HW_GAPS. */
enum { HW_STATE, HW_PLL, HW_ETHERNET, HW_RX_CHECK, HW_PHASE, HW_FRAMES, HW_CELL, HW_ADC, HW_PRE, HW_PACKETS, HW_DAMAGED, HW_GAPS,
       HW_MS, HW_DIGITAL, SG_STATUS_HW };

/* Writes the record, SG_STATUS_LEN bytes. */
void sg_status(const sg_t *s, uint8_t *d);

/* Provided by the platform: state word (as word 1 over JTAG), then registers, counters and the milliseconds. Must not read
 * a register that a read clears. */
void sg_hw_status(uint32_t w[SG_STATUS_HW]);

#endif
