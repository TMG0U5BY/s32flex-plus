/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Firmware of the SD16 on an audio network of the PTPv1 kind: start-up, the main loop, and everything that touches the hardware
 * but the converters (outputs.c). A single loop, without interrupts.
 *
 * The transmitter has one place and nobody waits for it: a turn of the network work happens only when it is free, handles one
 * received frame or one periodic job, and sends one frame at most.
 *
 * Audio runs only while the clock is locked: apply_clock() is the one place that opens it, and it closes with the lock, or when the sample
 * rate changes (change_rate()). The preamps stay locked until the OUT switch has been read (mode.c), and 48 V is off after every start.
 *
 * The switch is read once, at power-up, and chooses the defaults of address and sample rate (device.h). */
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
#include "settle.h"
#include "sg_gain.h"
#include "sg_mute.h"
#include "txflow.h"
#include "util.h"
#include "web_state.h"

#define MODE_BYTE   0x3d                 /* third byte of our address: another unit than the SoundGrid firmware of the same box */
#define PORT_A      0                    /* the port in use, for rxphase.c: this firmware never changes to port B */

/* ---- hardware access of the other modules */
void con_putc(char c) { R_CONSOLE = (uint8_t)c; }
void aud_write(unsigned n, uint32_t v) { AUD(n) = v; }
uint32_t aud_read(unsigned n) { return AUD(n); }
/* Outputs 9 to 12 share the addresses of 1 to 4: AUD_PEAK_SEL chooses. */
uint32_t peaks_take(unsigned ch)
{
    if (ch < SG_NPRE + SG_NXLR) return AUD(ch < 8 ? 16 + ch : ch < 16 ? ch : ch + 8) & 0xffffff;
    AUD(AUD_PEAK_SEL) = 1;
    uint32_t v = AUD(ch) & 0xffffff;
    AUD(AUD_PEAK_SEL) = 0;
    return v;
}

static struct rxphase phase;             /* sampling instant of the reception, see slow_tick() */
void web_hw(uint32_t w[WEB_HW])
{
    w[HW_PRE] = R_PRE; w[HW_PLL] = R_PLL; w[HW_CONTROL] = R_COUNTERS; w[HW_CHECK] = steady(&R_RXCHECK);
    w[HW_PHASE] = R_RXPHASE | (uint32_t)phase.changes << 8;
    w[HW_CELL] = outputs_seen(); w[HW_ADC] = R_ADCLINK; w[HW_PORTS] = R_STATUS;
}

void sg_level(unsigned ch, unsigned level)
{
    if (ch >= SG_NPRE) outputs_level(ch - SG_NPRE, level);
    else AUD(AUD_LEVEL) = ch << 16 | level;
}

static uint8_t sends;                    /* frames handed to the transmitter, wraps: net_job() sees by it whether a job has sent */
void net_send(const uint32_t *head, unsigned n, const uint32_t *rest, unsigned len)
{
    for (unsigned i = 0; 4 * i < len; i++) TX_FRAME[i] = i < n ? head[i] : rest[i - n];
    R_TX = len;
    sends++;
}

/* ---- preamps */
static uint8_t pre_dirty;
void sg_preamp_changed(void) { pre_dirty = 1; }
int sg_preamp_taken(void) { return !pre_dirty && !(R_MB_CTL & 1); }

/* The message goes into the mailbox of the original controller as soon as it is free. */
static void preamp_send(void)
{
    uint32_t w[15];
    if (!pre_dirty || (R_MB_CTL & 1)) return;
    sg_preamp_msg(w);
    for (unsigned i = 0; i < 15; i++) MB_WORD(i) = w[i];
    R_MB_CTL = 1;
    pre_dirty = 0;
}

