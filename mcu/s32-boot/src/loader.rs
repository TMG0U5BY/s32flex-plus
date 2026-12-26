// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Boot loader selection.
//!
//! No saved state, no config page, no menu. The target mode is chosen directly
//! at power-on (for example by a button in the loader main). The loader:
//! 1. reads the length word at external flash offset 0 to learn which bitstream
//!    is there;
//! 2. checks the selected bitstream record (length + CRC) and its MCU slot
//!    (SP, Reset inside the slot, tag, marker, extent, CRC);
//! 3. if the selected bitstream is not at offset 0, checks both records and
//!    swaps the two areas in place with `swap_areas`, then checks both records
//!    again;
//! 4. returns the MCU slot base, SP and Reset for the jump.
//!
//! There is no silent fallback: if the selected mode is bad or a write fails,
//! the loader stops and keeps the FPGA in reset.

use crate::image::{bitstream_crc, bitstream_len_at, validate_mcu, McuInfo};
use crate::layout::*;
use crate::{InternalFlash, SectorFlash, SECTOR};

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub struct BootPlan {
    pub mode: Mode,
    /// True if the two bitstream areas were swapped.
    pub swapped: bool,
    pub mcu: McuInfo,
    /// Address to jump to (VTOR = mcu_base, MSP = mcu.sp, entry = mcu.reset).
    pub mcu_base: u32,
}

/// Sector offset of `mode`'s record, given which mode is at offset 0.
pub fn bitstream_base_sector(at_zero: Mode, mode: Mode) -> u32 {
    if at_zero == mode {
        0
    } else {
        at_zero.bitstream_sectors()
    }
}

/// Which mode's bitstream record is at external flash offset 0 (by length word).
pub fn detect_at_zero<F: SectorFlash>(flash: &mut F, buf: &mut [u8; SECTOR]) -> Option<Mode> {
    let len = bitstream_len_at(flash, 0, buf)?;
    for mode in Mode::ALL {
        if mode.bitstream_len() == len {
            return Some(mode);
        }
    }
    None
}

fn check_record<F: SectorFlash>(
    flash: &mut F,
    base_sector: u32,
    mode: Mode,
    expected_crc: u32,
    buf: &mut [u8; SECTOR],
) -> bool {
    match bitstream_len_at(flash, base_sector, buf) {
        Some(len) if len == mode.bitstream_len() => {}
        _ => return false,
    }
    match bitstream_crc(flash, base_sector, mode, buf) {
        Some(crc) => crc == expected_crc,
        None => false,
    }
}

/// Validate and prepare `target`. `record_crcs` holds the expected bitstream
/// record CRC indexed by `Mode::index()` (normally `Mode::bitstream_crc()`).
/// Returns `None` on any validation or flash error; the caller must not jump.
pub fn select_mode<F: SectorFlash, I: InternalFlash>(
    flash: &mut F,
    int: &mut I,
    target: Mode,
    record_crcs: [u32; 2],
    buf1: &mut [u8; SECTOR],
    buf2: &mut [u8; SECTOR],
) -> Option<BootPlan> {
    let at_zero = detect_at_zero(flash, buf1)?;
    // Check the target MCU slot before any flash write. A bad MCU image must
    // not trigger a 154-sector swap.
    let mcu = validate_mcu(int, target.mcu_base(), target.mcu_size())?;
    let swapped;

    if at_zero == target {
        if !check_record(flash, 0, target, record_crcs[target.index()], buf1) {
            return None;
        }
        swapped = false;
    } else {
        let other = at_zero;
        // Both records must be intact before any sector is erased.
        if !check_record(flash, 0, other, record_crcs[other.index()], buf1) {
            return None;
        }
        if !check_record(flash, other.bitstream_sectors(), target, record_crcs[target.index()], buf1) {
            return None;
        }
        if !crate::swap_areas(flash, 0, other.bitstream_sectors(), target.bitstream_sectors(), buf1, buf2) {
            return None;
        }
        // Verify both records after the swap: target at 0, other after it.
        if !check_record(flash, 0, target, record_crcs[target.index()], buf1) {
            return None;
        }
        if !check_record(flash, target.bitstream_sectors(), other, record_crcs[other.index()], buf1) {
            return None;
        }
        swapped = true;
    }

    Some(BootPlan { mode: target, swapped, mcu, mcu_base: target.mcu_base() })
}
