// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Memory map of the dual-protocol boot loader.
//!
//! External SPI flash (1 MB): two bitstream records (length word + raw .bit),
//! adjacent and swapped in place so the selected one is at offset 0:
//! SoundGrid (88 sectors) and AoIP (66 sectors), 154 sectors total.
//! Internal MCU flash (256 KB): loader (blocks 4..6), SoundGrid MCU slot
//! (blocks 18..52), AoIP MCU slot (blocks 58..80).
//! No config page is used.

pub const EXT_SECTOR: usize = 4096;
pub const EXT_SECTORS: u32 = 256;
pub const BITSTREAM_SECTOR: usize = 4096;

pub const MCU_BLOCK: u32 = 2048;
pub const INT_BASE: u32 = 0x0800_0000;
pub const INT_BLOCKS: u32 = 128;

/// Blocks 4..11: loader (`0x08002000..0x08005FFF`).
pub const LOADER_BASE: u32 = 0x0800_2000;
pub const LOADER_BLOCKS: u32 = 8;
/// Blocks 18..57: SoundGrid MCU slot (image uses 18..52), relinked to this base.
pub const SG_MCU_BASE: u32 = 0x0800_9000;
pub const SG_MCU_SIZE: u32 = 0x14000;
/// Blocks 58..126: AoIP MCU slot (image uses 58..80).
pub const AOIP_MCU_BASE: u32 = 0x0801_D000;
pub const AOIP_MCU_SIZE: u32 = 0x22800;
/// Blocks 12..17 are free. Kept for the unused stock/4 MB archive plan tests.
pub const STOCK_MCU_BASE: u32 = 0x0800_6000;
pub const STOCK_MCU_SIZE: u32 = 0x3000;
/// Archive-plan aliases for the AoIP MCU slot.
pub const AOIP_ARCHIVE_MCU_BASE: u32 = AOIP_MCU_BASE;
pub const AOIP_ARCHIVE_MCU_SIZE: u32 = AOIP_MCU_SIZE;

/// Stored bitstream lengths (raw `.bit` bytes).
pub const SG_BITSTREAM_LEN: u32 = 358_317; // record padded -> 88 sectors
pub const AOIP_BITSTREAM_LEN: u32 = 267_195; // 0x41400 record -> 66 sectors

/// CRC of the stored bitstream records (4 + length bytes, padded with 0xFF).
pub const SG_BITSTREAM_CRC: u32 = 0xF9BB_5EDB;
pub const AOIP_BITSTREAM_CRC: u32 = 0xD7CE_5071;

/// Total sectors used by both bitstream areas: 88 + 66 = 154 = 0x9A000 bytes.
pub const BITSTREAM_TOTAL_SECTORS: u32 = 154;

#[repr(u32)]
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum Mode {
    SoundGrid = 0,
    Aoip = 1,
}

impl Mode {
    pub const ALL: [Mode; 2] = [Mode::SoundGrid, Mode::Aoip];

    pub const fn index(self) -> usize {
        self as usize
    }

    pub const fn bitstream_len(self) -> u32 {
        match self {
            Mode::SoundGrid => SG_BITSTREAM_LEN,
            Mode::Aoip => AOIP_BITSTREAM_LEN,
        }
    }

    /// Length word + raw bitstream.
    pub const fn bitstream_record_len(self) -> u32 {
        self.bitstream_len() + 4
    }

    /// Sector count of the padded bitstream area (4 KB sectors).
    pub const fn bitstream_sectors(self) -> u32 {
        (self.bitstream_record_len() + 4095) / 4096
    }

    /// Expected CRC of the stored bitstream record.
    pub const fn bitstream_crc(self) -> u32 {
        match self {
            Mode::SoundGrid => SG_BITSTREAM_CRC,
            Mode::Aoip => AOIP_BITSTREAM_CRC,
        }
    }

    pub const fn mcu_base(self) -> u32 {
        match self {
            Mode::SoundGrid => SG_MCU_BASE,
            Mode::Aoip => AOIP_MCU_BASE,
        }
    }

    pub const fn mcu_size(self) -> u32 {
        match self {
            Mode::SoundGrid => SG_MCU_SIZE,
            Mode::Aoip => AOIP_MCU_SIZE,
        }
    }

    pub const fn name(self) -> &'static str {
        match self {
            Mode::SoundGrid => "soundgrid",
            Mode::Aoip => "aoip",
        }
    }
}
