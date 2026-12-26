/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * GD32F303 board support for the S32. Register addresses and pin functions are
 * hardware facts from s32flex-plus (GPL-3.0-only) and OpenAudioFPGA; this is
 * an independent C implementation. The AoIP port is kept separate from GPL
 * code; see README.md. */
#include "s32_board.h"
#include "s32_conv.h"
#include "s32_preamp.h"
#include <stdint.h>

#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define W32(a, v) (*(volatile uint32_t *)(a) = (v))
#define W16(a, v) (*(volatile uint16_t *)(a) = (v))
#define SET(port, mask) W32((port) + 0x10u, (mask))   /* BSRR */
#define CLR(port, mask) W32((port) + 0x14u, (mask))   /* BRR */
#define MOD32(a, clear, set) W32((a), (R32(a) & ~(clear)) | (set))

#define RCC_CR       0x40021000u
#define RCC_CFGR     0x40021004u
#define RCC_AHBENR   0x40021014u
#define RCC_APB2ENR  0x40021018u
#define RCC_APB1ENR  0x4002101Cu
#define FLASH_ACR    0x40022000u

#define AFIO_MAPR    0x40010004u
#define GPIOA        0x40010800u
#define GPIOB        0x40010C00u
#define GPIOC        0x40011000u
#define GPIOD        0x40011400u
#define CRL          0x00u
#define CRH          0x04u
#define IDR          0x08u
#define ODR          0x0Cu

#define SPI1_CR1     0x40013000u
#define SPI1_SR      0x40013008u
#define SPI1_DR      0x4001300Cu
#define USART1_SR    0x40013800u
#define USART1_DR    0x40013804u
#define USART1_BRR   0x40013808u
#define USART1_CR1   0x4001380Cu

#define SYST_CSR     0xE000E010u
#define SYST_RVR     0xE000E014u
#define SYST_CVR     0xE000E018u
#define SCB_SHPR3    0xE000ED20u

#define UID_BASE     0x1FFFF7E8u

#define PA8_SOFT_MUTE   (1u << 8)
#define PB0_PREAMP_CS   (1u << 0)
#define PB1_LATCH_A     (1u << 1)
#define PB9_LATCH_B     (1u << 9)
#define PB10_RELAY_EN   (1u << 10)
#define PB12_DAC_CS     (1u << 12)
#define PB13_AUX_SCK    (1u << 13)
#define PB15_AUX_MOSI   (1u << 15)
#define PC0_SPI1_CS     (1u << 0)
#define PC1_PLL_CS      (1u << 1)
#define PC4_ADC_CS      (1u << 4)
#define PC5_PREAMP_B0   (1u << 5)
#define PC13_PROGN      (1u << 13)
#define PC14_DONE       (1u << 14)
#define LED_PINS_MASK   0x03C0u                        /* PC9..PC6 */

/* SPI1: master, mode 0, 8-bit, software NSS, 72 MHz / 16 = 4.5 MHz.
 * This matches the stock S32 SPI clock and gives the 100 MHz-synced
 * bridge front end more margin than 9 MHz. */
#define SPI1_CR1_VALUE  0x035Cu

static volatile uint32_t ticks_ms;

static int poll_bits(uint32_t addr, uint32_t mask, uint32_t want)
{
    for (uint32_t i = 0; i < 1000000u; i++)
        if ((R32(addr) & mask) == want) return 1;
    return 0;
}

static int init_clocks(void)
{
    const uint32_t HSEON = 1u << 16, HSERDY = 1u << 17;
    const uint32_t PLLON = 1u << 24, PLLRDY = 1u << 25;
    MOD32(RCC_CR, 0, HSEON);
    if (!poll_bits(RCC_CR, HSERDY, HSERDY)) return 0;
    W32(FLASH_ACR, 0x00000032u);              /* 2 wait states, prefetch */
    W32(RCC_CFGR, 0x00110000u);               /* HSE, x6 = 72 MHz */
    MOD32(RCC_CR, 0, PLLON);
    if (!poll_bits(RCC_CR, PLLRDY, PLLRDY)) return 0;
    MOD32(RCC_CR, 0, 1);                      /* keep HSI on */
    MOD32(RCC_CFGR, 0, 0x0000C402u);          /* PLL, APB1 /2, ADC /8, USB /1.5 */
    if (!poll_bits(RCC_CFGR, 0x0Cu, 0x08u)) return 0;
    W32(RCC_AHBENR, 0x00000055u);
    W32(RCC_APB2ENR, 0x0000583Du);
    W32(RCC_APB1ENR, 0x00864001u);
    return 1;
}

