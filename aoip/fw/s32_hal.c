/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0 (see ../../LICENSE.md).
 *
 * S32 FPGA register and frame-window access over SPI (rtl/s32_spi.v).
 * Hardware SPI byte transfers come from s32_board.c on the target and from
 * the fake slave in tests/test_platform.c on the host. */
#include "hal.h"
#include <stdint.h>

void s32_spi_cs(int level);
uint8_t s32_spi_xfer(uint8_t tx);

static void header(int read, int burst, unsigned addr)
{
    uint16_t h = (uint16_t)((read ? 0x8000u : 0u) | (burst ? 0x4000u : 0u) | (addr & 0x3fffu));
    (void)s32_spi_xfer((uint8_t)(h >> 8));
    (void)s32_spi_xfer((uint8_t)h);
}

uint32_t s32_reg_read(unsigned off)
{
    uint32_t v = 0;
    s32_spi_cs(0);
    header(1, 0, off >> 2);
    (void)s32_spi_xfer(0);                       /* 8 dummy bits */
    for (unsigned i = 0; i < 4; i++)
        v = (v << 8) | s32_spi_xfer(0);
    s32_spi_cs(1);
    return v;
}

void s32_reg_write(unsigned off, uint32_t v)
{
    s32_spi_cs(0);
    header(0, 0, off >> 2);
    for (int i = 3; i >= 0; i--)
        (void)s32_spi_xfer((uint8_t)(v >> (8 * i)));
    s32_spi_cs(1);
}

uint32_t s32_reg_steady(unsigned off)
{
    uint32_t a, b = s32_reg_read(off);
    do {
        a = b;
        b = s32_reg_read(off);
    } while (a != b);
    return a;
}

void s32_frame_read(uint8_t *buf, unsigned len)
{
    if (!len) return;
    unsigned words = (len + 3u) / 4u;
    s32_spi_cs(0);
    header(1, 1, 0x0800);
    (void)s32_spi_xfer(0);                       /* 16 dummy bits */
    (void)s32_spi_xfer(0);
    for (unsigned w = 0; w < words; w++) {
        uint32_t v = 0;
        for (unsigned b = 0; b < 4; b++)
            v = (v << 8) | s32_spi_xfer(0);
        for (unsigned b = 0; b < 4; b++) {
            unsigned i = 4u * w + b;
            if (i < len) buf[i] = (uint8_t)(v >> (8u * b));
        }
    }
    s32_spi_cs(1);
}

void s32_frame_write(const uint8_t *buf, unsigned len)
{
    if (!len) return;
    unsigned words = (len + 3u) / 4u;
    s32_spi_cs(0);
    header(0, 1, 0x1000);
    for (unsigned w = 0; w < words; w++) {
        uint32_t v = 0;
        for (unsigned b = 0; b < 4; b++) {
            unsigned i = 4u * w + b;
            if (i < len) v |= (uint32_t)buf[i] << (8u * b);
        }
        for (int b = 3; b >= 0; b--)
            (void)s32_spi_xfer((uint8_t)(v >> (8 * b)));
    }
    s32_spi_cs(1);
}
