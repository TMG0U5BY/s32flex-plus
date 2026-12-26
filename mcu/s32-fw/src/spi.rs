// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! 4.5 MHz SPI1 master for MCU <-> FPGA communication (Mode 0, MSB first, /CS PC0).
//! PC1 (MCU_PLL_nCS) stays high: CS2000-CP is configured exclusively by the FPGA.

use crate::regs::*;
use s32_core::fpga::SpiBus;

#[inline(always)]
fn xfer(b: u8) -> u8 {
    while r16(SPI1_SR) & 2 == 0 {}
    w16(SPI1_DR, u16::from(b));
    while r16(SPI1_SR) & 1 == 0 {}
    r16(SPI1_DR) as u8
}

#[inline(always)]
fn cs_low() {
    clr(GPIOC, 1); // PC0 low
}

#[inline(always)]
fn cs_high() {
    while r16(SPI1_SR) & 0x80 != 0 {} // BSY
    set(GPIOC, 1); // PC0 high
}

#[inline(always)]
fn send_hdr(write: bool, addr: u16) {
    let hdr = ((u16::from(write)) << 15) | (addr & 0x7FFF);
    xfer((hdr >> 8) as u8);
    xfer(hdr as u8);
    xfer(0x00); // 1 dummy byte = 1.78 us @ 4.5 MHz (178 cycles @ 100 MHz FPGA SPI domain)
}

pub struct CompactSpi;

impl CompactSpi {
    pub const fn new() -> Self {
        Self
    }

    /// PA5 SCK / PA7 MOSI alternate push-pull, PA6 MISO input; 72 MHz / 16 = 4.5 MHz.
    pub fn init(&mut self) {
        set(GPIOC, 3);    // PC0 /CS high, PC1 (unused MCU_PLL_nCS) high
        set(GPIOA, 0x11); // PA0 flash /CS high, PA4 high
        w16(SPI1_CR1, 0);
        w32(GPIOA + CRL, (r32(GPIOA + CRL) & 0x000F_FFFF) | 0xB4B0_0000);
        // MSTR(2)=1, BR[5:3]=011 (/16 = 4.5 MHz), SPE(6)=1, SSI(8)=1, SSM(9)=1 => 0x035C
        w16(SPI1_CR1, 0x035C);
    }
}

impl SpiBus for CompactSpi {
    fn read32(&mut self, addr: u16) -> u32 {
        cs_low();
        send_hdr(false, addr);
        let v = u32::from_be_bytes([xfer(0), xfer(0), xfer(0), xfer(0)]);
        cs_high();
        v
    }

    fn write32(&mut self, addr: u16, val: u32) {
        cs_low();
        send_hdr(true, addr);
        for b in val.to_be_bytes() {
            xfer(b);
        }
        cs_high();
    }

    fn read_words(&mut self, start_addr: u16, out: &mut [u32]) {
        if out.is_empty() {
            return;
        }
        cs_low();
        send_hdr(false, start_addr);
        for slot in out.iter_mut() {
            *slot = u32::from_be_bytes([xfer(0), xfer(0), xfer(0), xfer(0)]);
        }
        cs_high();
    }

    fn write_words(&mut self, start_addr: u16, data: &[u32]) {
        if data.is_empty() {
            return;
        }
        cs_low();
        send_hdr(true, start_addr);
        for &w in data {
            for b in w.to_be_bytes() {
                xfer(b);
            }
        }
        cs_high();
    }

    fn read_bytes(&mut self, start_addr: u16, out: &mut [u8]) {
        if out.is_empty() {
            return;
        }
        cs_low();
        send_hdr(false, start_addr);
        for b in out.iter_mut() {
            *b = xfer(0);
        }
        cs_high();
    }

    fn write_bytes(&mut self, start_addr: u16, data: &[u8]) {
        if data.is_empty() {
            return;
        }
        cs_low();
        send_hdr(true, start_addr);
        for &b in data {
            xfer(b);
        }
        cs_high();
    }
}