static void init_gpio(void)
{
    static const struct { uint32_t base, odr, crl, crh; } ports[4] = {
        { GPIOA, 0x0111u, 0xB4134993u, 0x444BB241u },
        { GPIOB, 0xBA22u, 0x4984B821u, 0x18118111u },
        { GPIOC, 0x6010u, 0x11118811u, 0x88184911u },
        { GPIOD, 0x0000u, 0x00000134u, 0x44444444u }
    };
    for (unsigned i = 0; i < 4; i++) {
        W32(ports[i].base + ODR, ports[i].odr);
        W32(ports[i].base + CRL, ports[i].crl);
        if (ports[i].base != GPIOD) W32(ports[i].base + CRH, ports[i].crh);
    }
    W32(AFIO_MAPR, 0x14u);                    /* USART1 remap to PB6/PB7 */
}

static void spi_init(void)
{
    SET(GPIOC, PC0_SPI1_CS | PC1_PLL_CS);
    SET(GPIOA, 0x0011u);                      /* PA0, PA4 high */
    W16(SPI1_CR1, 0);
    MOD32(GPIOA + CRL, 0xFFF00000u, 0xB4B00000u); /* PA5 SCK, PA6 MISO, PA7 MOSI */
    W16(SPI1_CR1, SPI1_CR1_VALUE);
}

/* Pulse PROGRAMN (PC13), release the shared SPI pins, wait for DONE (PC14),
 * then enable SPI1. The ECP5 boots from its own SPI flash; the bootloader
 * leaves it in reset. Stock retries once and allows 4 s for configuration. */
int s32_board_fpga_load(void)
{
    for (unsigned tries = 0; tries < 2; tries++) {
        CLR(GPIOC, PC13_PROGN);
        W16(SPI1_CR1, 0);
        SET(GPIOA, 0x0011u);                  /* PA0 flash /CS and PA4 high */
        MOD32(GPIOA + CRL, 0xFFF0000Fu, 0x88800008u); /* release PA0, PA5..7 */
        SET(GPIOC, PC13_PROGN);
        uint32_t start = s32_millis();
        while (!(R32(GPIOC + IDR) & PC14_DONE) &&
               (uint32_t)(s32_millis() - start) < 4000u)
            s32_usb_poll();
        SET(GPIOB, PB9_LATCH_B);
        if (R32(GPIOC + IDR) & PC14_DONE) {
            spi_init();
            return 1;
        }
    }
    return 0;
}

static void delay_cycles(unsigned n);

void s32_spi_cs(int level)
{
    if (level) {
        while (R16(SPI1_SR) & 0x0080u) { }  /* wait BSY before CS high */
        delay_cycles(18);                    /* let the last SCK edge reach the bridge */
        SET(GPIOC, PC0_SPI1_CS);
        delay_cycles(18);                    /* keep CS high between transactions */
    } else {
        CLR(GPIOC, PC0_SPI1_CS);
        delay_cycles(18);                    /* CS setup before the first SCK edge */
    }
}

uint8_t s32_spi_xfer(uint8_t tx)
{
    while ((R16(SPI1_SR) & 2u) == 0) { }       /* TXE */
    W16(SPI1_DR, tx);
    while ((R16(SPI1_SR) & 1u) == 0) { }       /* RXNE */
    return (uint8_t)R16(SPI1_DR);
}

static void delay_cycles(unsigned n)
{
    for (volatile unsigned i = 0; i < n; i++) __asm__ volatile ("nop");
}

/* Aux serial bus: PB13 SCK idle high, PB15 MOSI, MSB first (S32 board fact). */
static void aux_byte(uint8_t byte)
{
    for (unsigned b = 0; b < 8; b++) {
        if (byte & 0x80u) SET(GPIOB, PB15_AUX_MOSI); else CLR(GPIOB, PB15_AUX_MOSI);
        CLR(GPIOB, PB13_AUX_SCK);
        delay_cycles(12);
        SET(GPIOB, PB13_AUX_SCK);
        delay_cycles(12);
        byte <<= 1;
    }
}

static void aux_write(uint32_t port, uint32_t cs, const uint8_t *bytes, unsigned n)
{
    CLR(port, cs);
    for (unsigned i = 0; i < n; i++) aux_byte(bytes[i]);
    SET(port, cs);
}

