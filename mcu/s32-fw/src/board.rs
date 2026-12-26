// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Behringer S32 board support for GD32F303.
//!
//! Hardware facts implemented per GD32F303 / STM32F103 (RM0008) and S32 board pinout:
//! - 12 MHz crystal x 6 PLL -> 72 MHz SYSCLK, 36 MHz APB1, 72 MHz APB2, 48 MHz USB (PLL / 1.5)
//! - Remapped USART1 (PB6/PB7) at 38400 bps mirrored with optional USB CDC-ACM console
//! - Two-stage output mute: PA8 soft-mute (active high) + PB10 output relay (active high)
//! - ECP5 SPI flash boot control via PC13 (`PROGRAMN`) and PC14 (`DONE`)
//! - Aux serial bus on PB13 (SCK, idle high) / PB15 (MOSI) for converters (PC4 / PB12)
//!   and dual 16-channel preamp shift chains (PB0 bank 1: ch 1..16, PC5 bank 0: ch 17..32)

use crate::regs::*;
use core::sync::atomic::{AtomicU32, Ordering};

/// Set while a remote identify request is active (all four LEDs on).
static IDENTIFY_LED: AtomicU32 = AtomicU32::new(0);
use s32_core::app::{Board, MuteState};
use s32_core::preamp::IMAGE_BYTES;
use soundflex_protocol::eth::Mac;

static TICKS_MS: AtomicU32 = AtomicU32::new(0);

const POLL_LIMIT: u32 = 1_000_000;

// Pin masks
const PA8_SOFT_MUTE: u32 = 1 << 8;
const PB0_PREAMP_B1_CS: u32 = 1 << 0;
const PB1_LATCH_A: u32 = 1 << 1;
const PB9_LATCH_B: u32 = 1 << 9;
const PB10_RELAY_EN: u32 = 1 << 10;
const PB11_MUTE_BTN: u32 = 1 << 11;
const PB12_DAC_CS: u32 = 1 << 12;
const PB13_AUX_SCK: u32 = 1 << 13;
const PB15_AUX_MOSI: u32 = 1 << 15;
const PC4_ADC_CS: u32 = 1 << 4;
const PC5_PREAMP_B0_CS: u32 = 1 << 5;
const PC13_FPGA_PROGN: u32 = 1 << 13;
const PC14_FPGA_DONE: u32 = 1 << 14;

fn poll_mask(addr: u32, mask: u32, expected: u32) -> bool {
    for _ in 0..POLL_LIMIT {
        if (r32(addr) & mask) == expected {
            return true;
        }
    }
    false
}

/// Bring up 72 MHz SYSCLK from the 12 MHz crystal (x6 PLL, APB1 /2, USB /1.5) and gate clocks.
fn init_clocks() -> bool {
    const HSEON: u32 = 1 << 16;
    const HSERDY: u32 = 1 << 17;
    const PLLON: u32 = 1 << 24;
    const PLLRDY: u32 = 1 << 25;

    modify32(RCC_CR, 0, HSEON);
    if !poll_mask(RCC_CR, HSERDY, HSERDY) {
        return false;
    }
    w32(FLASH_ACR, 0x0000_0032); // 2 flash wait states + prefetch enabled
    w32(RCC_CFGR, 0x0011_0000); // PLLSRC = HSE, PLLMUL = x6 (72 MHz)
    modify32(RCC_CR, 0, PLLON);
    if !poll_mask(RCC_CR, PLLRDY, PLLRDY) {
        return false;
    }
    modify32(RCC_CR, 0, 1); // keep HSI enabled
    modify32(RCC_CFGR, 0, 0x0000_C402); // SW = PLL, APB1 /2, ADC /8, USB = PLL / 1.5
    if !poll_mask(RCC_CFGR, 0x0C, 0x08) {
        return false;
    }

    // Peripheral clock enables: DMA1/SRAM/FLITF/CRC, AFIO/GPIOA..D/SPI1/USART1, TIM2/SPI2/USART2..3/USB
    w32(RCC_AHBENR, 0x0000_0055);
    w32(RCC_APB2ENR, 0x0000_583D);
    w32(RCC_APB1ENR, 0x0086_4001);
    true
}

