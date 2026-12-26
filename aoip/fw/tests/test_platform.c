/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * Host tests for the S32 SPI register/frame protocol and preamp/LED/MAC
 * helpers. A fake gateware slave models rtl/s32_spi.v and rtl/s32_regs.v. */
#include "hal.h"
#include "led.h"
#include "mode.h"
#include "s32_preamp.h"
#include "s32_conv.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t regs[1024];
static uint8_t rx_frame[4096], tx_frame[4096];
static uint8_t hdr[2];
static unsigned hdr_bits, tx_bits, rx_bits;
static int cs_active, hdr_done, is_read, is_burst;
static unsigned addr;
static uint32_t shift_out;
static uint8_t cap[8];
static unsigned cap_bits;
static uint8_t last_header[2];
static uint16_t last_addr;
static int burst_started, burst_ended;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void header_done(void)
{
    uint16_t h = (uint16_t)(hdr[0] << 8 | hdr[1]);
    last_header[0] = hdr[0]; last_header[1] = hdr[1];
    is_read = (h >> 15) & 1;
    is_burst = (h >> 14) & 1;
    addr = h & 0x3fff;
    last_addr = (uint16_t)addr;
    hdr_done = 1;
    tx_bits = 0;
    rx_bits = is_read ? (is_burst ? 2u : 1u) : 0;
    shift_out = 0;
    cap_bits = 0;
    if (is_burst) burst_started = 1;
}

void s32_spi_cs(int level)
{
    if (!level) {
        cs_active = 1; hdr_done = 0; hdr_bits = 0; tx_bits = 0; rx_bits = 0;
        cap_bits = 0; burst_started = 0; burst_ended = 0;
        return;
    }
    if (cs_active && hdr_done && is_burst && !is_read) burst_ended = 1;
    cs_active = 0;
}

uint8_t s32_spi_xfer(uint8_t tx)
{
    uint8_t rx = 0;
    assert(cs_active);
    if (!hdr_done) {
        hdr[hdr_bits++] = tx;
        if (hdr_bits == 2) header_done();
        return 0;
    }
    /* Fill read data one byte at a time after any dummy bits. */
    if (is_read) {
        if (rx_bits) { rx_bits--; return 0; }
        if (tx_bits == 0) {
            if (!is_burst) {
                shift_out = regs[addr];
            } else {
                unsigned base = addr >= 0x1000 ? 0x1000 : 0x0800;
                unsigned word = addr - base;
                assert(is_burst);
                shift_out = 0;
                for (unsigned b = 0; b < 4; b++) shift_out |= (uint32_t)rx_frame[4 * word + b] << (8 * b);
            }
        }
        rx = (uint8_t)(shift_out >> (24 - 8 * tx_bits));
        tx_bits++;
        if (tx_bits == 4) {
            tx_bits = 0;
            if (is_burst) addr += 1;
        }
        return rx;
    }
    /* Writes: collect 4 bytes, then commit. */
    cap[cap_bits / 8] = tx;
    cap_bits += 8;
    if (cap_bits == 32) {
        uint32_t v = be32(cap);
        if (!is_burst) {
            if (addr < 1024) regs[addr] = v;
        } else {
            unsigned base = addr >= 0x1000 ? 0x1000 : 0x0800;
            unsigned off = 4 * (addr - base);
            for (unsigned b = 0; b < 4; b++) tx_frame[off + b] = (uint8_t)(v >> (8 * b));
            addr += 1;
        }
        cap_bits = 0;
    }
    return 0;
}

static void test_regs(void)
{
    memset(regs, 0, sizeof regs);
    s32_reg_write(0x44, 0x12345678u);
    assert(last_addr == 0x44 / 4);
    assert((last_header[0] & 0xC0) == 0);
    assert(regs[0x44 / 4] == 0x12345678u);
    assert(s32_reg_read(0x44) == 0x12345678u);
    assert((last_header[0] & 0xC0) == 0x80);
    assert((last_addr == 0x44 / 4));
    regs[0x70 / 4] = 0x00000002u;
    assert(s32_reg_steady(0x70) == 2u);
}

static void test_frames(void)
{
    uint8_t src[37], got[37];
    for (unsigned i = 0; i < sizeof src; i++) src[i] = (uint8_t)(i * 7 + 3);
    memset(tx_frame, 0, sizeof tx_frame);
    s32_frame_write(src, sizeof src);
    assert(burst_started && burst_ended);
    assert((last_header[0] & 0xC0) == 0x40);          /* write, burst */
    assert(last_addr == 0x1000);
    for (unsigned w = 0; w < (sizeof src + 3) / 4; w++) {
        uint32_t want = 0;
        for (unsigned b = 0; b < 4; b++) {
            unsigned i = 4 * w + b;
            if (i < sizeof src) want |= (uint32_t)src[i] << (8 * b);
        }
        uint32_t have = 0;
        for (unsigned b = 0; b < 4; b++) have |= (uint32_t)tx_frame[4 * w + b] << (8 * b);
        assert(have == want);
    }
    memcpy(rx_frame, src, sizeof src);
    s32_frame_read(got, sizeof got);
    assert((last_header[0] & 0xC0) == 0xC0);          /* read, burst */
    assert(last_addr == 0x0800);
    assert(memcmp(got, src, sizeof got) == 0);
}

