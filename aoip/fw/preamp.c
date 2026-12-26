/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* 48 V, output levels and the message to the original controller. See sg.h. From ../base/sd16/fw/sg_preamp.c, which has the commands of
 * LV1 in the same file. */
#include "sg.h"
#include "sg_gain.h"
#include "util.h"

static uint32_t phantom;                 /* the RAM starts at zero: 48 V off for all 32 inputs */
static uint32_t msg_48, read_48;         /* 48 V in the last message, and in the one before it, which has been read */
static uint16_t out_low;                 /* outputs at +18 dBu */

void sg_phantom_set(unsigned ch, int on)
{
    if (on) phantom |= 1u << ch; else phantom &= ~(1u << ch);
    sg_preamp_changed();
}
unsigned sg_phantom(void) { return phantom; }
unsigned sg_phantom_waits(void) { return sg_preamp_taken() ? 0 : (phantom ^ msg_48) | (msg_48 ^ read_48); }

void sg_out_full(unsigned out, int high)
{
    if (high) out_low &= (uint16_t)~(1u << out); else out_low |= (uint16_t)(1u << out);
    sg_level(SG_NPRE + out, high ? SG_LEVEL_0DB : SG_LEVEL_0DB / 2);
}
unsigned sg_out_low(void) { return out_low; }

/* AES50 auxiliary message of type 1, as the application 3.1 of the original controller expects it: word 0 = type 1, length 15, check;
 * word 1 = identifier (without a leading 'A' or 'G', which change a state of that controller); words 2 to 14 = one byte per channel, channel 1
 * in the least significant byte, bits 6:0 gain step, bit 7 48 V. It replaces its whole state at each message: the format carries
 * inputs 1 to 16 only. The S32 has no original controller; preamp_send() calls this only to advance the 48 V mute state for all 32 inputs. */
void sg_preamp_msg(uint32_t w[15])
{
    uint8_t v[52];
    read_48 = msg_48; msg_48 = phantom;
    memset(v, 0, sizeof v);
    for (unsigned i = 0; i < 16 && i < SG_NPRE; i++) v[i] = (uint8_t)(sg_gain_relay(i) | (phantom >> i & 1) << 7);
    w[1] = 0x57534720u;                  /* "WSG ", the one that is known to be taken */
    uint32_t c = (w[1] ^ w[1] >> 16) & 0xffff;
    for (unsigned i = 0; i < 13; i++) {
        w[2 + i] = get32(v + 4 * i);
        c = (c - (w[2 + i] ^ w[2 + i] >> 16)) & 0xffff;
    }
    w[0] = 1u | 15u << 8 | (~c & 0xffffu) << 16;
}
