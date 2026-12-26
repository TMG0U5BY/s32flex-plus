// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
use std::cmp::min;

use s32_boot::archive::*;
use s32_boot::crc::WordCrc;
use s32_boot::image::{mcu_crc_mem, MCU_MARKER, MCU_TAG};
use s32_boot::layout::INT_BASE;
use s32_boot::{InternalFlash, SectorFlash, SECTOR};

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

fn make_record(len: u32, seed: u8) -> Vec<u8> {
    let mut r = Vec::with_capacity(4 + len as usize);
    r.extend_from_slice(&len.to_be_bytes());
    for i in 0..len as usize {
        let x = (i as u32).wrapping_mul(2_654_435_761);
        r.push((x >> 13) as u8 ^ seed);
    }
    r
}

fn place_record(ext: &mut MemExt, base_sector: u32, rec: &[u8]) {
    let need = (rec.len() + SECTOR - 1) / SECTOR;
    for s in 0..need {
        let mut sec = [0xFFu8; SECTOR];
        let off = s * SECTOR;
        let n = min(SECTOR, rec.len() - off);
        sec[..n].copy_from_slice(&rec[off..off + n]);
        ext.sectors[base_sector as usize + s] = sec;
    }
}

fn make_mcu(mode: Mode3) -> Vec<u8> {
    let base = mode.mcu_base();
    let size = mode.mcu_size() as usize;
    let extent: u32 = match mode {
        Mode3::SoundGrid => 0x11800,
        Mode3::Aoip => 0x10000,
        Mode3::Stock => 0x2C00,
    };
    let mut img = vec![0xFFu8; size];
    for i in 0x2C..extent as usize {
        let x = (i as u32).wrapping_mul(40_503);
        img[i] = (x >> 7) as u8 ^ (mode as u8).wrapping_mul(0x33);
    }
    img[..4].copy_from_slice(&0x2000_8000u32.to_le_bytes());
    img[4..8].copy_from_slice(&(base + 0x100).to_le_bytes());
    img[0x1C..0x20].copy_from_slice(b"S32 ");
    img[0x20..0x24].copy_from_slice(&extent.to_le_bytes());
    img[0x28..0x2C].copy_from_slice(&MCU_MARKER.to_le_bytes());
    let crc = mcu_crc_mem(&img, MCU_TAG, MCU_MARKER).unwrap();
    img[0x24..0x28].copy_from_slice(&crc.to_le_bytes());
    img
}

struct Fixture {
    ext: MemExt,
    int: MemInt,
    recs: [Vec<u8>; 3],
    specs: [RecordSpec; 3],
}

fn setup() -> Fixture {
    let lens = [5000u32, 9000, 12000]; // SG, AoIP, Stock
    let seeds = [0x11u8, 0x22, 0x33];
    let mut recs = Vec::new();
    let mut specs = [RecordSpec { len: 0, crc: 0 }; 3];
    for i in 0..3 {
        let rec = make_record(lens[i], seeds[i]);
        specs[i] = RecordSpec { len: lens[i], crc: record_crc(&rec) };
        recs.push(rec);
    }
    let mut ext = MemExt { sectors: vec![[0xFF; SECTOR]; FLASH_4M_SECTORS as usize], writes: 0, fail_after: None };
    for mode in Mode3::ALL {
        place_record(&mut ext, mode.archive_first_sector(), &recs[mode.index()]);
    }
    let mut int = MemInt { bytes: vec![0xFF; 256 * 1024] };
    for mode in Mode3::ALL {
        let img = make_mcu(mode);
        let off = (mode.mcu_base() - INT_BASE) as usize;
        int.bytes[off..off + img.len()].copy_from_slice(&img);
    }
    let recs: [Vec<u8>; 3] = [recs[0].clone(), recs[1].clone(), recs[2].clone()];
    Fixture { ext, int, recs, specs }
}

