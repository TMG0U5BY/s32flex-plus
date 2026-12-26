/* Copyright (c) 2026 The RadioFoundry Authors (MIT)
 * Copyright (c) 2026 S32 AoIP port contributors (adaptation)
 * License: MIT for this file; see README.md.
 *
 * Polled CDC-ACM diagnostic console on the GD32F303 USBD core.
 * Adapted from RadioFoundry's stub/gd32f30x/gd32stub_usb.c (MIT):
 * polled status bits, CDC descriptors, control endpoint 0 and bulk OUT 0x01
 * / bulk IN 0x81. The S32 board pulls D+ up with PA10 (active high). */
#include "s32_board.h"
#include <stdint.h>

#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define W32(a, v) (*(volatile uint32_t *)(a) = (v))
#define W16(a, v) (*(volatile uint16_t *)(a) = (v))

#define USBD_BASE   0x40005C00u
#define USBD_PMA    0x40006000u
#define EPCS(i)     (USBD_BASE + 4u * (i))
#define USBD_CTL    (USBD_BASE + 0x40u)
#define USBD_INTF   (USBD_BASE + 0x44u)
#define USBD_DADDR  (USBD_BASE + 0x4Cu)
#define USBD_BADDR  (USBD_BASE + 0x50u)

#define CTL_SETRST  (1u << 0)
#define CTL_CLOSE   (1u << 1)
#define INTF_CTR    (1u << 15)
#define INTF_RST    (1u << 10)
#define INTF_EPNUM  0x0Fu
#define INTF_OTHERS 0x7B00u
#define DADDR_USBEN 0x80u

#define EP_CTR_RX   0x8000u
#define EP_DTOG_RX  0x4000u
#define EP_STAT_RX  0x3000u
#define EP_SETUP    0x0800u
#define EP_TYPE     0x0600u
#define EP_KIND     0x0100u
#define EP_CTR_TX   0x0080u
#define EP_DTOG_TX  0x0040u
#define EP_STAT_TX  0x0030u
#define EP_ADDR     0x000Fu
#define EP_RW       (EP_TYPE | EP_KIND | EP_ADDR)
#define TYPE_BULK   0x0000u
#define TYPE_CONTROL 0x0200u
#define TYPE_INTR   0x0600u
enum { ST_OFF = 0, ST_STALL = 1, ST_NAK = 2, ST_VALID = 3 };

#define EP0_SIZE    64u
#define DATA_SIZE   64u
#define NOTIFY_SIZE 8u
#define EP_DATA     1u
#define EP_NOTIFY   2u
#define PMA_SIZE    512u
#define RX_64       0x8400u

#define BTABLE     0x000u
#define BUF_EP0_RX 0x040u
#define BUF_EP0_TX 0x080u
#define BUF_DATA_RX 0x0C0u
#define BUF_DATA_TX 0x100u
#define BUF_NOTIFY_TX 0x140u

#define RX_RING 128u
#define TX_RING 512u

static const uint8_t dev_desc[18] = {
    18, 1, 0x00, 0x02,
    0xEF, 0x02, 0x01,
    EP0_SIZE,
    0x09, 0x12, 0x02, 0x00,       /* VID 0x1209, PID 0x0002 */
    0x00, 0x01,
    1, 2, 3, 1
};

#define CFG_LEN 75u
static const uint8_t cfg_desc[CFG_LEN] = {
    9, 2, CFG_LEN, 0, 2, 1, 0, 0xC0, 50,
    8, 11, 0, 2, 0x02, 0x02, 0x00, 0,
    9, 4, 0, 0, 1, 0x02, 0x02, 0x00, 4,
    5, 0x24, 0x00, 0x20, 0x01,
    5, 0x24, 0x01, 0x00, 1,
    4, 0x24, 0x02, 0x02,
    5, 0x24, 0x06, 0, 1,
    7, 5, 0x80 | EP_NOTIFY, 0x03, NOTIFY_SIZE, 0, 16,
    9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
    7, 5, EP_DATA, 0x02, DATA_SIZE, 0, 0,
    7, 5, 0x80 | EP_DATA, 0x02, DATA_SIZE, 0, 0
};

