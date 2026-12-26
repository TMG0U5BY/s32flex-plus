/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
 * S32 GD32F303 port: S32 AoIP port contributors
 *
 * Firmware of the S32 on an audio network of the PTPv1 kind: start-up, the
 * main loop, and everything that touches the FPGA registers over SPI.
 * A single loop, without interrupts (except SysTick and the optional USB
 * poll). The transmitter has one place and nobody waits for it: a turn of
 * the network work happens only when it is free, handles one received frame
 * or one periodic job, and sends one frame at most.
 *
 * Audio runs only while the clock is locked: apply_clock() is the one place
 * that opens it, and it closes with the lock, or when the sample rate changes
 * (change_rate()). The S32 preamps are driven directly over the GD32 auxiliary
 * serial bus; 48 V is off after every start. The SD16 OUT switch is removed:
 * power-up is always DHCP / 48 kHz. */
#include "address.h"
#include "arc.h"
#include "clock.h"
#include "device.h"
#include "hal.h"
#include "igmp.h"
#include "info.h"
#include "led.h"
#include "mdns.h"
#include "mode.h"
#include "net.h"
#include "outputs.h"
#include "peaks.h"
#include "rx.h"
#include "rxphase.h"
#include "s32_board.h"
#include "s32_conv.h"
#include "s32_preamp.h"
#include "settle.h"
#include "sg.h"
#include "sg_gain.h"
#include "sg_mute.h"
#include "txflow.h"
#include "util.h"
#include "web_state.h"

#define PORT_A      0                    /* the port in use, for rxphase.c: this firmware never changes to port B */

/* ---- hardware access of the other modules */
void con_putc(char c) { s32_console_putc(c); }
void aud_write(unsigned n, uint32_t v) { s32_reg_write(AUD(n), v); }
uint32_t aud_read(unsigned n) { return s32_reg_read(AUD(n)); }
uint32_t page_beside(unsigned i) { (void)i; return 0; }

/* Peak banks: AUD_PEAK_SEL bit 1 selects bank 1. Bank 0 has meter 0..23 (inputs 1..24) at AUD(8..31);
 * bank 1 has meter 24..47 (inputs 25..32, outputs 1..16) at AUD(8..31). */
static unsigned peak_bank;
static void peak_select(unsigned bank)
{
    if (peak_bank != bank) {
        s32_reg_write(AUD(AUD_PEAK_SEL), bank << 1);
        peak_bank = bank;
    }
}

uint32_t peaks_take(unsigned ch)
{
    if (ch < TX_CHANNELS) {
        if (ch < 24) { peak_select(0); return s32_reg_read(AUD(8 + ch)) & 0xffffff; }
        peak_select(1);
        return s32_reg_read(AUD(8 + ch - 24)) & 0xffffff;
    }
    unsigned out = ch - TX_CHANNELS;
    if (out < RX_CHANNELS) {
        peak_select(1);
        return s32_reg_read(AUD(16 + out)) & 0xffffff;
    }
    return 0;
}

static struct rxphase phase;             /* sampling instant of the reception, see slow_tick() */
void web_hw(uint32_t w[WEB_HW])
{
    w[HW_PRE] = s32_reg_read(R_PRE); w[HW_PLL] = s32_reg_read(R_PLL);
    w[HW_CONTROL] = s32_reg_read(R_COUNTERS); w[HW_CHECK] = s32_reg_read(R_RXCHECK);
    w[HW_PHASE] = s32_reg_read(R_RXPHASE) | (uint32_t)phase.changes << 8;
    w[HW_CELL] = outputs_seen(); w[HW_ADC] = s32_reg_read(R_ADCLINK); w[HW_PORTS] = s32_reg_read(R_STATUS);
}

void sg_level(unsigned ch, unsigned level)
{
    if (ch >= SG_NPRE) outputs_level(ch - SG_NPRE, level);
    else aud_write(AUD_LEVEL, ch << 16 | level);
}