void s32_board_preamp_write(const uint8_t settings[32])
{
    uint8_t img[S32_PREAMP_BYTES];
    /* Two separate chains: bank 1 (PB0) is inputs 1..16, bank 0 (PC5) is
     * inputs 17..32. Each bank gets its own 16-channel image and latch clear,
     * so 48 V on one input does not mirror onto another bank. */
    s32_preamp_image(img, settings);
    aux_write(GPIOB, PB0_PREAMP_CS, img, sizeof img);      /* bank 1: inputs 1..16 */
    CLR(GPIOB, PB1_LATCH_A | PB9_LATCH_B);
    s32_preamp_image(img, settings + 16);
    aux_write(GPIOC, PC5_PREAMP_B0, img, sizeof img);      /* bank 0: inputs 17..32 */
    CLR(GPIOB, PB1_LATCH_A | PB9_LATCH_B);
}

void s32_board_preamp_safe(void)
{
    uint8_t settings[32];
    for (unsigned i = 0; i < 32; i++) settings[i] = 0;     /* minimum gain, 48 V off */
    s32_board_preamp_write(settings);
}

void s32_board_converters_init(int dbl)
{
    struct s32_conv_cmd cmds[S32_CONV_CMDS];
    unsigned n = s32_converter_cmds(dbl, cmds);
    for (unsigned i = 0; i < n; i++) {
        if (cmds[i].dac) aux_write(GPIOB, PB12_DAC_CS, cmds[i].bytes, cmds[i].len);
        else aux_write(GPIOC, PC4_ADC_CS, cmds[i].bytes, cmds[i].len);
    }
}

void s32_board_init(void)
{
    if (!init_clocks()) {
        for (;;) __asm__ volatile ("nop");
    }
    init_gpio();
    W16(USART1_BRR, 0x0753u);                 /* 72 MHz / 1875 = 38400 bps */
    W16(USART1_CR1, 0x200Cu);                 /* UE | TE | RE */
    s32_board_leds_mask(0);
    s32_board_preamp_safe();
}

void s32_board_systick_init(void)
{
    MOD32(SCB_SHPR3, 0xFF000000u, 0xC0000000u);
    W32(SYST_RVR, 9000u - 1u);                /* 1 ms from AHB / 8 (9 MHz) */
    W32(SYST_CVR, 0);
    W32(SYST_CSR, 3u);                        /* ENABLE | TICKINT */
    __asm__ volatile ("cpsie i" ::: "memory");
}

void s32_systick_isr(void)
{
    ticks_ms++;
}

uint32_t s32_millis(void)
{
    return ticks_ms;
}

void s32_board_delay_ms(uint32_t ms)
{
    uint32_t start = s32_millis();
    while ((uint32_t)(s32_millis() - start) < ms) __asm__ volatile ("nop");
}

uint32_t s32_board_uid_word(unsigned i)
{
    if (i >= 3) return 0;
    return *(const volatile uint32_t *)(UID_BASE + 4u * i);
}

void s32_board_uid_mac(uint8_t mac[6])
{
    uint32_t uid[3];
    for (unsigned i = 0; i < 3; i++) uid[i] = s32_board_uid_word(i);
    s32_uid_mac(uid, mac);
}

static int muted = 1;

void s32_board_outputs_mute(int mute)
{
    if (mute == muted) return;
    if (mute) {
        SET(GPIOA, PA8_SOFT_MUTE);            /* soft mute first */
        s32_board_delay_ms(20);
        CLR(GPIOB, PB10_RELAY_EN);            /* then open the relay */
    } else {
        SET(GPIOB, PB10_RELAY_EN);            /* close the relay while muted */
        s32_board_delay_ms(20);
        CLR(GPIOA, PA8_SOFT_MUTE);            /* then release soft mute */
    }
    muted = mute;
}

void s32_board_leds_mask(uint8_t mask)
{
    static const uint32_t pins[4] = { 1u << 9, 1u << 8, 1u << 7, 1u << 6 };
    for (unsigned i = 0; i < 4; i++) {
        if (mask & (1u << i)) SET(GPIOC, pins[i]); else CLR(GPIOC, pins[i]);
    }
}

void s32_board_leds_reg(uint8_t led_reg)
{
    s32_board_leds_mask(s32_led_pins_from_reg(led_reg));
}

void s32_console_putc(char c)
{
    while ((R16(USART1_SR) & 0x0080u) == 0) { }  /* TXE */
    W16(USART1_DR, (uint16_t)(uint8_t)c);
    s32_usb_putc((uint8_t)c);
}

int s32_console_getc(void)
{
    if (R16(USART1_SR) & 0x0020u) return (int)(R16(USART1_DR) & 0xffu);
    return s32_usb_getc();
}
