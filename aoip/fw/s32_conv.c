/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * Converter register values for the S32 ADDA board:
 *  - CS5368 GCTL 0x01: CPEN=1, slave all speeds, TDM 2-wire. Single rate:
 *    MDIV=00 (MCLK 12.288 MHz, ratio 256). Dual rate: MDIV=01, divide by 2
 *    (external MCLK 24.576 MHz, internal 12.288 MHz, ratio 128).
 *  - CS4385 register 0x03: 0xC0 single speed, 0xC1 double speed (TDM).
 *  - PCM1690 register 0x40: SRDA=01 single rate (0xAD), 10 dual rate
 *    (0xAE).
 *  - PCM1690 register 0x41: PSMDA=1, FMTDA=0110 I2S TDM at single rate,
 *    1000 high-speed I2S TDM (SCKI = BCK = 256 x Fs) at dual rate. */
#include "s32_conv.h"

unsigned s32_converter_cmds(int dbl, struct s32_conv_cmd cmds[S32_CONV_CMDS])
{
    const struct s32_conv_cmd list[S32_CONV_CMDS] = {
        { 0, 3, { 0x9E, 0x01, dbl ? 0x9B : 0x8B } },   /* ADC GCTL */
        { 1, 3, { 0x30, 0x02, 0x81 } },                /* DAC power */
        { 1, 3, { 0x30, 0x03, dbl ? 0xC1 : 0xC0 } },   /* DAC format */
        { 1, 3, { 0x30, 0x08, 0x00 } },                /* DAC mute */
        { 1, 3, { 0x30, 0x02, 0x80 } },                /* DAC power on */
        { 1, 2, { 0x40, dbl ? 0xAE : 0xAD } },         /* PCM1690 sample rate */
        { 1, 2, { 0x41, dbl ? 0x88 : 0x86 } },         /* PCM1690 format */
    };
    for (unsigned i = 0; i < S32_CONV_CMDS; i++) cmds[i] = list[i];
    return S32_CONV_CMDS;
}
