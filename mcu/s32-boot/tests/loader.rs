// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
use std::cmp::min;

use s32_boot::crc::WordCrc;
use s32_boot::image::{mcu_crc_mem, MCU_MARKER, MCU_TAG};
use s32_boot::layout::*;
use s32_boot::loader::{bitstream_base_sector, detect_at_zero, select_mode};
use s32_boot::{InternalFlash, SectorFlash, SECTOR};

const BASE_SP: u32 = 0x2000_8000;

struct MemExt {
    sectors: Vec<[u8; SECTOR]>,
    writes: u32,
    fail_after: Option<u32>,
}

impl SectorFlash for MemExt {
    fn read_sector(&mut self, sector: u32, buf: &mut [u8; SECTOR]) {
        match self.sectors.get(sector as usize) {
            Some(s) => *buf = *s,
            None => *buf = [0xFF; SECTOR],
        }
    }
    fn write_sector(&mut self, sector: u32, buf: &[u8; SECTOR]) -> bool {
        if let Some(limit) = self.fail_after {
            if self.writes >= limit {
                return false;
            }
        }
        self.sectors[sector as usize] = *buf;
        self.writes += 1;
        true
    }
}

struct MemInt {
    bytes: Vec<u8>,
}

impl InternalFlash for MemInt {
    fn read(&mut self, addr: u32, out: &mut [u8]) -> bool {
        if addr < INT_BASE {
            return false;
        }
        let off = (addr - INT_BASE) as usize;
        if off + out.len() > self.bytes.len() {
            return false;
        }
        out.copy_from_slice(&self.bytes[off..off + out.len()]);
        true
    }
}

fn record_crc(rec: &[u8]) -> u32 {
    let mut c = WordCrc::new();
    c.update(rec);
    c.finish(0xFF)
}

fn make_bitstream(mode: Mode) -> Vec<u8> {
    let len = mode.bitstream_len() as usize;
    let mut r = Vec::with_capacity(4 + len);
    r.extend_from_slice(&mode.bitstream_len().to_be_bytes());
    let seed = (mode as u8).wrapping_mul(0x5A).wrapping_add(1);
    for i in 0..len {
        let x = (i as u32).wrapping_mul(2_654_435_761);
        r.push((x >> 13) as u8 ^ seed);
    }
    r
}

fn make_mcu(mode: Mode) -> Vec<u8> {
    let base = mode.mcu_base();
    let size = mode.mcu_size() as usize;
    let extent: u32 = match mode {
        Mode::SoundGrid => 0x11800,
        Mode::Aoip => 0xB800,
    };
    let mut img = vec![0xFFu8; size];
    for i in 0x2C..extent as usize {
        let x = (i as u32).wrapping_mul(40_503);
        img[i] = (x >> 7) as u8 ^ (mode as u8).wrapping_mul(0x33);
    }
    img[..4].copy_from_slice(&BASE_SP.to_le_bytes());
    img[4..8].copy_from_slice(&(base + 0x100).to_le_bytes());
    img[0x1C..0x20].copy_from_slice(b"S32 ");
    img[0x20..0x24].copy_from_slice(&extent.to_le_bytes());
    img[0x28..0x2C].copy_from_slice(&MCU_MARKER.to_le_bytes());
    let crc = mcu_crc_mem(&img, MCU_TAG, MCU_MARKER).unwrap();
    img[0x24..0x28].copy_from_slice(&crc.to_le_bytes());
    img
}

fn place_bitstream(ext: &mut MemExt, base_sector: u32, rec: &[u8]) {
    let need = (rec.len() + SECTOR - 1) / SECTOR;
    for s in 0..need {
        let mut sec = [0xFFu8; SECTOR];
        let off = s * SECTOR;
        let n = min(SECTOR, rec.len() - off);
        sec[..n].copy_from_slice(&rec[off..off + n]);
        ext.sectors[base_sector as usize + s] = sec;
    }
}