static void test_mac_led_preamp(void)
{
    uint32_t uid[3] = { 0x12345678u, 0x9abcdef0u, 0x0fedcba9u };
    uint8_t m1[6], m2[6];
    s32_uid_mac(uid, m1);
    s32_uid_mac(uid, m2);
    assert(memcmp(m1, m2, 6) == 0);
    assert(m1[0] == 0x02u && m1[1] == 0x53u);
    uid[0] ^= 1;
    s32_uid_mac(uid, m2);
    assert(memcmp(m1, m2, 6) != 0);

    assert(s32_led_pins_from_reg(0x00) == 0x05);
    assert(s32_led_pins_from_reg(0x01) == 0x06);
    assert(s32_led_pins_from_reg(0x0A) == 0x0A);
    assert(s32_led_pins_from_reg(0x0F) == 0x00);
    assert(s32_led_pins_from_reg(0x04) == 0x09);

    uint8_t set[16] = { 0 }, img0[18], img1[18], img2[18];
    s32_preamp_image(img0, set);
    assert(img0[0] | img0[1] | img0[2]);              /* minimum gain is a real code */
    set[0] = 19; s32_preamp_image(img1, set);
    assert(memcmp(img0, img1, 18) != 0);
    set[0] = 0x80; s32_preamp_image(img2, set);
    assert(memcmp(img0, img2, 18) != 0);
    set[0] = 0xFF; s32_preamp_image(img1, set);
    set[0] = 0x80; s32_preamp_image(img2, set);
    assert(memcmp(img1, img2, 18) == 0);              /* out-of-range gain uses step 0 */
}

static void test_leds(void)
{
    led_in_t in = { MODE_NORMAL, 0, 0, 0, 0 };
    assert(led_reg(&in, 0) == 0x0E);                  /* A red no link, B off */
    assert(s32_led_pins_from_reg(0x0E) == 0x02);
    in.links = 1;
    assert(led_reg(&in, 0) == 0x0C);                  /* A green link, B off */
    assert(s32_led_pins_from_reg(0x0C) == 0x01);
    in.links = 3; in.activity = 1;
    assert(led_reg(&in, 0) == 0x00);                  /* A green, B green traffic */
    assert(s32_led_pins_from_reg(0x00) == 0x05);
    in.links = 2; in.activity = 0;
    assert(led_reg(&in, 0) == 0x0E);                  /* A red no link, B off */
    assert(s32_led_pins_from_reg(0x0E) == 0x02);
    in.links = 1; in.identify = 1;
    assert(led_reg(&in, 0) == 0x00);                  /* identify overrides, all 4 pins on */
    in.identify = 0; in.mode = MODE_ERR_DNA;
    assert(led_reg(&in, 0) == 0x0A);                  /* out of network: both red slowly */
    assert(led_reg(&in, 512) == 0x0F);
    in.mode = MODE_WAIT;
    assert(led_reg(&in, 0) == 0x0F);
}

static void test_converter_plan(void)
{
    static const uint8_t single[S32_CONV_CMDS][4] = {
        { 0, 3, 0x9E, 0x01 }, { 1, 3, 0x30, 0x02 }, { 1, 3, 0x30, 0x03 },
        { 1, 3, 0x30, 0x08 }, { 1, 3, 0x30, 0x02 }, { 1, 2, 0x40, 0 },
        { 1, 2, 0x41, 0 },
    };
    static const uint8_t single_tail[S32_CONV_CMDS] = { 0x8B, 0x81, 0xC0, 0x00, 0x80, 0xAD, 0x86 };
    static const uint8_t dual_tail[S32_CONV_CMDS] = { 0x9B, 0x81, 0xC1, 0x00, 0x80, 0xAE, 0x88 };
    struct s32_conv_cmd c[S32_CONV_CMDS];
    assert(S32_CONV_RESET_HOLD_MS == 500u);
    assert(S32_CONV_CONFIG_DELAY_MS == 250u);
    assert(s32_converter_cmds(0, c) == S32_CONV_CMDS);
    for (unsigned i = 0; i < S32_CONV_CMDS; i++) {
        assert(c[i].dac == single[i][0]);
        assert(c[i].len == single[i][1]);
        assert(c[i].bytes[0] == single[i][2]);
        if (c[i].len == 3) assert(c[i].bytes[1] == single[i][3]);
        assert(c[i].bytes[c[i].len - 1] == single_tail[i]);
    }
    assert(s32_converter_cmds(1, c) == S32_CONV_CMDS);
    for (unsigned i = 0; i < S32_CONV_CMDS; i++) {
        assert(c[i].dac == single[i][0]);
        assert(c[i].len == single[i][1]);
        assert(c[i].bytes[0] == single[i][2]);
        assert(c[i].bytes[c[i].len - 1] == dual_tail[i]);
    }
}

int main(void)
{
    test_regs();
    test_frames();
    test_mac_led_preamp();
    test_leds();
    test_converter_plan();
    puts("PASS: S32 platform SPI/preamp/LED/MAC/converter checks");
    return 0;
}
