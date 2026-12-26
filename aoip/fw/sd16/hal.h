/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Access to the hardware of the SoC (rtl/soc.v). Keep this file in agreement with the memory map.
 * W: write, R: read. */
#ifndef HAL_H
#define HAL_H
#include <stdint.h>

#define REG(off)      (*(volatile uint32_t *)(0x80000000u + (off)))
#define R_CONSOLE     REG(0x00)   /* W: one character to the console (read back over JTAG) */
#define R_MS          REG(0x04)   /* R: milliseconds since the reset */
#define R_ST          REG(0x08)   /* R: sample counter; W: rate in Hz */
#define R_STATUS      REG(0x0C)   /* R: LINK_ bits below, bit 8 transmission in progress, bit 9 frame received; 10 the digital outputs are on
                                      * their pads, 12:11 their lines right now: both change all the time if the transmitter runs;
                                      * 18:16 and 21:19 speed of ports A and B (web_state.h) */
#define LINK_A        1u          /* link of port A */
#define LINK_B        2u          /* link of port B */
#define LINK_ON_B     4u          /* port B is the one in use, else A (rtl/eth/port_select.v) */
#define LINK_USED     8u          /* link of the port in use */
#define R_RX          REG(0x10)   /* R: bit 31 frame available, bits 10:0 length; W: next frame */
#define R_RX_TS       REG(0x14)   /* R: sample counter when the frame arrived */
#define R_TX          REG(0x18)   /* W: bits 10:0 length, starts the transmission; bit 31: the word of index [24:16] is replaced by the
                                     * master counter at the departure (sg_send_at()). R: bit 0 transmission in progress */
#define R_MAC_LO      REG(0x1C)   /* bytes 0 to 3 of our address (byte 0 = first on the wire) */
#define R_MAC_HI      REG(0x20)   /* bytes 4 and 5 */
#define R_DBG(n)      REG(0x24 + 4 * (n))  /* W: 4 state words read back over JTAG */
#define R_COUNTERS    REG(0x34)   /* R: frames lost (high 16 bits), frames received (low 16 bits) */
#define R_MCU_CTRL    REG(0x38)   /* R: last word written by the MCU into its register 0x0E */

#define R_TRIM        REG(0x40)   /* W/R: fine adjustment of the sample rate, in 1/16384 Hz, signed (24 bits) */
#define R_CLKCTL      REG(0x44)   /* W/R: bit 0 word clock to the PLL, bit 1 word clock divided by 2,
                                     bit 2 converters in double speed (88.2 and 96 kHz) */
#define R_PLL         REG(0x48)   /* R: bits 17:0 rate recovered by the PLL (Hz), 25:18 edge difference, 31:26 number of the measurement */

#define R_SPARE       REG(0x4C)   /* R: time to spare of received streams 0 to 3, a byte each: samples between the arrival of a packet and
                                     its first sample, the least since the last read, which clears it; 0 too late, 255 none came */
#define R_MB_CTL      REG(0x50)   /* W: bit 0 = auxiliary mailbox of the MCU full; R: acknowledgements [31:16], full [0] */
#define R_ADDA        REG(0x54)   /* R: 15:0 TDM frames received from the converters; 23:16 cell (0 to 255) of the converter frame
                                     in which the DAC samples arrive, about 128 once seated, by the jitter of the PLL. W: any value
                                     seats the frame there at the next sample. Dropped unless R_MCU_RUN is 0, and stays so for 2
                                     samples; ask only once the MCU has muted the outputs (100 ms), the frame is cut
                                     (rtl/audio/adda.v) */
#define R_MCU_RUN     REG(0x58)   /* W/R: bit 0 = "normal operation" reported to the MCU (if the ADDA clock runs) */
#define R_MCU_CTRL_N  REG(0x5C)   /* R: writes of register 0x0E by the MCU since the configuration (16 bits) */
#define R_LED         REG(0x60)   /* W/R: bits 3:0 of register 0x0F read by the MCU: 3 B without a link, 2 A without a link,
                                     1 B faulty, 0 A faulty (the gateware forces 2 when the port in use, A or B, has no link; never 3) */
#define R_DNA_LO      REG(0x64)   /* R: bits 31:0 of the Device DNA */
#define R_DNA_HI      REG(0x68)   /* R: bit 31 read finished, bits 24:0 = bits 56:32 of the Device DNA */
#define R_CHAIN       REG(0x6C)   /* R: clock edges of the last preamp selection of the original controller (8 bits) */
#define R_PRE         REG(0x70)   /* W: PRE_KEY lets gains and 48 V reach the preamps, until the processor starts again or the OUT
                                     switch goes to 17-24, which locks until power-off after 1 s there (rtl/top.v); R: bit 0 key given,
                                     bit 1 preamps driven, bit 2 locked until power-off */
#define R_RXPHASE     REG(0x74)   /* W/R: bits 1:0, instant when the RMII inputs of the port in use are taken: 0, 1, 2, 3 = 10, 5, 0,
                                     15 ns after the edge that raises the clock (rtl/eth/rmii_in.v); 1 at power-up, kept when the
                                     processor starts again. Each port has its own; W: bit 2 says which one is set, 0 A, 1 B (LINK_ON_B) */
#define R_RXCHECK     REG(0x78)   /* R: counters of the port in use, that wrap: 15:0 frames with a right CRC, any address; 23:16 frames with a wrong one;
                                     31:24 frame starts. From another clock: read until two reads in a row agree */
#define R_ADCLINK     REG(0x7C)   /* R: 15:0 converter frames read with a 1 where the ADCs send zeros, wraps: misread bits; 17:16 as written.
                                     W: bits 1:0, change of the capture instant: 1, 2, 3 = that of 01, 07, 05 in JTAG register 0 */
/* The web page beside the program (rtl/cpu/prog_rom.v): half a byte in bits 31:28 of each word, the lower half first. */
#define PAGE_NIBBLES  ((const volatile uint32_t *)0x80040000u)
#define PRE_KEY       0x50524531u
#define AUD(n)        REG(0x80 + 4 * (n))  /* audio block, rtl/audio/audio.v */
#define MB_WORD(i)    (*(volatile uint32_t *)(0x80030000u + 4 * (i)))   /* auxiliary mailbox, 16 words */
#define JREG(i)       (*(volatile uint32_t *)(0x80030040u + 4 * (i)))   /* registers written over JTAG (USER2) */

#define RX_FRAME      ((const volatile uint32_t *)0x80010000u)
#define TX_FRAME      ((volatile uint32_t *)0x80020000u)
/* Longest frame of the receive queue, without the FCS: 4 x 2^LW - 8 bytes, LW = 8 for eth_rxq in rtl/top.v, which drops
 * and counts longer ones. The buffers of requests are sized by it: this one, and SG_MAXCFG (sg.h) after the 14 bytes of
 * the Ethernet header and the 22 of SoundGrid. Change the three together. */
#define FRAME_MAX     1016

/* A register that another clock changes: read until two reads agree. */
static inline uint32_t steady(volatile uint32_t *r)
{
    uint32_t a, b = *r;
    do { a = b; b = *r; } while (a != b);
    return a;
}

#endif
