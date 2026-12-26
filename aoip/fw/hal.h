/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő
 * S32 GD32F303 port: registers and frame windows over SPI (s32-aoip/rtl/s32_regs.v). */
/* Access to the hardware of the FPGA, in place of ../base/sd16/fw/hal.h (shadow.h).
 * Word addresses on SPI are byte offset / 4 for registers, 0x0800 + word for the
 * receive frame window and 0x1000 + word for the transmit frame window.
 * W: write, R: read. */
#ifndef HAL_H
#define HAL_H
#include <stdint.h>

/* Register byte offsets (SPI word address = offset / 4). */
#define R_CONSOLE     0x00u   /* W: one character to the console (not in the S32 gateware) */
#define R_MS          0x04u   /* R: milliseconds since the FPGA reset (the S32 firmware uses SysTick) */
#define R_ST          0x08u   /* R: sample counter. W: sample rate in Hz: 44100, 48000, 88200 or 96000 */
#define R_STATUS      0x0Cu   /* R: bit 0 link A, bit 1 link B, bit 8 TX busy, bit 9 RX available, 18:16 and 21:19 speed */
#define R_RX          0x10u   /* R: bit 31 frame available, bits 10:0 length; W: next frame */
#define R_RX_TS       0x14u   /* R: sample counter when the first byte of this frame came */
#define R_TX          0x18u   /* W: length, starts the transmission; R: bit 0 transmission in progress */
#define R_MAC_LO      0x1Cu   /* bytes 0 to 3 of our address (byte 0 = first on the wire) */
#define R_MAC_HI      0x20u   /* bytes 4 and 5 */
#define R_DBG(n)      (0x24u + 4u * (unsigned)(n))  /* W: 4 state words read back over JTAG */
#define R_RX_CYC      0x24u   /* R: with R_RX_TS: cycles of 16 MHz since that sample began */
#define R_TX_TS       0x28u   /* R: sample counter when the last frame began to leave */
#define R_TX_CYC      0x2Cu   /* R: with R_TX_TS, the same */
#define R_COUNTERS    0x34u   /* R: frames lost (high 16 bits), frames received (low 16 bits) */
#define R_MCU_CTRL    0x38u   /* R: last word written by the MCU into register 0x0E (not in S32 gateware) */
#define R_RATE        0x3Cu   /* R: current sample rate */
#define R_TRIM        0x40u   /* W/R: fine adjustment of the sample rate, in 1/16384 Hz, signed (24 bits) */
#define R_CLKCTL      0x44u   /* W/R: bit 0 word clock, bit 2 double speed, bit 3 converters release, bit 4 PHY release */
#define R_PLL         0x48u   /* R: bits 17:0 recovered rate (Hz), 25:18 edge difference, 31:26 measurement number */
#define R_MB_CTL      0x50u   /* W: mailbox full; R: acknowledgements [31:16], full [0] (not in S32 gateware) */
#define R_ADDA        0x54u   /* R: 15:0 converter frames, 23:16 DAC cell. W: seat the converter frame */
#define R_MCU_RUN     0x58u   /* W/R: bit 0 = "normal operation" reported to the converters */
#define R_MCU_CTRL_N  0x5Cu   /* R: writes of register 0x0E since configuration (not in S32 gateware) */
#define R_LED         0x60u   /* W/R: bits 3:0 LED state: A faulty/no-link [1:0], B [3:2] */
#define R_DNA_LO      0x64u   /* R: bits 31:0 of the Device DNA (S32 uses the GD32 UID; reads 0) */
#define R_DNA_HI      0x68u   /* R: bit 31 read finished, bits 24:0 = bits 56:32 (reads 0 on S32) */
#define R_PRE         0x70u   /* W: PRE_KEY releases preamps; R: bit 1 preamps driven, bit 0 key given */
#define R_RXPHASE     0x74u   /* W/R: bits 1:0 receive sampling phase (rxphase.c) */
#define R_RXCHECK     0x78u   /* R: counters that wrap: 15:0 good CRC, 23:16 bad CRC, 31:24 frame starts */
#define R_ADCLINK     0x7Cu   /* R: 15:0 converter frames misread, 17:16 as written */
#define PRE_KEY       0x50524531u

/* S32 R_CLKCTL bits. */
#define S32_CLK_WCLK  0x01u
#define S32_CLK_DBL   0x04u
#define S32_CLK_CONV  0x08u
#define S32_CLK_PHY   0x10u