/// Configure S32 GPIO directions with analog outputs safely muted (`PA8 = 1`, `PB10 = 0`).
fn init_gpio() {
    let ports: [(u32, u32, u32, u32); 4] = [
        (GPIOA, 0x0111, 0xB413_4993, 0x444B_B241),
        (GPIOB, 0xBA22, 0x4984_B821, 0x1811_8111),
        (GPIOC, 0x6010, 0x1111_8811, 0x8818_4911),
        (GPIOD, 0x0000, 0x0000_0134, 0x4444_4444),
    ];
    for (base, odr, crl, crh) in ports {
        w32(base + ODR, odr);
        w32(base + CRL, crl);
        if base != GPIOD {
            w32(base + CRH, crh);
        }
    }
    w32(AFIO_MAPR, 0x14); // USART1 remap to PB6/PB7, SWJ config
}

pub fn init() {
    if !init_clocks() {
        // Without the 12 MHz crystal stay safely muted in an idle loop until reset.
        loop {
            cortex_m::asm::nop();
        }
    }
    init_gpio();
    w16(USART1_BRR, 0x0753); // 72 MHz / 1875 = 38400 bps
    w16(USART1_CR1, 0x200C); // UE | TE | RE
}

/// Configure 1 ms SysTick from AHB / 8 (9 MHz) and unmask interrupts.
pub fn systick_init() {
    modify32(SCB_SHPR3, 0xFF00_0000, 0xC000_0000);
    w32(SYST_RVR, 9_000 - 1);
    w32(SYST_CVR, 0);
    w32(SYST_CSR, 0x3); // ENABLE | TICKINT (external ref = AHB/8)
    // SAFETY: vector table is complete and VTOR points to it before enabling IRQs.
    unsafe { cortex_m::interrupt::enable() };
}

pub fn systick_isr() {
    TICKS_MS.fetch_add(1, Ordering::Relaxed);
}

pub fn millis() -> u32 {
    TICKS_MS.load(Ordering::Relaxed)
}

pub fn delay_ms(ms: u32) {
    let start = millis();
    while millis().wrapping_sub(start) < ms {
        cortex_m::asm::nop();
    }
}

pub fn con_putc(c: u8) {
    while (r16(USART1_SR) & 0x0080) == 0 {}
    w16(USART1_DR, u16::from(c));
    #[cfg(feature = "usb-cdc")]
    crate::usbcdc::putc(c);
}

pub fn con_puts(s: &str) {
    for &b in s.as_bytes() {
        if b == b'\n' {
            con_putc(b'\r');
        }
        con_putc(b);
    }
}