fn assert_record_at(ext: &MemExt, base_sector: u32, rec: &[u8]) {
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
fn layout_order_and_bounds() {
    assert_eq!(Mode3::ALL, [Mode3::SoundGrid, Mode3::Aoip, Mode3::Stock]);
    assert_eq!(Mode3::SoundGrid.archive_first_sector(), 0x90);
    assert_eq!(Mode3::Aoip.archive_first_sector(), 0xE1);
    assert_eq!(Mode3::Stock.archive_first_sector(), 0x171);
    let mut prev_end = BOOT_FIRST_SECTOR + BOOT_SECTORS;
    for mode in Mode3::ALL {
        assert_eq!(mode.archive_first_sector(), prev_end, "slots must be adjacent");
        prev_end += mode.archive_sectors();
    }
    assert_eq!(prev_end, 0x201);
    assert!(prev_end <= FLASH_4M_SECTORS);
    assert!(RecordSpec { len: 582_720, crc: 0 }.copy_sectors() <= BOOT_SECTORS);
    assert!(RecordSpec { len: 329_298, crc: 0 }.copy_sectors() <= Mode3::SoundGrid.archive_sectors());
}

#[test]
fn copy_soundgrid_then_repeat_does_not_copy() {
    let mut f = setup();
    let archives_before = f.ext.sectors.clone();
    let mut buf = [0u8; SECTOR];

    let plan = select_archive_mode(&mut f.ext, &mut f.int, Mode3::SoundGrid, &f.specs, &mut buf).unwrap();
    assert_eq!(plan.mode, Mode3::SoundGrid);
    assert!(plan.copied);
    assert_eq!(plan.mcu_base, Mode3::SoundGrid.mcu_base());
    assert_eq!(f.ext.writes, 2);
    assert_record_at(&f.ext, 0, &f.recs[Mode3::SoundGrid.index()]);
    for mode in Mode3::ALL {
        assert_record_at(&f.ext, mode.archive_first_sector(), &f.recs[mode.index()]);
    }

    let plan = select_archive_mode(&mut f.ext, &mut f.int, Mode3::SoundGrid, &f.specs, &mut buf).unwrap();
    assert!(!plan.copied);
    assert_eq!(f.ext.writes, 2);
    // Archives untouched.
    for i in 0x90..0x201usize {
        assert_eq!(f.ext.sectors[i], archives_before[i]);
    }
}

#[test]
fn switch_order_sg_aoip_stock_sg() {
    let mut f = setup();
    let archives_before: Vec<[u8; SECTOR]> = f.ext.sectors[0x90..0x201].to_vec();
    let mut buf = [0u8; SECTOR];

    let plan = select_archive_mode(&mut f.ext, &mut f.int, Mode3::Aoip, &f.specs, &mut buf).unwrap();
    assert!(plan.copied);
    assert_eq!(plan.mcu_base, 0x0801_D000);
    assert_eq!(f.ext.writes, 3);
    assert_record_at(&f.ext, 0, &f.recs[Mode3::Aoip.index()]);

    let plan = select_archive_mode(&mut f.ext, &mut f.int, Mode3::Stock, &f.specs, &mut buf).unwrap();
    assert!(plan.copied);
    assert_eq!(plan.mcu_base, 0x0800_6000);
    assert_eq!(f.ext.writes, 6);
    assert_record_at(&f.ext, 0, &f.recs[Mode3::Stock.index()]);

    let plan = select_archive_mode(&mut f.ext, &mut f.int, Mode3::SoundGrid, &f.specs, &mut buf).unwrap();
    assert!(plan.copied);
    assert_eq!(plan.mcu_base, 0x0800_9000);
    assert_eq!(f.ext.writes, 8);
    assert_record_at(&f.ext, 0, &f.recs[Mode3::SoundGrid.index()]);

    for (i, sec) in f.ext.sectors[0x90..0x201].iter().enumerate() {
        assert_eq!(*sec, archives_before[i], "archive sector {i}");
    }
}

#[test]
fn bad_archive_rejected_without_write() {
    let mut f = setup();
    let boot_before = f.ext.sectors[0];
    f.ext.sectors[Mode3::SoundGrid.archive_first_sector() as usize + 1][100] ^= 0x01;
    let mut buf = [0u8; SECTOR];
    assert!(select_archive_mode(&mut f.ext, &mut f.int, Mode3::SoundGrid, &f.specs, &mut buf).is_none());
    assert_eq!(f.ext.writes, 0);
    assert_eq!(f.ext.sectors[0], boot_before);
}

#[test]
fn bad_mcu_rejected_without_copy() {
    let mut f = setup();
    let aoip_reset = (Mode3::Aoip.mcu_base() - INT_BASE) as usize + 4;
    f.int.bytes[aoip_reset..aoip_reset + 4].copy_from_slice(&0u32.to_le_bytes());
    let mut buf = [0u8; SECTOR];
    assert!(select_archive_mode(&mut f.ext, &mut f.int, Mode3::Aoip, &f.specs, &mut buf).is_none());
    assert_eq!(f.ext.writes, 0);
}

#[test]
fn power_loss_during_copy_keeps_archive_and_recovers() {
    let mut f = setup();
    let mut buf = [0u8; SECTOR];
    // Boot SoundGrid first so the boot copy differs from AoIP.
    select_archive_mode(&mut f.ext, &mut f.int, Mode3::SoundGrid, &f.specs, &mut buf).unwrap();
    let archives_before: Vec<[u8; SECTOR]> = f.ext.sectors[0x90..0x201].to_vec();

    // Fail during the AoIP copy (3 sectors).
    f.ext.fail_after = Some(f.ext.writes + 1);
    assert!(select_archive_mode(&mut f.ext, &mut f.int, Mode3::Aoip, &f.specs, &mut buf).is_none());
    // Archives are intact.
    for (i, sec) in f.ext.sectors[0x90..0x201].iter().enumerate() {
        assert_eq!(*sec, archives_before[i], "archive sector {i} after failed copy");
    }
    // Boot copy is damaged: selecting AoIP again fails on the archive check? No:
    // the archive is valid, so the next call copies again and succeeds.
    f.ext.fail_after = None;
    let plan = select_archive_mode(&mut f.ext, &mut f.int, Mode3::Aoip, &f.specs, &mut buf).unwrap();
    assert!(plan.copied);
    assert_record_at(&f.ext, 0, &f.recs[Mode3::Aoip.index()]);
}