fn place_mcu(int: &mut MemInt, mode: Mode, img: &[u8]) {
    let off = (mode.mcu_base() - INT_BASE) as usize;
    int.bytes[off..off + img.len()].copy_from_slice(img);
}

/// Build flash with SoundGrid at offset 0 and AoIP after it, plus both MCU slots.
/// Returns (ext, int, sg record, aoip record, record CRCs indexed by Mode).
fn setup() -> (MemExt, MemInt, Vec<u8>, Vec<u8>, [u32; 2]) {
    let sg = make_bitstream(Mode::SoundGrid);
    let aoip = make_bitstream(Mode::Aoip);
    let mut ext = MemExt { sectors: vec![[0xFF; SECTOR]; EXT_SECTORS as usize], writes: 0, fail_after: None };
    place_bitstream(&mut ext, 0, &sg);
    place_bitstream(&mut ext, Mode::SoundGrid.bitstream_sectors(), &aoip);
    let mut int = MemInt { bytes: vec![0xFF; 256 * 1024] };
    place_mcu(&mut int, Mode::Aoip, &make_mcu(Mode::Aoip));
    place_mcu(&mut int, Mode::SoundGrid, &make_mcu(Mode::SoundGrid));
    let crcs = [record_crc(&sg), record_crc(&aoip)];
    (ext, int, sg, aoip, crcs)
}

fn assert_area(ext: &MemExt, base_sector: u32, rec: &[u8]) {
    let need = (rec.len() + SECTOR - 1) / SECTOR;
    for s in 0..need {
        let mut want = [0xFFu8; SECTOR];
        let off = s * SECTOR;
        let n = min(SECTOR, rec.len() - off);
        want[..n].copy_from_slice(&rec[off..off + n]);
        assert_eq!(ext.sectors[base_sector as usize + s], want, "sector +{s} at base {base_sector}");
    }
}

#[test]
fn layout_constants() {
    assert_eq!(Mode::SoundGrid.bitstream_sectors(), 88);
    assert_eq!(Mode::Aoip.bitstream_sectors(), 66);
    assert_eq!(Mode::SoundGrid.bitstream_sectors() + Mode::Aoip.bitstream_sectors(), BITSTREAM_TOTAL_SECTORS);
    assert_eq!(bitstream_base_sector(Mode::Aoip, Mode::SoundGrid), 66);
    assert_eq!(bitstream_base_sector(Mode::SoundGrid, Mode::Aoip), 88);
    assert_eq!(Mode::SoundGrid.bitstream_crc(), SG_BITSTREAM_CRC);
    assert_eq!(Mode::Aoip.bitstream_crc(), AOIP_BITSTREAM_CRC);
}

#[test]
fn soundgrid_boot_no_swap() {
    let (mut ext, mut int, sg, aoip, crcs) = setup();
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);

    let plan = select_mode(&mut ext, &mut int, Mode::SoundGrid, crcs, &mut b1, &mut b2).unwrap();
    assert_eq!(plan.mode, Mode::SoundGrid);
    assert!(!plan.swapped);
    assert_eq!(ext.writes, 0);
    assert_eq!(plan.mcu.sp, BASE_SP);
    assert_eq!(plan.mcu.reset, SG_MCU_BASE + 0x100);
    assert_eq!(plan.mcu_base, SG_MCU_BASE);
    assert_area(&ext, 0, &sg);
    assert_area(&ext, 88, &aoip);
}