static uint8_t sends;                    /* frames handed to the transmitter, wraps: net_job() sees by it whether a job has sent */
static uint8_t tx_frame[FRAME_MAX + 4];
void net_send(const uint32_t *head, unsigned n, const uint32_t *rest, unsigned len)
{
    for (unsigned i = 0; 4 * i < len; i++) {
        uint32_t w = i < n ? head[i] : rest[i - n];
        put32(tx_frame + 4 * i, w);
    }
    s32_frame_write(tx_frame, len);
    s32_reg_write(R_TX, len);
    sends++;
}

/* ---- preamps: direct S32 shift chains, no SD16 mailbox */
static uint8_t pre_dirty;
void sg_preamp_changed(void) { pre_dirty = 1; }
int sg_preamp_taken(void) { return !pre_dirty; }

/* The S32 shift chain takes the relay step and 48 V at once. The SG message
 * state is advanced too, so sg_mute.c knows that the hardware has taken it. */
static void preamp_send(void)
{
    uint32_t w[15];
    uint8_t settings[SG_NPRE];
    if (!pre_dirty) return;
    sg_preamp_msg(w);
    sg_preamp_msg(w);
    for (unsigned ch = 0; ch < SG_NPRE; ch++) {
        unsigned step = sg_gain_relay(ch);
        settings[ch] = (uint8_t)((step < S32_PREAMP_STEPS ? step : 0) |
                                 ((sg_phantom() >> ch & 1) ? S32_PREAMP_PHANTOM : 0));
    }
    s32_board_preamp_write(settings);
    pre_dirty = 0;
}

/* ---- clock and audio */
static void apply_clock(void)
{
    static uint8_t runs, steps;
    s32_reg_write(R_TRIM, (uint32_t)clk.trim);
    if (runs && (!clk.locked || clk.steps != steps)) { aud_write(AUD_CTL, 0); settle_again(); runs = 0; }
    if (runs || !clk.locked) return;
    steps = clk.steps;
    aud_write(AUD_OFF, clk.off);
    aud_write(AUD_SEC_POS, clk.sec_pos);
    aud_write(AUD_SEC, clk.sec);
    aud_write(AUD_CTL, AUD_RECEIVE | AUD_SEND);
    runs = 1;
}

/* What has come may be heard: the outputs open 3 s after the first flow runs
 * without a fault under a locked clock, and again after every change of the
 * clock or 0.5 s without any packet. */
static int heard(uint32_t ms)
{
    struct settle_in in = { (uint16_t)(aud_read(AUD_CTL) >> 16), (uint16_t)aud_read(AUD_OFF),
                            (uint16_t)aud_read(AUD_LATENCY), clk.locked };
    return settle_step(&in, ms);
}

/* ---- sample rate */
/* The rate of the sample clock, then what follows from it. Only while the
 * outputs are muted and the audio is closed. S32 R_CLKCTL also releases the
 * converters and the PHY; the gateware keeps them safe until its PLL locks.
 * During start-up the converter release and the PHY release are staged:
 * net_start() must write the MAC first, and the PHY must wait for the
 * converter configuration. */
static void set_rate_ctl(const rate_t *r, int release_phy)
{
    s32_reg_write(R_ST, r->hz);
    s32_reg_write(R_CLKCTL, S32_CLK_WCLK | S32_CLK_CONV |
                  (release_phy ? S32_CLK_PHY : 0) | (r->dbl ? S32_CLK_DBL : 0));
    aud_write(AUD_AES_RATE, (uint32_t)(r - rates));
}

/* Poll USB while waiting at start-up so the host can enumerate the CDC console. */
static void startup_delay_ms(uint32_t ms)
{
    uint32_t start = s32_millis();
    while ((uint32_t)(s32_millis() - start) < ms) s32_usb_poll();
}

/* The converters measure their clocks when released, so they are set up again
 * after the new rate has been running for a short time. Outputs stay muted
 * and the settlement timer waits for them. */
static uint8_t conv_pending, conv_stage, conv_dbl;
static uint32_t conv_at;
/* Hold the converters in reset while the CS2000 retunes, then release the
 * reset with the new clock running, and write the configuration 250 ms later. */
static void converters_soon(int dbl, uint32_t ms)
{
    conv_pending = 1;
    conv_stage = 0;
    conv_dbl = (uint8_t)dbl;
    conv_at = ms + S32_CONV_RESET_HOLD_MS;
}