static const char *const strings[] = { 0, "s32-aoip", "S32 AoIP console", 0, "S32-AoIP-01" };
static int configured;
static uint8_t setup[8];
static const uint8_t *ep0_ptr;
static uint32_t ep0_left;
static int ep0_zlp_due, ep0_expect_out;
static uint8_t pending_addr, line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };
static uint8_t desc_buf[2 + 2 * 32];
static uint8_t rx_ring[RX_RING], tx_ring[TX_RING];
static volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;

static volatile uint16_t *pma(uint32_t off) { return (volatile uint16_t *)(uintptr_t)(USBD_PMA + 2u * off); }
static void pma_write(uint32_t off, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 2u)
        *pma(off + i) = (uint16_t)(src[i] | (i + 1u < n ? src[i + 1u] << 8 : 0));
}
static void pma_read(uint32_t off, uint8_t *dst, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 2u) {
        uint16_t v = *pma(off + i);
        dst[i] = (uint8_t)v;
        if (i + 1u < n) dst[i + 1u] = (uint8_t)(v >> 8);
    }
}
static volatile uint16_t *bt(unsigned ep, unsigned field) { return pma(BTABLE + 8u * ep + 2u * field); }
enum { BT_TX_ADDR = 0, BT_TX_COUNT = 1, BT_RX_ADDR = 2, BT_RX_COUNT = 3 };

static void set_tx(unsigned ep, unsigned st)
{
    uint32_t r = R32(EPCS(ep));
    W32(EPCS(ep), ((r & (EP_RW | EP_STAT_TX)) ^ (st << 4)) | EP_CTR_RX | EP_CTR_TX);
}
static void set_rx(unsigned ep, unsigned st)
{
    uint32_t r = R32(EPCS(ep));
    W32(EPCS(ep), ((r & (EP_RW | EP_STAT_RX)) ^ (st << 12)) | EP_CTR_RX | EP_CTR_TX);
}
static void clear_ctr_rx(unsigned ep) { W32(EPCS(ep), (R32(EPCS(ep)) & EP_RW) | EP_CTR_TX); }
static void clear_ctr_tx(unsigned ep) { W32(EPCS(ep), (R32(EPCS(ep)) & EP_RW) | EP_CTR_RX); }
static void ep_init(unsigned ep, uint32_t type_addr, unsigned rx, unsigned tx)
{
    uint32_t r = R32(EPCS(ep));
    uint32_t want = ((uint32_t)rx << 12) | ((uint32_t)tx << 4);
    W32(EPCS(ep), type_addr | ((r & (EP_DTOG_RX | EP_STAT_RX | EP_DTOG_TX | EP_STAT_TX)) ^ want));
}

static void ep0_tx_next(void)
{
    uint32_t n = ep0_left < EP0_SIZE ? ep0_left : EP0_SIZE;
    if (n > 0) pma_write(BUF_EP0_TX, ep0_ptr, n);
    *bt(0, BT_TX_COUNT) = (uint16_t)n;
    ep0_ptr += n;
    ep0_left -= n;
    if (n < EP0_SIZE) ep0_zlp_due = 0;
    set_tx(0, ST_VALID);
    set_rx(0, ST_VALID);
}
static void ep0_send(const uint8_t *data, uint32_t len, uint16_t wlength)
{
    if (len > wlength) len = wlength;
    ep0_ptr = data; ep0_left = len;
    ep0_zlp_due = len < wlength && len != 0 && (len % EP0_SIZE) == 0;
    ep0_tx_next();
}
static void ep0_zlp(void) { ep0_ptr = 0; ep0_left = 0; ep0_zlp_due = 0; ep0_tx_next(); }
static void ep0_stall(void) { ep0_left = 0; ep0_zlp_due = 0; set_tx(0, ST_STALL); set_rx(0, ST_STALL); }

static uint32_t string_desc(uint8_t index)
{
    if (index == 0) { desc_buf[0] = 4; desc_buf[1] = 3; desc_buf[2] = 0x09; desc_buf[3] = 0x04; return 4; }
    const char *s = index < sizeof strings / sizeof strings[0] ? strings[index] : 0;
    if (!s) return 0;
    uint32_t n = 0;
    while (s[n] && n < 32u) { desc_buf[2 + 2 * n] = (uint8_t)s[n]; desc_buf[3 + 2 * n] = 0; n++; }
    desc_buf[0] = (uint8_t)(2 + 2 * n); desc_buf[1] = 3;
    return 2 + 2 * n;
}