/* ---- clock and audio */
static void apply_clock(void)
{
    static uint8_t runs, steps;
    R_TRIM = (uint32_t)clk.trim;
    if (runs && (!clk.locked || clk.steps != steps)) { AUD(AUD_CTL) = 0; settle_again(); runs = 0; }
    if (runs || !clk.locked) return;
    steps = clk.steps;
    AUD(AUD_OFF) = clk.off;
    AUD(AUD_SEC_POS) = clk.sec_pos;
    AUD(AUD_SEC) = clk.sec;
    AUD(AUD_CTL) = AUD_RECEIVE | AUD_SEND;
    runs = 1;
}

/* What has come may be heard: settle.c of the sd16 target judges it from the counts of the audio block, which stand still while the
 * audio is closed. So the outputs open 3 s after the first flow runs without a fault under a locked clock, and again after every
 * change of the clock or 0.5 s without any packet; a flow that is added while another one plays does not wait. */
static int heard(uint32_t ms)
{
    struct settle_in in = { (uint16_t)(AUD(AUD_CTL) >> 16), (uint16_t)AUD(AUD_OFF), (uint16_t)AUD(AUD_LATENCY), clk.locked };
    return settle_step(&in, ms);
}

/* ---- sample rate */
/* The rate of the sample clock, then what follows from it. Only while the outputs are muted and the audio is closed. */
static void set_rate(const rate_t *r)
{
    R_ST = r->hz;
    R_CLKCTL = r->dbl ? 1 | 4 : 1;
    AUD(AUD_AES_RATE) = (uint32_t)(r - rates);
}

/* All flows end and are asked for again, and everybody hears where we are and at what rate. */
static void begin_again(void) { txflow_reset(); rx_reset(); mdns_announce(); }

/* The order is that of docs/interfaces.md, section 6. The digital outputs have no other mute than their level, so that is down before
 * anything of the clocks moves. Gain, 48 V and the messages to the preamps are not touched. Sound comes back by itself: apply_clock(), the
 * pause of outputs.c, then settle.c. */
static void change_rate(uint32_t ms)
{
    const rate_t *to = dev.next_rate;
    dev.next_rate = 0;
    if (to == dev.rate) return;
    outputs_pause(1);                    /* first: its ramp ends in time, that of the switch would not (docs/interfaces.md) */
    AUD(AUD_CTL) = 0;
    uint32_t st = R_ST;
    set_rate(to);
    clock_rate(to, st, ms);              /* sets dev.rate */
    if (to->dbl && dev.latency_ns > LATENCY_MOST_DBL) dev.latency_ns = LATENCY_MOST_DBL;
    begin_again();
    info_changed(0x80); info_changed(0x20); info_changed(0x0102);
}

/* ---- network */
static uint8_t leaving;                  /* a frame whose departure the clock wants to know is in the transmitter */

static void net_received(uint32_t rx, uint32_t ms)
{
    const uint8_t *f = (const uint8_t *)(uintptr_t)RX_FRAME;   /* read where it lies, until R_RX is written */
    unsigned len = rx & 0x7ff;
    if (!udp_frame(f, len, hal_pos(R_RX_TS, R_RX_CYC, dev.rate->cycle) - (uint32_t)rate_scaled(POS_RX_LATE), ms)) { address_heard(f, len); net_frame(f, len, ms); }
    __asm__ volatile ("" ::: "memory");
    R_RX = 0;
}

/* The periodic jobs: one frame a turn at most. The address and the web first, on every turn as in the sd16 target: an answer of the
 * web goes out segment by segment, each on a turn of its own. Then the others in turns, until one of them has sent: most of the
 * time most have nothing to do, and a turn given to such a one made a segment or a search wait for ten of them (seen in
 * sim/test_system.py). */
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
    if (R_TX & 1) return;
    if (leaving) { clock_departed(hal_pos(R_TX_TS, R_TX_CYC, dev.rate->cycle) + (uint32_t)rate_scaled(POS_TX_EARLY), ms); leaving = 0; }
    if (dev.next_rate) change_rate(ms);  /* here nothing waits in the transmitter, and no departure is missing */
    if (ip != net.ip) {                  /* also when the cable was out: net_dhcp.c starts again then */
        if (!ip || !net.ip) clock_net(net.ip != 0, ms);  /* the clock keeps its time; another address is nothing to it */
        ip = net.ip;
        begin_again(); igmp_restart();
        igmp_want(IGMP_CLOCK, GROUP_PTP);
    }
    uint32_t rx = R_RX;
    /* In turns, so that a flood of frames does not stop the clock, nor our own jobs the frames. */
    if (rx >> 31 && !frame_was_last) { frame_was_last = 1; net_received(rx, ms); return; }
    frame_was_last = 0;
    int sent = ip ? clock_tick(ms, R_ST) : 0;
    leaving = sent == 2;
    if (!sent) net_job(ms, link);
}