/* All flows end and are asked for again, and everybody hears where we are and at what rate. */
static void begin_again(void) { txflow_reset(); rx_reset(); mdns_announce(); }

/* The order is that of docs/interfaces.md, section 6. */
static void change_rate(uint32_t ms)
{
    const rate_t *to = dev.next_rate;
    dev.next_rate = 0;
    if (to == dev.rate) return;
    outputs_pause(1);
    aud_write(AUD_CTL, 0);
    uint32_t st = s32_reg_read(R_ST);
    /* Hold the converters in hardware reset across the clock change: the
     * CS5368 detects its speed when reset rises and the DACs reload their
     * registers. Keep the PHY released while S32_CLK_CONV stays low. */
    s32_reg_write(R_CLKCTL, S32_CLK_WCLK | S32_CLK_PHY |
                  (dev.rate->dbl ? S32_CLK_DBL : 0));
    startup_delay_ms(20);
    s32_reg_write(R_ST, to->hz);
    s32_reg_write(R_CLKCTL, S32_CLK_WCLK | S32_CLK_PHY |
                  (to->dbl ? S32_CLK_DBL : 0));
    aud_write(AUD_AES_RATE, (uint32_t)(to - rates));
    clock_rate(to, st, ms);
    converters_soon(to->dbl, ms);
    if (to->dbl && dev.latency_ns > LATENCY_MOST_DBL) dev.latency_ns = LATENCY_MOST_DBL;
    begin_again();
    info_changed(0x80); info_changed(0x20); info_changed(0x0102);
}

/* ---- network */
static uint8_t leaving;                  /* a frame whose departure the clock wants to know is in the transmitter */

static void net_received(uint32_t rx, uint32_t ms)
{
    static uint8_t rx_frame[FRAME_MAX + 4];
    unsigned len = rx & 0x7ff;
    s32_frame_read(rx_frame, len);
    uint64_t pos = hal_pos(s32_reg_read(R_RX_TS), s32_reg_read(R_RX_CYC), dev.rate->cycle)
                   - (uint32_t)rate_scaled(POS_RX_LATE);
    if (!udp_frame(rx_frame, len, pos, ms)) { address_heard(rx_frame, len); net_frame(rx_frame, len, ms); }
    s32_reg_write(R_RX, 0);
}

/* The periodic jobs: one frame a turn at most. */
static void net_job(uint32_t ms, int link)
{
    static uint8_t job;
    uint8_t before = sends;
    address_tick(ms, link);
    for (unsigned tried = 0; net.ip && sends == before && tried < 5; tried++) {
        switch (job = (uint8_t)(job == 4 ? 0 : job + 1)) {
        case 0: igmp_tick(ms); break;
        case 1: mdns_tick(ms); break;
        case 2: info_tick(ms); break;
        case 3: txflow_tick(ms); break;
        default: rx_tick(ms); break;
        }
    }
}

static void net_turn(uint32_t ms, int link)
{
    static uint8_t frame_was_last;
    static uint32_t ip;
    if (s32_reg_read(R_TX) & 1) return;
    if (leaving) {
        clock_departed(hal_pos(s32_reg_read(R_TX_TS), s32_reg_read(R_TX_CYC), dev.rate->cycle)
                       + (uint32_t)rate_scaled(POS_TX_EARLY), ms);
        leaving = 0;
    }
    if (dev.next_rate) change_rate(ms);
    if (ip != net.ip) {
        if (!ip || !net.ip) clock_net(net.ip != 0, ms);
        ip = net.ip;
        begin_again(); igmp_restart();
        igmp_want(IGMP_CLOCK, GROUP_PTP);
    }
    uint32_t rx = s32_reg_read(R_RX);
    if (rx >> 31 && !frame_was_last) { frame_was_last = 1; net_received(rx, ms); return; }
    frame_was_last = 0;
    int sent = ip ? clock_tick(ms, s32_reg_read(R_ST)) : 0;
    leaving = sent == 2;
    if (!sent) net_job(ms, link);
}

/* ---- start-up and slow work */
static int mode = MODE_NORMAL;