static void endpoints_off(void)
{
    ep_init(EP_DATA, TYPE_BULK | EP_DATA, ST_OFF, ST_OFF);
    ep_init(EP_NOTIFY, TYPE_INTR | EP_NOTIFY, ST_OFF, ST_OFF);
    configured = 0;
}
static void endpoints_on(void)
{
    *bt(EP_DATA, BT_RX_COUNT) = RX_64;
    *bt(EP_DATA, BT_TX_COUNT) = 0;
    ep_init(EP_DATA, TYPE_BULK | EP_DATA, ST_VALID, ST_NAK);
    ep_init(EP_NOTIFY, TYPE_INTR | EP_NOTIFY, ST_OFF, ST_NAK);
    configured = 1;
}

static void handle_setup(void)
{
    uint8_t type = setup[0], req = setup[1];
    uint16_t value = (uint16_t)(setup[2] | setup[3] << 8);
    uint16_t length = (uint16_t)(setup[6] | setup[7] << 8);
    static uint8_t small[2];
    ep0_expect_out = 0;
    if ((type & 0x60u) == 0x20u) {
        switch (req) {
        case 0x20: ep0_expect_out = 1; set_rx(0, ST_VALID); return;      /* SET_LINE_CODING */
        case 0x21: ep0_send(line_coding, sizeof line_coding, length); return;
        case 0x22: case 0x23: ep0_zlp(); return;
        default: ep0_stall(); return;
        }
    }
    if ((type & 0x60u) != 0) { ep0_stall(); return; }
    switch (req) {
    case 0x00: small[0] = (type & 0x1Fu) == 0 ? 1 : 0; small[1] = 0; ep0_send(small, 2, length); break;
    case 0x01: case 0x03: ep0_zlp(); break;
    case 0x05: pending_addr = (uint8_t)(value & 0x7Fu); ep0_zlp(); break;
    case 0x06: {
        uint8_t dtype = (uint8_t)(value >> 8);
        if (dtype == 1u) ep0_send(dev_desc, sizeof dev_desc, length);
        else if (dtype == 2u) ep0_send(cfg_desc, sizeof cfg_desc, length);
        else if (dtype == 3u) {
            uint32_t n = string_desc((uint8_t)value);
            if (!n) ep0_stall(); else ep0_send(desc_buf, n, length);
        } else ep0_stall();
        break;
    }
    case 0x08: small[0] = configured ? 1 : 0; ep0_send(small, 1, length); break;
    case 0x09: if (value == 1u) endpoints_on(); else endpoints_off(); ep0_zlp(); break;
    case 0x0A: small[0] = 0; ep0_send(small, 1, length); break;
    case 0x0B: ep0_zlp(); break;
    default: ep0_stall(); break;
    }
}

static void ep0_event(void)
{
    uint32_t r = R32(EPCS(0));
    if (r & EP_CTR_TX) {
        clear_ctr_tx(0);
        if (pending_addr) { W32(USBD_DADDR, DADDR_USBEN | pending_addr); pending_addr = 0; }
        if (ep0_left || ep0_zlp_due) ep0_tx_next();
    }
    if (r & EP_CTR_RX) {
        uint32_t n = *bt(0, BT_RX_COUNT) & 0x3FFu;
        if (r & EP_SETUP) {
            pma_read(BUF_EP0_RX, setup, 8);
            clear_ctr_rx(0);
            handle_setup();
            return;
        }
        if (ep0_expect_out) {
            if (n >= sizeof line_coding) pma_read(BUF_EP0_RX, line_coding, sizeof line_coding);
            ep0_expect_out = 0; clear_ctr_rx(0); ep0_zlp(); return;
        }
        clear_ctr_rx(0);
        set_rx(0, ST_VALID);
    }
}

static void out_event(void)
{
    uint32_t n = *bt(EP_DATA, BT_RX_COUNT) & 0x3FFu;
    uint8_t tmp[DATA_SIZE];
    if (n > sizeof tmp) n = sizeof tmp;
    pma_read(BUF_DATA_RX, tmp, n);
    clear_ctr_rx(EP_DATA);
    for (uint32_t i = 0; i < n; i++) {
        uint16_t next = (uint16_t)((rx_head + 1u) % RX_RING);
        if (next != rx_tail) { rx_ring[rx_head] = tmp[i]; rx_head = next; }
    }
    set_rx(EP_DATA, ST_VALID);
}

