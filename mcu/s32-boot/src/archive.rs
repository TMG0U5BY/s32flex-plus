// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! 4 MB flash layout with three archive slots and a copy-to-boot area.
//!
//! Mode order: SoundGrid, AoIP, Stock AES50.
//!
//! | Area            | Offset    | Sectors | Size    |
//! |-----------------|-----------|---------|---------|
//! | boot copy       | 0x000000  | 0x90    | 0x90000 |
//! | SoundGrid slot  | 0x090000  | 0x51    | 0x51000 |
//! | AoIP slot      | 0x0E1000  | 0x90    | 0x90000 |
//! | Stock slot      | 0x171000  | 0x90    | 0x90000 |
//!
//! The selected archive record is copied to offset 0 (the ECP5 always boots from
//! offset 0). A power loss during a copy only damages the boot copy; the archive
//! stays intact and the next boot copies it again. AoIP's real length and CRC
//! are not known yet: the caller passes the record specs.

use crate::image::{bitstream_len_at, record_crc, validate_mcu, McuInfo};
use crate::layout::{
    AOIP_ARCHIVE_MCU_BASE, AOIP_ARCHIVE_MCU_SIZE, SG_MCU_BASE, SG_MCU_SIZE, STOCK_MCU_BASE, STOCK_MCU_SIZE,
};
use crate::{InternalFlash, SectorFlash, SECTOR};

/// 4 MB flash = 1024 sectors.
pub const FLASH_4M_SECTORS: u32 = 1024;
pub const BOOT_FIRST_SECTOR: u32 = 0;
/// 0x90000 bytes = 144 sectors (fits the largest record: stock 0x8E444 + padding).
pub const BOOT_SECTORS: u32 = 0x90;

#[repr(u32)]
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum Mode3 {
    SoundGrid = 0,
    Aoip = 1,
    Stock = 2,
}

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub struct RecordSpec {
    /// Raw bitstream length (the stored record is 4 + len bytes, padded with 0xFF).
    pub len: u32,
    /// Expected CRC of the stored record.
    pub crc: u32,
}

impl RecordSpec {
    /// 4 KB sectors touched by the record (length word + bitstream).
    pub const fn copy_sectors(&self) -> u32 {
        (self.len + 4 + 4095) / 4096
    }
}

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub struct ArchivePlan {
    pub mode: Mode3,
    /// True if the archive record was copied to offset 0.
    pub copied: bool,
    pub mcu: McuInfo,
    pub mcu_base: u32,
}

impl Mode3 {
    /// Order for the button picker and the archive layout.
    pub const ALL: [Mode3; 3] = [Mode3::SoundGrid, Mode3::Aoip, Mode3::Stock];

    pub const fn index(self) -> usize {
        self as usize
    }

    pub const fn name(self) -> &'static str {
        match self {
            Mode3::SoundGrid => "soundgrid",
            Mode3::Aoip => "aoip",
            Mode3::Stock => "stock",
        }
    }

    pub const fn archive_first_sector(self) -> u32 {
        match self {
            Mode3::SoundGrid => 0x90,
            Mode3::Aoip => 0xE1,
            Mode3::Stock => 0x171,
        }
    }

    pub const fn archive_sectors(self) -> u32 {
        match self {
            Mode3::SoundGrid => 0x51,
            Mode3::Aoip => 0x90,
            Mode3::Stock => 0x90,
        }
    }

    pub const fn mcu_base(self) -> u32 {
        match self {
            Mode3::SoundGrid => SG_MCU_BASE,
            Mode3::Aoip => AOIP_ARCHIVE_MCU_BASE,
            Mode3::Stock => STOCK_MCU_BASE,
        }
    }

    pub const fn mcu_size(self) -> u32 {
        match self {
            Mode3::SoundGrid => SG_MCU_SIZE,
            Mode3::Aoip => AOIP_ARCHIVE_MCU_SIZE,
            Mode3::Stock => STOCK_MCU_SIZE,
        }
    }
}

fn check_record_at<F: SectorFlash>(
    flash: &mut F,
    base_sector: u32,
    spec: RecordSpec,
    buf: &mut [u8; SECTOR],
) -> bool {
    match bitstream_len_at(flash, base_sector, buf) {
        Some(len) if len == spec.len => {}
        _ => return false,
    }
    match record_crc(flash, base_sector, spec.len, buf) {
        Some(crc) => crc == spec.crc,
        None => false,
    }
}

/// Select `target` from the 4 MB archive layout.
///
/// - Checks the target MCU slot and the target archive record (length + CRC)
///   before any flash write.
/// - If the boot copy at offset 0 already matches the target record, no write
///   happens.
/// - Otherwise copies the record sectors from the archive slot to offset 0 and
///   checks the boot copy again.
/// - The archive is never written. A failed copy leaves the archive intact.
pub fn select_archive_mode<F: SectorFlash, I: InternalFlash>(
    flash: &mut F,
    int: &mut I,
    target: Mode3,
    specs: &[RecordSpec; 3],
    buf: &mut [u8; SECTOR],
) -> Option<ArchivePlan> {
    let spec = specs[target.index()];
    let copy_sectors = spec.copy_sectors();
    if copy_sectors == 0 || copy_sectors > target.archive_sectors() || copy_sectors > BOOT_SECTORS {
        return None;
    }
    let mcu = validate_mcu(int, target.mcu_base(), target.mcu_size())?;

    let arch_base = target.archive_first_sector();
    if !check_record_at(flash, arch_base, spec, buf) {
        return None;
    }
    if check_record_at(flash, BOOT_FIRST_SECTOR, spec, buf) {
        return Some(ArchivePlan { mode: target, copied: false, mcu, mcu_base: target.mcu_base() });
    }

    for i in 0..copy_sectors {
        flash.read_sector(arch_base + i, buf);
        if !flash.write_sector(BOOT_FIRST_SECTOR + i, buf) {
            return None;
        }
    }
    if !check_record_at(flash, BOOT_FIRST_SECTOR, spec, buf) {
        return None;
    }
    Some(ArchivePlan { mode: target, copied: true, mcu, mcu_base: target.mcu_base() })
}
