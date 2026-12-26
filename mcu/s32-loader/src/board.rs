// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Loader board support: HSI 8 MHz (no PLL), GPIO, USART1 logs, SPI1 external
//! flash access, internal FMC config page write, FPGA reset/DONE, MCU jump.

use core::sync::atomic::{AtomicU32, Ordering};

use crate::regs::*;

static TICKS_MS: AtomicU32 = AtomicU32::new(0);

const PC13_FPGA_PROGN: u32 = 1 << 13;
const PB11_MUTE_BTN: u32 = 1 << 11;

fn nibble(port: u32, pin: u32, val: u32) {
    let reg = if pin < 8 { port + CRL } else { port + CRH };
    let shift = (pin % 8) * 4;
    modify32(reg, 0xF << shift, val << shift);
}

/// Minimal init. Keeps HSI 8 MHz and holds `PROGRAMN` low at once.
pub fn init() {
    w32(RCC_AHBENR, 0x0000_0055); // DMA1/SRAM/FLITF/CRC
    w32(RCC_APB2ENR, 0x0000_503D); // AFIO, GPIOA..D, SPI1, USART1

    // Output levels before the pin direction is set:
    // PA0 flash /CS high, PA4 high, PA8 soft mute high;
    // PB10 relay off, PB11 pull-up; PC13 PROGRAMN low, PC14 DONE pull-up.
    w32(GPIOA + ODR, 0x0000_0111);
    w32(GPIOB + ODR, 0x0000_0800);
    w32(GPIOC + ODR, 0x0000_4000);

    // PA: PA0/PA4 out, PA5/PA7 SPI1 alt, PA6 MISO in, PA8 soft mute out.
    nibble(GPIOA, 0, 0x3);
    nibble(GPIOA, 4, 0x3);
    nibble(GPIOA, 5, 0xB);
    nibble(GPIOA, 6, 0x4);
    nibble(GPIOA, 7, 0xB);
    nibble(GPIOA, 8, 0x3);
    // PB: PB6 USART1 TX alt, PB7 RX in, PB10 relay out, PB11 button pull-up in.
    nibble(GPIOB, 6, 0xB);
    nibble(GPIOB, 7, 0x4);
    nibble(GPIOB, 10, 0x3);
    nibble(GPIOB, 11, 0x8);
    // PC: LEDs PC6..PC9 out, PC13 PROGRAMN out, PC14 DONE in.
    nibble(GPIOC, 6, 0x3);
    nibble(GPIOC, 7, 0x3);
    nibble(GPIOC, 8, 0x3);
    nibble(GPIOC, 9, 0x3);
    nibble(GPIOC, 13, 0x3);
    nibble(GPIOC, 14, 0x8);

    w32(AFIO_MAPR, 0x14); // USART1 remap to PB6/PB7
    w16(USART1_BRR, 208); // 8 MHz / 38400
    w16(USART1_CR1, 0x200C); // UE | TE | RE

    // SPI1 master, mode 0, MSB first, /2 = 4 MHz, software /CS (PA0).
    w16(SPI1_CR1, 0x0344);

    hold_fpga_reset();
}