static void net_start(void)
{
    uint8_t mac[6];
    s32_board_uid_mac(mac);
    /* Gains and 48 V: locked until PRE_KEY; released here and nowhere else. */
    s32_reg_write(R_PRE, PRE_KEY);
    s32_reg_write(R_MAC_LO, get32(mac));
    s32_reg_write(R_MAC_HI, get16(mac + 4));
    device_init(mac, OUT_1_8);           /* fixed default: DHCP, 48 kHz */
    address_default();
    if (dev.rate->dbl) outputs_pause(1); /* rate/clock release is staged in main() */
    net_init(&dev, (uint32_t *)(void *)(udp_data() - 42), s32_board_uid_word(0));
    con_puts(dev.name); con_putc('\n');
}

static void slow_tick(uint32_t ms, uint32_t links)
{
    static uint32_t next;
    if ((int32_t)(ms - next) < 0) return;
    next = ms + 50;
    uint32_t check = s32_reg_read(R_RXCHECK), good = s32_reg_read(R_COUNTERS) & 0xffffu;
    unsigned now = s32_reg_read(R_RXPHASE);
    unsigned other = rxphase_step(&phase, PORT_A, links & 1, check, now, ms);
    if (other != now) s32_reg_write(R_RXPHASE, other);
    static uint32_t last_check, last_good, activity_until;
    unsigned starts = check >> 24;
    if (starts != last_check || good != last_good) {
        last_check = starts; last_good = good; activity_until = ms + 100;
    }
    int identify = dev.identify_until && (int32_t)(dev.identify_until - ms) > 0;
    led_in_t in = { mode, links & 3, identify, clk.locked, (int32_t)(activity_until - ms) > 0 };
    uint32_t led = led_reg(&in, ms);
    s32_reg_write(R_LED, led);
    if (identify) s32_board_leds_mask(0x0Fu);       /* remote identify: all four LEDs */
    else s32_board_leds_reg((uint8_t)led);
    s32_reg_write(R_DBG(0), 0x44410000u | (ms >> 8 & 0xffff));
    s32_reg_write(R_DBG(1), (uint32_t)mode | (links & 3) << 4 | (uint32_t)clk.role << 8 | (uint32_t)clk.locked << 12);
    s32_reg_write(R_DBG(2), (uint32_t)clk.err);
    s32_reg_write(R_DBG(3), net.ip);
}

static void console_poll(void)
{
    int c = s32_console_getc();
    if (c == 'd') {
        con_puts("aoip2 clkctl="); con_hex(s32_reg_read(R_CLKCTL), 4);
        con_puts(" pre="); con_hex(s32_reg_read(R_PRE), 4);
        con_puts(" status="); con_hex(s32_reg_read(R_STATUS), 8);
        con_puts(" st="); con_hex(s32_reg_read(R_ST), 8);
        con_puts(" pll="); con_hex(s32_reg_read(R_PLL), 8);
        con_puts(" rate="); con_hex(s32_reg_read(R_RATE), 8);
        con_puts(" mac="); con_hex(s32_reg_read(R_MAC_LO), 8);
        con_puts(":"); con_hex(s32_reg_read(R_MAC_HI), 4);
        con_puts(" trim="); con_hex(s32_reg_read(R_TRIM), 8);
        con_puts(" rxph="); con_hex(s32_reg_read(R_RXPHASE), 4);
        con_puts(" led="); con_hex(s32_reg_read(R_LED), 4);
        con_puts(" ms="); con_hex(s32_reg_read(R_MS), 8);
        con_putc('\n');
        return;
    }
    if (c != 's') return;
    uint32_t links = s32_reg_read(R_STATUS);
    con_puts("aoip link="); con_hex(links & 1, 1);
    con_puts(" locked="); con_hex(clk.locked, 1);
    con_puts(" mode="); con_hex((uint32_t)mode, 2);
    con_puts(" ip="); con_hex(net.ip, 8);
    con_puts(" rx="); con_hex(s32_reg_read(R_COUNTERS) & 0xffff, 4);
    con_puts(" lost="); con_hex(s32_reg_read(R_COUNTERS) >> 16, 4);
    con_putc('\n');
}

