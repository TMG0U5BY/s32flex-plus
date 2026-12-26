/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * S32 preamp shift-chain image, LED mapping and UID MAC helpers.
 * The preamp bit map and gain codes are S32 hardware facts from s32flex-plus
 * (GPL-3.0-only, s32-core/src/preamp.rs); no GPL code is used here. */
#ifndef S32_PREAMP_H
#define S32_PREAMP_H

#include <stdint.h>

#define S32_PREAMP_BYTES   18
#define S32_PREAMP_STEPS   20
#define S32_PREAMP_PHANTOM 0x80u

/* settings[ch]: gain step 0..19, bit 7 = +48 V for input ch+1. */
void s32_preamp_image(uint8_t img[S32_PREAMP_BYTES], const uint8_t settings[16]);

/* S32 LED pin mask (bit 0 PC9 A green, bit 1 PC8 A red, bit 2 PC7 B green,
 * bit 3 PC6 B red) from the ATSB LED register layout (A [1:0], B [3:2];
 * 0 green, 1/2 red, 3 off). */
uint8_t s32_led_pins_from_reg(uint8_t reg);

/* Locally administered MAC 02:53:xx:xx:xx:xx from the three GD32 UID words. */
void s32_uid_mac(const uint32_t uid[3], uint8_t mac[6]);

#endif