/* Audio block, AUD(n). Written through aud_write() and read through aud_read(). */
#define AUD(n)        (0x80u + 4u * (unsigned)(n))
enum {
    AUD_CTL = 0,                         /* W: AUD_RECEIVE | AUD_SEND. R: received [31:16], sent [15:0] */
    AUD_OFF = 1,                         /* W: network sample number minus R_ST. R: packets damaged */
    AUD_LATENCY = 2,                     /* W: output latency in samples. R: gaps heard */
    AUD_SEC_POS = 3,                     /* W: network sample number at the start of a second */
    AUD_SEC = 4,                         /* W: second number; takes effect with AUD_SEC_POS */
    AUD_LOOK = 5,                        /* W: receive flow to look at, 0 to 7 */
    AUD_OUTPUT = 6,                      /* W: aud_output() */
    AUD_RX_FLOW = 7,                     /* W: aud_rx_flow() */
    AUD_TX_FLOW = 8,                     /* W: aud_tx_flow() */
    AUD_TX_SLOT = 9,                     /* W: aud_tx_slot() */
    AUD_TX_HEAD = 10,                    /* W: aud_tx_head() */
    AUD_RECEIVE = 1u,                    /* AUD_CTL bit 0: open the outputs */
    AUD_SEND = 2u,                       /* AUD_CTL bit 1: send audio packets */
    AUD_LEVEL = 27,                      /* W: level of channel [21:16] = level [15:0]; 0..31 inputs, 32..47 outputs */
    AUD_AES_RATE = 28,                   /* W: {double, 48 kHz family}: 0 44.1, 1 48, 2 88.2, 3 96 kHz */
    AUD_PEAK_SEL = 29                    /* W: bit 1 selects peak bank 1: meter 24..47 at AUD(8..31) */
};
#define AUD_LOOK_BEST(v)  ((v) >> 24 & 0xff)
#define AUD_LOOK_WORST(v) ((v) >> 16 & 0xff)
#define AUD_LOOK_PORT(v)  ((v) >> 16)
#define AUD_LOOK_COUNT(v) ((v) & 0xffff)

/* Output `out` (0 to 15) plays slot `slot` (0 to 7) of receive flow `flow`; `on` = 0: nothing. */
static inline uint32_t aud_output(unsigned out, unsigned on, unsigned flow, unsigned slot) { return out << 8 | on << 7 | flow << 4 | slot; }
/* Receive flow `flow` has `slots` channels in a packet, 1 to 8; 0: off. */
static inline uint32_t aud_rx_flow(unsigned flow, unsigned slots, uint32_t group)
{
    return flow << 24 | (group ? 1u << 20 : 0) | slots << 16 | (group >> 8 & 0xff00) | group >> 24;
}
/* Transmit flow `flow` sends `slots` channels, 1 to 8, in packets of 8 or 16 samples; `slots` = 0: off. */
static inline uint32_t aud_tx_flow(unsigned flow, unsigned slots, unsigned samples) { return flow << 8 | (samples == 16 ? 1u << 4 : 0) | slots; }
/* Slot `slot` of it carries input `input` (1 to 32), 0: silence. The six-bit value {on, input - 1} is split:
 * bit 5 goes to word bit 11, bits 4:0 to word bits 4:0. */
static inline uint32_t aud_tx_slot(unsigned flow, unsigned slot, unsigned input)
{
    unsigned v = input ? 32u | (input - 1u) : 0u;
    return flow << 8 | slot << 5 | (v & 31u) | (v >> 5) << 11;
}
/* Byte `at` (0 to 42) of its packets: Ethernet, IPv4 and UDP header, then 0x02. */
static inline uint32_t aud_tx_head(unsigned flow, unsigned at, unsigned byte) { return flow << 14 | at << 8 | byte; }
#define AUD_HEAD_LEN  43

/* Provided by main.c on the unit, by tests/platform.c on the computer. */
void aud_write(unsigned n, uint32_t v);
uint32_t aud_read(unsigned n);

/* S32 register and frame access over SPI (s32_hal.c). */
uint32_t s32_reg_read(unsigned off);
void s32_reg_write(unsigned off, uint32_t v);
uint32_t s32_reg_steady(unsigned off);
void s32_frame_read(uint8_t *buf, unsigned len);
void s32_frame_write(const uint8_t *buf, unsigned len);

#define FRAME_MAX     1514               /* longest frame of the receive queue, without the FCS */

/* Corrections from the instants that the gateware takes to the first bit after the start delimiter at the pins of the PHY, 1/65536
 * sample at 48 kHz (3146 are 1 us; they are times, so they grow with the rate). Measured on the SD16 pin model; the S32 PHY delay
 * needs a check on hardware in Phase 3. */
#define POS_RX_LATE   340
#define POS_TX_EARLY  1800

/* Local position (clock.h) of a sample counter and the cycles since. */
static inline uint64_t hal_pos(uint32_t st, uint32_t cycles, uint32_t factor)
{
    uint32_t part = cycles * factor >> 8;
    return (uint64_t)st << 16 | (part > 65535 ? 65535 : part);
}

/* A register that another clock changes: read until two reads agree. */
static inline uint32_t steady(volatile uint32_t *r)
{
    uint32_t a, b = *r;
    do { a = b; b = *r; } while (a != b);
    return a;
}

#endif