static void bus_reset(void)
{
    *bt(0, BT_RX_ADDR) = BUF_EP0_RX;
    *bt(0, BT_RX_COUNT) = RX_64;
    *bt(0, BT_TX_ADDR) = BUF_EP0_TX;
    *bt(0, BT_TX_COUNT) = 0;
    *bt(EP_DATA, BT_RX_ADDR) = BUF_DATA_RX;
    *bt(EP_DATA, BT_TX_ADDR) = BUF_DATA_TX;
    *bt(EP_NOTIFY, BT_TX_ADDR) = BUF_NOTIFY_TX;
    *bt(EP_NOTIFY, BT_TX_COUNT) = 0;
    ep_init(0, TYPE_CONTROL, ST_VALID, ST_NAK);
    for (unsigned ep = 1; ep < 8u; ep++) ep_init(ep, ep, ST_OFF, ST_OFF);
    configured = 0; ep0_left = 0; ep0_zlp_due = 0; ep0_expect_out = 0; pending_addr = 0;
    W32(USBD_DADDR, DADDR_USBEN);
}

static void usb_poll(void)
{
    uint32_t f = R32(USBD_INTF);
    if (f & INTF_RST) { W32(USBD_INTF, (uint16_t)~INTF_RST); bus_reset(); }
    if (f & INTF_OTHERS) W32(USBD_INTF, (uint16_t)~(f & INTF_OTHERS));
    for (unsigned k = 0; k < 16u && (R32(USBD_INTF) & INTF_CTR); k++) {
        unsigned ep = R32(USBD_INTF) & INTF_EPNUM;
        uint32_t r = R32(EPCS(ep));
        if (ep == 0) { ep0_event(); continue; }
        if (ep == EP_DATA && (r & EP_CTR_RX)) { out_event(); r = R32(EPCS(ep)); }
        if (ep == EP_DATA && (r & EP_CTR_TX)) { clear_ctr_tx(EP_DATA); r = R32(EPCS(ep)); }
        if (r & (EP_CTR_RX | EP_CTR_TX)) W32(EPCS(ep), r & EP_RW);
    }
    if (configured && tx_head != tx_tail && (R32(EPCS(EP_DATA)) & EP_STAT_TX) == (ST_NAK << 4)) {
        uint8_t tmp[DATA_SIZE];
        uint32_t n = 0;
        while (n < DATA_SIZE && tx_tail != tx_head) { tmp[n++] = tx_ring[tx_tail]; tx_tail = (uint16_t)((tx_tail + 1u) % TX_RING); }
        pma_write(BUF_DATA_TX, tmp, n);
        *bt(EP_DATA, BT_TX_COUNT) = (uint16_t)n;
        set_tx(EP_DATA, ST_VALID);
    }
}

void s32_usb_init(void)
{
    /* Drop the external D+ pull-up (PA10 active high) while the core resets. */
    R32(0x4001080Cu) &= ~(1u << 10);           /* GPIOA ODR */
    s32_board_delay_ms(10);
    W32(USBD_CTL, CTL_SETRST);
    s32_board_delay_ms(1);
    W32(USBD_CTL, 0);
    W32(USBD_BADDR, BTABLE);
    W32(USBD_INTF, 0);
    bus_reset();
    W32(USBD_DADDR, 0);
    R32(0x4001080Cu) |= (1u << 10);            /* release D+ */
}

void s32_usb_poll(void) { usb_poll(); }
void s32_usb_isr(void) { usb_poll(); }

void s32_usb_putc(uint8_t c)
{
    uint16_t next = (uint16_t)((tx_head + 1u) % TX_RING);
    if (next != tx_tail) { tx_ring[tx_head] = c; tx_head = next; }
    usb_poll();
}

int s32_usb_getc(void)
{
    usb_poll();
    if (rx_tail == rx_head) return -1;
    uint8_t c = rx_ring[rx_tail];
    rx_tail = (uint16_t)((rx_tail + 1u) % RX_RING);
    return c;
}

int s32_usb_connected(void) { return configured; }