int main(void)
{
    s32_board_init();
    s32_board_systick_init();
    s32_usb_init();
    while (!s32_board_fpga_load()) {
        con_puts("FPGA load failed\n");
        startup_delay_ms(1000);
    }
    outputs_pause(1);
    aud_write(AUD_CTL, 0);
    pre_dirty = 1;                       /* default 0 dB (1-16) and -3 dB safe step 0 (17-32), 48 V off, whatever was left */
    for (unsigned ch = 0; ch < SG_NPRE + SG_NOUT; ch++) sg_level(ch, SG_LEVEL_0DB);
    s32_board_outputs_mute(1);
    startup_delay_ms(250);               /* let the FPGA PLL and CS2000 settle; converters stay in reset */
    net_start();                         /* write R_PRE and MAC before releasing the PHY */
    /* CS5368 selects SPI mode only after RST rises, and PCM1690 clears its
     * registers on reset. Release the converters first, as the stock sequence
     * does, then configure them while the outputs stay muted. */
    set_rate_ctl(dev.rate, 0);           /* release converters, keep PHY in reset */
    startup_delay_ms(250);
    s32_board_converters_init(dev.rate->dbl);
    set_rate_ctl(dev.rate, 1);           /* release PHY only after MAC and converter setup */
    for (;;) {
        uint32_t ms = s32_millis(), links = s32_reg_read(R_STATUS);
        net_turn(ms, address_link(links & 1, ms));
        if (conv_pending && (int32_t)(ms - conv_at) >= 0) {
            if (!conv_stage) {
                s32_reg_write(R_CLKCTL, S32_CLK_WCLK | S32_CLK_CONV | S32_CLK_PHY |
                              (conv_dbl ? S32_CLK_DBL : 0));
                conv_stage = 1;
                conv_at = ms + S32_CONV_CONFIG_DELAY_MS;
            } else {
                conv_pending = 0;
                conv_stage = 0;
                s32_board_converters_init(conv_dbl);
            }
        }
        apply_clock();
        int settled = heard(ms);
        outputs_tick(ms, settled);
        s32_board_outputs_mute(!(settled && clk.locked));
        sg_mute_tick(ms);
        sg_gain_tick(ms);
        preamp_send();
        slow_tick(ms, links);
        static uint8_t regs_ok, regs_fails;
        static uint32_t regs_next;
        if (!regs_ok && (int32_t)(ms - regs_next) >= 0) {
            regs_next = ms + 100;
            uint8_t mac[6];
            s32_board_uid_mac(mac);
            uint32_t mlo = get32(mac), mhi = get16(mac + 4);
            uint32_t ctl = S32_CLK_WCLK | S32_CLK_CONV | (dev.rate->dbl ? S32_CLK_DBL : 0);
            s32_reg_write(R_PRE, PRE_KEY);
            s32_reg_write(R_MAC_LO, mlo);
            s32_reg_write(R_MAC_HI, mhi);
            if ((s32_reg_read(R_PRE) & 1) && s32_reg_read(R_MAC_LO) == mlo &&
                s32_reg_read(R_MAC_HI) == mhi) {
                s32_reg_write(R_ST, dev.rate->hz);
                s32_reg_write(R_CLKCTL, ctl);
                aud_write(AUD_AES_RATE, (uint32_t)(dev.rate - rates));
                startup_delay_ms(250);
                s32_board_converters_init(dev.rate->dbl);
                s32_reg_write(R_ST, dev.rate->hz);
                s32_reg_write(R_CLKCTL, ctl | S32_CLK_PHY);
                aud_write(AUD_AES_RATE, (uint32_t)(dev.rate - rates));
                if (s32_reg_read(R_RATE) == dev.rate->hz &&
                    (s32_reg_read(R_CLKCTL) & 0x1f) == (ctl | S32_CLK_PHY) &&
                    (s32_reg_read(R_PRE) & 1) && s32_reg_read(R_MAC_LO) == mlo &&
                    s32_reg_read(R_MAC_HI) == mhi) {
                    regs_ok = 1;
                    con_puts("aoip regs ok\n");
                }
            }
            if (!regs_ok && ++regs_fails >= 10) {
                regs_fails = 0;
                con_puts("aoip regs fail\n");
            }
        }
        console_poll();
    }
}