/* ---- start-up and slow work */
static int mode;                         /* enum mode, but never MODE_SAFE: that is of the sd16 target, which locks the preamps on 17-24 */

static void enter_mode(int m, unsigned position)
{
    uint8_t mac[6];
    mode = !mode_network(m) ? m : R_DNA_HI >> 31 ? MODE_NORMAL : MODE_ERR_DNA;
    if (mode != MODE_NORMAL) return;
    /* Gains and 48 V: locked since the configuration of the FPGA, released here and nowhere else. */
    R_PRE = PRE_KEY;
    mode_mac(mac, MODE_BYTE, R_DNA_LO, R_DNA_HI);
    R_MAC_LO = get32(mac); R_MAC_HI = get16(mac + 4);
    device_init(mac, position);
    address_default();
    if (dev.rate->dbl) { outputs_pause(1); set_rate(dev.rate); }         /* nobody has heard of us yet, and the audio has never been open */
    net_init(&dev, (uint32_t *)(void *)(udp_data() - 42), R_DNA_LO);
    con_puts(dev.name); con_putc('\n');
}

static void slow_tick(uint32_t ms, uint32_t links)
{
    static uint32_t next;
    if ((int32_t)(ms - next) < 0) return;
    next = ms + 50;
    unsigned now = R_RXPHASE, other = rxphase_step(&phase, PORT_A, links & 1, steady(&R_RXCHECK), now, ms);
    if (other != now) R_RXPHASE = other;
    led_in_t in = { mode, links & 3, dev.identify_until && (int32_t)(dev.identify_until - ms) > 0, clk.locked, 0 };
    R_LED = led_reg(&in, ms);
    R_DBG(0) = 0x44410000u | (ms >> 8 & 0xffff);
    R_DBG(1) = (uint32_t)mode | (links & 3) << 4 | (uint32_t)clk.role << 8 | (uint32_t)clk.locked << 12;
    R_DBG(2) = (uint32_t)clk.err;
    R_DBG(3) = net.ip;
}

int main(void)
{
    struct selector switch_ = { 0, 0, 0 };
    outputs_pause(1);                    /* after a restart of the processor alone the rate may be another one */
    AUD(AUD_CTL) = 0;
    set_rate(&rates[RATE_48]);
    pre_dirty = 1;                       /* gain and 48 V off, whatever the original controller still has */
    for (unsigned ch = 0; ch < SG_NPRE + SG_NOUT; ch++) sg_level(ch, SG_LEVEL_0DB);
    for (;;) {
        uint32_t ms = R_MS, links = R_STATUS;
        if (mode == MODE_WAIT) {
            int m = mode_step(&switch_, R_MCU_CTRL_N & 0xffff, R_MCU_CTRL, ms);
            if (m != MODE_WAIT) enter_mode(m, switch_.pos > OUT_17_24 ? OUT_1_8 : switch_.pos);     /* 3 does not exist */
        }
        if (mode_network(mode)) {
            net_turn(ms, address_link(links & 1, ms));
            apply_clock();
        } else if (R_RX >> 31) R_RX = 0;
        outputs_tick(ms, heard(ms));
        sg_mute_tick(ms);
        sg_gain_tick(ms);
        preamp_send();
        slow_tick(ms, links);
    }
}
