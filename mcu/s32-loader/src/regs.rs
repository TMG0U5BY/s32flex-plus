// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Minimal MMIO helpers and GD32F303 register addresses for the loader.

#[inline(always)]
pub fn r32(addr: u32) -> u32 {
    // SAFETY: fixed, word-aligned peripheral register.
    unsafe { core::ptr::read_volatile(addr as *const u32) }
}

#[inline(always)]
pub fn w32(addr: u32, val: u32) {
    // SAFETY: fixed, word-aligned peripheral register.
    unsafe { core::ptr::write_volatile(addr as *mut u32, val) }
}

#[inline(always)]
pub fn r16(addr: u32) -> u16 {
    // SAFETY: fixed, halfword-aligned peripheral register.
    unsafe { core::ptr::read_volatile(addr as *const u16) }
}

#[inline(always)]
pub fn w16(addr: u32, val: u16) {
    // SAFETY: fixed, halfword-aligned peripheral register.
    unsafe { core::ptr::write_volatile(addr as *mut u16, val) }
}

#[inline(always)]
pub fn modify32(addr: u32, clear: u32, set_bits: u32) {
    w32(addr, (r32(addr) & !clear) | set_bits);
}

pub const RCC_AHBENR: u32 = 0x4002_1014;
pub const RCC_APB2ENR: u32 = 0x4002_1018;

pub const GPIOA: u32 = 0x4001_0800;
pub const GPIOB: u32 = 0x4001_0C00;
pub const GPIOC: u32 = 0x4001_1000;
pub const AFIO_MAPR: u32 = 0x4001_0004;

pub const CRL: u32 = 0x00;
pub const CRH: u32 = 0x04;
pub const IDR: u32 = 0x08;
pub const ODR: u32 = 0x0C;
pub const BSRR: u32 = 0x10;
pub const BRR: u32 = 0x14;

#[inline(always)]
pub fn set(port: u32, mask: u32) {
    w32(port + BSRR, mask);
}

#[inline(always)]
pub fn clr(port: u32, mask: u32) {
    w32(port + BRR, mask);
}

pub const SPI1_CR1: u32 = 0x4001_3000;
pub const SPI1_SR: u32 = 0x4001_3008;
pub const SPI1_DR: u32 = 0x4001_300C;

pub const USART1_SR: u32 = 0x4001_3800;
pub const USART1_DR: u32 = 0x4001_3804;
pub const USART1_BRR: u32 = 0x4001_3808;
pub const USART1_CR1: u32 = 0x4001_380C;

pub const SYST_CSR: u32 = 0xE000_E010;
pub const SYST_RVR: u32 = 0xE000_E014;
pub const SYST_CVR: u32 = 0xE000_E018;
pub const SCB_VTOR: u32 = 0xE000_ED08;
