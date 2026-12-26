/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * Converter auxiliary serial commands for the S32 ADDA board. */
#ifndef S32_CONV_H
#define S32_CONV_H

#include <stdint.h>

#define S32_CONV_RESET_HOLD_MS    500u
#define S32_CONV_CONFIG_DELAY_MS  250u
#define S32_CONV_CMDS             7u

struct s32_conv_cmd {
    uint8_t dac;              /* 0 = CS5368 ADC (PC4), 1 = PCM1690/CS4385 DAC (PB12) */
    uint8_t len;
    uint8_t bytes[3];
};

/* Fill the auxiliary serial writes for single speed (dbl = 0) or double
 * speed (dbl = 1). Returns the number of commands. */
unsigned s32_converter_cmds(int dbl, struct s32_conv_cmd cmds[S32_CONV_CMDS]);

#endif