pub fn con_dec(mut v: u32) {
    let mut digits = [0u8; 10];
    let mut len = 0;
    loop {
        digits[len] = b'0' + (v % 10) as u8;
        len += 1;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    while len > 0 {
        len -= 1;
        con_putc(digits[len]);
    }
}

pub fn con_hex(v: u32, digits: usize) {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let n = digits.clamp(1, 8);
    for i in (0..n).rev() {
        con_putc(HEX[((v >> (i * 4)) & 0xF) as usize]);
    }
}

pub fn con_getc() -> Option<u8> {
    if (r16(USART1_SR) & 0x0020) != 0 {
        return Some(r16(USART1_DR) as u8);
    }
    #[cfg(feature = "usb-cdc")]
    {
        crate::usbcdc::getc()
    }
    #[cfg(not(feature = "usb-cdc"))]
    {
        None
    }
}

/// True while the front-panel Mute All button (`PB11`, active low) is held.
pub fn mute_button_down() -> bool {
    (r32(GPIOB + IDR) & PB11_MUTE_BTN) == 0
}

/// Status LEDs (two bicolor AES50 SYNC LEDs):
/// - Port A: PC9 (bit 0) green = link up, PC8 (bit 1) red = link down.
/// - Port B: PC7 (bit 2) green = activity blink, PC6 (bit 3) red = off.
/// Identify overrides all four LEDs.
pub fn status_leds(a_up: bool, b_activity: bool) {
    if IDENTIFY_LED.load(Ordering::Relaxed) != 0 {
        leds(0xF);
        return;
    }
    let mut m = 0u32;
    if a_up {
        m |= 1;
    } else {
        m |= 2;
    }
    if b_activity {
        m |= 4;
    }
    leds(m);
}

/// Drive the 4 status LEDs on `PC9..PC6` (bit 0 = PC9 .. bit 3 = PC6).
pub fn leds(mask: u32) {
    const PINS: [u32; 4] = [1 << 9, 1 << 8, 1 << 7, 1 << 6];
    for (idx, &pin) in PINS.iter().enumerate() {
        if (mask & (1 << idx)) != 0 {
            set(GPIOC, pin);
        } else {
            clr(GPIOC, pin);
        }
    }
}

/// Set 22 kHz PWM on `TIM2_CH2` (`PA1`, ARR = 3272 -> 72 MHz / 3273).
pub fn pwm_set(duty_pct: u32) {
    const ARR: u32 = 0x0CC8;
    let pct = duty_pct.min(100);
    w16(TIM2_BASE + 0x00, 1);
    w16(TIM2_BASE + 0x18, 0x6000);
    w16(TIM2_BASE + 0x20, 0x0010);
    w16(TIM2_BASE + 0x2C, ARR as u16);
    w16(TIM2_BASE + 0x38, ((ARR * pct) / 100) as u16);
}

/// Two-stage analog output mute: soft-mute first, then open the relay after 20 ms.
pub fn mute_set(state: MuteState) {
    match state {
        MuteState::Running => {
            clr(GPIOA, PA8_SOFT_MUTE);
            set(GPIOB, PB10_RELAY_EN);
        }
        MuteState::Muted => {
            set(GPIOA, PA8_SOFT_MUTE);
            set(GPIOB, PB10_RELAY_EN);
        }
        MuteState::MutedNoClock => {
            set(GPIOA, PA8_SOFT_MUTE);
            delay_ms(20);
            clr(GPIOB, PB10_RELAY_EN);
        }
    }
}

/// Emergency mute usable inside fault / panic handlers without relying on SysTick.
pub fn fault_mute() {
    set(GPIOA, PA8_SOFT_MUTE);
    cortex_m::asm::delay(1_440_000); // ~20 ms at 72 MHz
    clr(GPIOB, PB10_RELAY_EN);
}

/// Pulse `PROGRAMN` (`PC13`), float SPI1 pins so ECP5 boots from SPI flash, wait for `DONE` (`PC14`).
fn pulse_fpga_boot() -> bool {
    clr(GPIOC, PC13_FPGA_PROGN);
    w16(SPI1_CR1, 0);
    set(GPIOA, 0x0011);
    modify32(GPIOA + CRL, 0xFFF0_000F, 0x8880_0008);
    set(GPIOC, PC13_FPGA_PROGN);

    let start = millis();
    while (r32(GPIOC + IDR) & PC14_FPGA_DONE) == 0 && millis().wrapping_sub(start) < 4_000 {
        cortex_m::asm::nop();
    }
    set(GPIOB, PB9_LATCH_B);
    (r32(GPIOC + IDR) & PC14_FPGA_DONE) != 0
}

pub fn fpga_load() -> bool {
    pulse_fpga_boot() || pulse_fpga_boot()
}

/// Shift one byte MSB-first on the auxiliary serial bus (`PB13` SCK idle high, `PB15` MOSI).
fn shift_aux_byte(mut byte: u8) {
    for _ in 0..8 {
        if (byte & 0x80) != 0 {
            set(GPIOB, PB15_AUX_MOSI);
        } else {
            clr(GPIOB, PB15_AUX_MOSI);
        }
        clr(GPIOB, PB13_AUX_SCK);
        cortex_m::asm::delay(12);
        set(GPIOB, PB13_AUX_SCK);
        cortex_m::asm::delay(12);
        byte <<= 1;
    }
}

fn write_aux_device(port: u32, cs_mask: u32, bytes: &[u8]) {
    clr(port, cs_mask);
    for &b in bytes {
        shift_aux_byte(b);
    }
    set(port, cs_mask);
}

static CONV_DBL: AtomicU32 = AtomicU32::new(0);

/// Program on-board ADC/DAC control registers (CS5368, CS4385 & PCM1690 TDM8 setup).
/// At 96 kHz the converters use dual-rate / high-speed TDM with MCLK = BCLK = 256 x Fs.
pub fn converters_init(dbl: bool) {
    let seq: [(u32, u32, [u8; 3]); 7] = [
        (GPIOC, PC4_ADC_CS, [0x9E, 0x01, if dbl { 0x9B } else { 0x8B }]),
        (GPIOB, PB12_DAC_CS, [0x30, 0x02, 0x81]),
        (GPIOB, PB12_DAC_CS, [0x30, 0x03, if dbl { 0xC1 } else { 0xC0 }]),
        (GPIOB, PB12_DAC_CS, [0x30, 0x08, 0x00]),
        (GPIOB, PB12_DAC_CS, [0x30, 0x02, 0x80]),
        (GPIOB, PB12_DAC_CS, [0x40, if dbl { 0xAE } else { 0xAD }, 0]),
        (GPIOB, PB12_DAC_CS, [0x41, if dbl { 0x88 } else { 0x86 }, 0]),
    ];
    const LEN: [usize; 7] = [3, 3, 3, 3, 3, 2, 2];
    for (i, (port, cs, data)) in seq.iter().enumerate() {
        let bytes: &[u8] = if i >= 5 { &data[..2] } else { &data[..LEN[i]] };
        write_aux_device(*port, *cs, bytes);
    }
}

/// Shift an 18-byte preamp gain/48V chain (`bank != 0`: ch 1..16 on PB0; `bank == 0`: ch 17..32 on PC5).
pub fn preamp_write(bank: u8, image: &[u8; IMAGE_BYTES]) {
    let (port, cs) = if bank != 0 {
        (GPIOB, PB0_PREAMP_B1_CS)
    } else {
        (GPIOC, PC5_PREAMP_B0_CS)
    };
    write_aux_device(port, cs, image);
    clr(GPIOB, PB1_LATCH_A | PB9_LATCH_B);
}

/// Arm independent watchdog (`/64` prescaler on 40 kHz IRC -> 1.6 ms/tick).
pub fn iwdg_start(reload: u16) {
    w32(IWDG_KR, 0x5555);
    w32(IWDG_PR, 4);
    w32(IWDG_RLR, u32::from(reload & 0x0FFF));
    w32(IWDG_KR, 0xAAAA);
    w32(IWDG_KR, 0xCCCC);
}

pub fn iwdg_feed() {
    w32(IWDG_KR, 0xAAAA);
}

/// Derive a stable locally administered MAC (`02:53:xx:xx:xx:xx`) from the 96-bit silicon UID.
pub fn uid_mac() -> Mac {
    let mut words = [0u32; 3];
    for (i, w) in words.iter_mut().enumerate() {
        // SAFETY: 96-bit factory UID words at `0x1FFF_F7E8..0x1FFF_F7F4` are read-only ROM.
        *w = unsafe { core::ptr::read_volatile((UID_BASE + (i as u32) * 4) as *const u32) };
    }
    // Simple 32-bit mix across the three factory UID words.
    let mut h = words[0] ^ words[1].rotate_left(11) ^ words[2].rotate_left(23);
    h ^= h >> 16;
    h = h.wrapping_mul(0x7FEB_352D);
    h ^= h >> 15;
    h = h.wrapping_mul(0x846C_A68B);
    h ^= h >> 16;
    let b = h.to_be_bytes();
    Mac([0x02, 0x53, b[0], b[1], b[2], b[3]])
}

pub fn system_reset() -> ! {
    w32(SCB_AIRCR, 0x05FA_0004);
    loop {
        cortex_m::asm::nop();
    }
}

/// [`Board`] implementation binding `s32-core` to the GD32F303 hardware.
pub struct S32Board;

impl Board for S32Board {
    fn millis(&mut self) -> u32 {
        millis()
    }

    fn preamp_write(&mut self, bank: u8, image: &[u8; IMAGE_BYTES]) {
        preamp_write(bank, image);
    }

    fn set_mute(&mut self, state: MuteState) {
        if state == MuteState::Running {
            converters_init(CONV_DBL.load(Ordering::Relaxed) != 0);
        }
        mute_set(state);
    }

    fn set_rate(&mut self, hz: u32) {
        CONV_DBL.store(u32::from(hz >= 96_000), Ordering::Relaxed);
    }

    fn set_identify(&mut self, on: bool) {
        IDENTIFY_LED.store(u32::from(on), Ordering::Relaxed);
        if on {
            leds(0xF);
        }
    }

    fn feed_watchdog(&mut self) {
        iwdg_feed();
    }
}