pub fn systick_init() {
    w32(SYST_RVR, 1000 - 1); // 8 MHz / 8 = 1 MHz
    w32(SYST_CVR, 0);
    w32(SYST_CSR, 0x3);
    // SAFETY: the loader vector table is in place.
    unsafe { cortex_m::interrupt::enable() }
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

// ---- console (USART1, debug header PB6/PB7) ----

pub fn con_putc(c: u8) {
    while (r16(USART1_SR) & 0x0080) == 0 {}
    w16(USART1_DR, u16::from(c));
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

// ---- LEDs and button ----

/// LEDs on `PC9..PC6`: bit 0 = PC9 (port A green), bit 1 = PC8 (port A red),
/// bit 2 = PC7 (port B green), bit 3 = PC6 (port B red).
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

pub fn mute_button_down() -> bool {
    (r32(GPIOB + IDR) & PB11_MUTE_BTN) == 0
}

// ---- FPGA control ----

pub fn hold_fpga_reset() {
    clr(GPIOC, PC13_FPGA_PROGN);
}

// ---- external SPI flash (W25Q80, 4 KB sectors) ----

#[inline(always)]
fn spi_xfer(b: u8) -> u8 {
    while r16(SPI1_SR) & 2 == 0 {}
    w16(SPI1_DR, u16::from(b));
    while r16(SPI1_SR) & 1 == 0 {}
    r16(SPI1_DR) as u8
}

fn flash_cs_low() {
    clr(GPIOA, 1 << 0);
}

fn flash_cs_high() {
    while r16(SPI1_SR) & 0x80 != 0 {}
    set(GPIOA, 1 << 0);
}

fn flash_addr(addr: u32) {
    spi_xfer((addr >> 16) as u8);
    spi_xfer((addr >> 8) as u8);
    spi_xfer(addr as u8);
}

pub fn flash_jedec() -> u32 {
    flash_cs_low();
    spi_xfer(0x9F);
    let a = spi_xfer(0);
    let b = spi_xfer(0);
    let c = spi_xfer(0);
    flash_cs_high();
    (u32::from(a) << 16) | (u32::from(b) << 8) | u32::from(c)
}

fn flash_status() -> u8 {
    flash_cs_low();
    spi_xfer(0x05);
    let v = spi_xfer(0);
    flash_cs_high();
    v
}

fn flash_wait(timeout: u32) -> bool {
    for _ in 0..timeout {
        if flash_status() & 1 == 0 {
            return true;
        }
    }
    false
}

fn flash_wren() {
    flash_cs_low();
    spi_xfer(0x06);
    flash_cs_high();
}

pub fn flash_read_sector(sector: u32, buf: &mut [u8; 4096]) {
    flash_cs_low();
    spi_xfer(0x03);
    flash_addr(sector * 4096);
    for b in buf.iter_mut() {
        *b = spi_xfer(0);
    }
    flash_cs_high();
}

pub fn flash_write_sector(sector: u32, buf: &[u8; 4096]) -> bool {
    let addr = sector * 4096;
    flash_wren();
    flash_cs_low();
    spi_xfer(0x20); // 4 KB sector erase
    flash_addr(addr);
    flash_cs_high();
    if !flash_wait(800_000) {
        return false;
    }
    for p in 0..16usize {
        let off = p * 256;
        flash_wren();
        flash_cs_low();
        spi_xfer(0x02); // page program
        flash_addr(addr + off as u32);
        for &b in &buf[off..off + 256] {
            spi_xfer(b);
        }
        flash_cs_high();
        if !flash_wait(100_000) {
            return false;
        }
    }
    true
}

// ---- internal MCU flash (read only) ----

pub fn int_read(addr: u32, out: &mut [u8]) -> bool {
    let end = match (addr as usize).checked_add(out.len()) {
        Some(e) => e,
        None => return false,
    };
    if addr < 0x0800_0000 || end > 0x0804_0000 {
        return false;
    }
    // SAFETY: main flash is memory mapped and read-only here.
    unsafe { core::ptr::copy_nonoverlapping(addr as *const u8, out.as_mut_ptr(), out.len()) };
    true
}

/// Leave the loader and start an MCU slot: VTOR = slot base, MSP = SP, branch to Reset.
pub fn jump(base: u32, sp: u32, entry: u32) -> ! {
    // SAFETY: interrupts are off, the slot image has been checked by s32-boot.
    unsafe {
        core::arch::asm!("cpsid i", options(nomem, nostack));
    }
    // Leave SysTick off, as on a real reset (the stock app does not stop it).
    w32(SYST_CSR, 0);
    unsafe {
        core::ptr::write_volatile(SCB_VTOR as *mut u32, base);
        core::arch::asm!("dsb", "isb", options(nomem, nostack));
        core::arch::asm!("msr msp, {sp}", "bx {entry}", sp = in(reg) sp, entry = in(reg) entry, options(noreturn));
    }
}
