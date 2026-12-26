/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * S32 GD32F303 board functions (from hardware facts in s32flex-plus and
 * OpenAudioFPGA, no GPL code): clocks, SPI1, SysTick, GPIO safe states,
 * preamp chains, converters, output mute, LEDs, console, UID MAC. */
#ifndef S32_BOARD_H
#define S32_BOARD_H

#include <stdint.h>

void s32_board_init(void);
int s32_board_fpga_load(void);
void s32_board_systick_init(void);
void s32_board_delay_ms(uint32_t ms);
uint32_t s32_millis(void);

uint32_t s32_board_uid_word(unsigned i);
void s32_board_uid_mac(uint8_t mac[6]);

void s32_board_preamp_write(const uint8_t settings[32]);
void s32_board_preamp_safe(void);
void s32_board_converters_init(int dbl);

void s32_board_outputs_mute(int mute);
void s32_board_leds_mask(uint8_t mask);
void s32_board_leds_reg(uint8_t led_reg);

void s32_console_putc(char c);
int s32_console_getc(void);

/* USB CDC diagnostic console (s32_usb.c). */
void s32_usb_init(void);
void s32_usb_poll(void);
void s32_usb_putc(uint8_t c);
int s32_usb_getc(void);
int s32_usb_connected(void);

#endif