#[test]
fn switch_to_aoip_and_back() {
    let (mut ext, mut int, sg, aoip, crcs) = setup();
    let before_ext = ext.sectors.clone();
    let before_int = int.bytes.clone();
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);

    let plan = select_mode(&mut ext, &mut int, Mode::Aoip, crcs, &mut b1, &mut b2).unwrap();
    assert_eq!(plan.mode, Mode::Aoip);
    assert!(plan.swapped);
    assert_eq!(ext.writes, 154);
    assert_eq!(plan.mcu.reset, AOIP_MCU_BASE + 0x100);
    assert_eq!(plan.mcu_base, AOIP_MCU_BASE);
    assert_area(&ext, 0, &aoip);
    assert_area(&ext, 66, &sg);
    assert_eq!(detect_at_zero(&mut ext, &mut b1), Some(Mode::Aoip));

    let plan = select_mode(&mut ext, &mut int, Mode::Aoip, crcs, &mut b1, &mut b2).unwrap();
    assert!(!plan.swapped);
    assert_eq!(ext.writes, 154);

    let plan = select_mode(&mut ext, &mut int, Mode::SoundGrid, crcs, &mut b1, &mut b2).unwrap();
    assert_eq!(plan.mode, Mode::SoundGrid);
    assert!(plan.swapped);
    assert_eq!(ext.writes, 308);
    assert_area(&ext, 0, &sg);
    assert_area(&ext, 88, &aoip);
    assert_eq!(ext.sectors, before_ext);
    assert_eq!(int.bytes, before_int);
}

#[test]
fn bad_bitstream_crc_is_rejected() {
    let (mut ext, mut int, _sg, _aoip, crcs) = setup();
    // Flip one byte inside the SoundGrid record, away from the length word.
    ext.sectors[10][100] ^= 0x01;
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
    assert!(select_mode(&mut ext, &mut int, Mode::SoundGrid, crcs, &mut b1, &mut b2).is_none());
    assert_eq!(ext.writes, 0);

    // Swapping to AoIP must also refuse when the SoundGrid record is bad.
    assert!(select_mode(&mut ext, &mut int, Mode::Aoip, crcs, &mut b1, &mut b2).is_none());
    assert_eq!(ext.writes, 0);
}

#[test]
fn bad_second_record_blocks_swap() {
    let (mut ext, mut int, _sg, _aoip, crcs) = setup();
    // Corrupt the AoIP record that sits after SoundGrid.
    ext.sectors[100][50] ^= 0x80;
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
    assert!(select_mode(&mut ext, &mut int, Mode::Aoip, crcs, &mut b1, &mut b2).is_none());
    assert_eq!(ext.writes, 0);
    // SoundGrid is still intact and at offset 0.
    assert!(select_mode(&mut ext, &mut int, Mode::SoundGrid, crcs, &mut b1, &mut b2).is_some());
}

#[test]
fn bad_mcu_slot_stops_no_fallback() {
    let (mut ext, mut int, _sg, _aoip, crcs) = setup();
    let sg_reset = (SG_MCU_BASE - INT_BASE) as usize + 4;
    int.bytes[sg_reset..sg_reset + 4].copy_from_slice(&0u32.to_le_bytes());
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
    // Target SoundGrid is bad: stop. Do not silently boot AoIP.
    assert!(select_mode(&mut ext, &mut int, Mode::SoundGrid, crcs, &mut b1, &mut b2).is_none());
    assert_eq!(ext.writes, 0);
    let aoip_reset = (AOIP_MCU_BASE - INT_BASE) as usize + 4;
    int.bytes[aoip_reset..aoip_reset + 4].copy_from_slice(&0u32.to_le_bytes());
    assert!(select_mode(&mut ext, &mut int, Mode::Aoip, crcs, &mut b1, &mut b2).is_none());
    assert_eq!(ext.writes, 0);
}

#[test]
fn bad_sp_is_rejected() {
    let (mut ext, mut int, _sg, _aoip, crcs) = setup();
    let sg_sp = (SG_MCU_BASE - INT_BASE) as usize;
    int.bytes[sg_sp..sg_sp + 4].copy_from_slice(&0x2000_8004u32.to_le_bytes()); // not 8-byte aligned
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
    assert!(select_mode(&mut ext, &mut int, Mode::SoundGrid, crcs, &mut b1, &mut b2).is_none());
}

#[test]
fn swap_failure_returns_none() {
    let (mut ext, mut int, _sg, _aoip, crcs) = setup();
    let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
    ext.fail_after = Some(10);
    assert!(select_mode(&mut ext, &mut int, Mode::Aoip, crcs, &mut b1, &mut b2).is_none());
    assert_eq!(ext.writes, 10);
}
