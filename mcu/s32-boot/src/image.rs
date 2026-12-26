// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Image checks for the two MCU slots and the two bitstream records.

use core::cmp::min;

use crate::crc::WordCrc;
use crate::layout::Mode;
use crate::{InternalFlash, SectorFlash, SECTOR};

pub const MCU_TAG: u32 = u32::from_le_bytes(*b"S32 ");
pub const MCU_MARKER: u32 = 0x5A54_7962; // "byTZ"
pub const MCU_TAG_OFF: usize = 0x1C;
pub const MCU_LEN_OFF: usize = 0x20;
pub const MCU_CRC_OFF: usize = 0x24;
pub const MCU_MARKER_OFF: usize = 0x28;
const MCU_MIN_EXTENT: u32 = 0x2C;

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub struct McuInfo {
    pub sp: u32,
    pub reset: u32,
    /// Image extent covered by the CRC (bytes).
    pub extent: u32,
    pub crc: u32,
}

fn le_u32(b: &[u8], off: usize) -> u32 {
    u32::from_le_bytes([b[off], b[off + 1], b[off + 2], b[off + 3]])
}

/// MCU image CRC over a plain in-memory image (same as `mcu_image.py`).
pub fn mcu_crc_mem(image: &[u8], tag_word: u32, marker_word: u32) -> Option<u32> {
    if image.len() < MCU_MIN_EXTENT as usize {
        return None;
    }
    let extent = le_u32(image, MCU_LEN_OFF);
    let end = (extent + 3) & !3;
    if extent < MCU_MIN_EXTENT || end as usize > image.len() {
        return None;
    }
    let mut crc = WordCrc::new();
    crc.update(&image[..0x20]);
    crc.update(&tag_word.to_le_bytes());
    crc.update(&marker_word.to_le_bytes());
    crc.update(&image[0x28..end as usize]);
    Some(crc.finish(0))
}

/// Validate one MCU slot: SP, Reset inside the slot, tag, marker, extent and CRC.
/// Streams the image from internal flash; does not hold the whole slot in RAM.
pub fn validate_mcu(int: &mut impl InternalFlash, base: u32, size: u32) -> Option<McuInfo> {
    let mut head = [0u8; 0x2C];
    if !int.read(base, &mut head) {
        return None;
    }
    let sp = le_u32(&head, 0);
    let reset = le_u32(&head, 4);
    let tag = le_u32(&head, MCU_TAG_OFF);
    let extent = le_u32(&head, MCU_LEN_OFF);
    let stored_crc = le_u32(&head, MCU_CRC_OFF);
    let marker = le_u32(&head, MCU_MARKER_OFF);

    if sp <= 0x2000_0000 || sp > 0x2000_C000 || sp & 7 != 0 {
        return None;
    }
    if tag != MCU_TAG || marker != MCU_MARKER {
        return None;
    }
    let end = (extent + 3) & !3;
    if extent < MCU_MIN_EXTENT || end > size {
        return None;
    }
    if reset < base || reset >= base.saturating_add(size) {
        return None;
    }

    let mut crc = WordCrc::new();
    crc.update(&head[..0x20]);
    crc.update(&head[MCU_TAG_OFF..MCU_TAG_OFF + 4]);
    crc.update(&marker.to_le_bytes());
    let mut off = 0x28u32;
    let mut chunk = [0u8; 512];
    while off < end {
        let n = min(chunk.len() as u32, end - off) as usize;
        if !int.read(base + off, &mut chunk[..n]) {
            return None;
        }
        crc.update(&chunk[..n]);
        off += n as u32;
    }
    let calc_crc = crc.finish(0);
    if calc_crc != stored_crc {
        return None;
    }
    Some(McuInfo { sp, reset, extent, crc: stored_crc })
}

/// Big-endian length word at the start of a stored bitstream record.
pub fn bitstream_len_at<F: SectorFlash>(
    flash: &mut F,
    base_sector: u32,
    buf: &mut [u8; SECTOR],
) -> Option<u32> {
    flash.read_sector(base_sector, buf);
    Some(u32::from_be_bytes([buf[0], buf[1], buf[2], buf[3]]))
}

/// CRC of the first `record_len` bytes of a stored bitstream record (4 + bitstream
/// length, padded with 0xFF to a 4-byte boundary).
pub fn record_crc<F: SectorFlash>(
    flash: &mut F,
    base_sector: u32,
    record_len: u32,
    buf: &mut [u8; SECTOR],
) -> Option<u32> {
    let total = record_len.checked_add(4)?;
    if total > (u32::MAX / SECTOR as u32) * SECTOR as u32 {
        return None;
    }
    let mut crc = WordCrc::new();
    let mut remaining = total;
    let mut sector = base_sector;
    while remaining > 0 {
        flash.read_sector(sector, buf);
        let n = min(remaining, SECTOR as u32) as usize;
        crc.update(&buf[..n]);
        remaining -= n as u32;
        sector += 1;
    }
    Some(crc.finish(0xFF))
}

/// CRC of a stored bitstream record for the 1 MB two-mode layout.
pub fn bitstream_crc<F: SectorFlash>(
    flash: &mut F,
    base_sector: u32,
    mode: Mode,
    buf: &mut [u8; SECTOR],
) -> Option<u32> {
    if mode.bitstream_record_len() > mode.bitstream_sectors() * SECTOR as u32 {
        return None;
    }
    record_crc(flash, base_sector, mode.bitstream_len(), buf)
}
