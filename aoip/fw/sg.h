/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Stand-in for ../base/sd16/fw/sg.h, whose place it takes (shadow.h): what the files reused from there need of the SoundGrid
 * control plane, and nothing else. The names stay theirs. */
#ifndef SG_H
#define SG_H
#include "device.h"

typedef device_t sg_t;                   /* net.c wants the Ethernet address in it */

#define SG_NPRE       32
#define SG_NOUT       16
#define SG_NXLR       16                 /* all 16 analog outputs have a full-scale choice */
#define SG_SAFE_FIRST 16                 /* inputs 17-32 start at safe relay step 0, 48 V off */
#define SG_LEVEL_0DB  8192u

/* 48 V of input `ch` (0 to 31). Off at start. The lock, the mute (sg_mute.c) and the relays follow from it. */
void sg_phantom_set(unsigned ch, int on);
unsigned sg_phantom(void);               /* 48 V asked for, bit 0 input 1, up to bit 31 input 32 */
/* Full scale of output `out` (0 to 15): +24 dBu, that of the converters, or +18, half the digital level. */
void sg_out_full(unsigned out, int high);
unsigned sg_out_low(void);               /* the outputs at +18, bit 0 output 1 */
/* The complete message for the original controller: relay steps (sg_gain.c) and 48 V. Call it when the last one has been read. */
void sg_preamp_msg(uint32_t w[15]);
unsigned sg_phantom_waits(void);         /* inputs whose 48 V the original controller has not read yet */
/* The LEDs blink for 10 s. */
static inline void sg_identify(sg_t *s, uint32_t ms) { s->identify_until = (ms + 10000) | 1; }

/* Provided by main.c. */
void sg_preamp_changed(void);            /* the message is to be sent */
int sg_preamp_taken(void);               /* the original controller has taken the last one */
void sg_level(unsigned ch, unsigned level);   /* digital level: inputs 0 to 31, outputs 32 to 47 */

#endif
