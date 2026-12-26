// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! S32 boot loader helpers.
//!
//! The external SPI flash is only 1 MB. Two bitstream areas (SoundGrid and AoIP)
//! sit next to each other and swap places in place so the selected one is at
//! offset 0 for the ECP5. Sectors are 4 KB (W25Q80).

#![cfg_attr(not(test), no_std)]

pub mod archive;
pub mod crc;
pub mod image;
pub mod layout;
pub mod loader;
pub mod picker;

pub const SECTOR: usize = 4096;

/// Read access to internal MCU flash. The loader never writes internal flash.
pub trait InternalFlash {
    fn read(&mut self, addr: u32, out: &mut [u8]) -> bool;
}

/// Minimal sector access to the external SPI flash.
pub trait SectorFlash {
    /// Read one 4 KB sector into `buf`.
    fn read_sector(&mut self, sector: u32, buf: &mut [u8; SECTOR]);
    /// Erase one 4 KB sector, then program `buf` into it. True on success.
    fn write_sector(&mut self, sector: u32, buf: &[u8; SECTOR]) -> bool;
}

fn gcd(mut a: u32, mut b: u32) -> u32 {
    while b != 0 {
        let t = a % b;
        a = b;
        b = t;
    }
    a
}

/// Swap two adjacent areas in place: `[A (a sectors), B (b sectors)]` becomes
/// `[B, A]`, starting at `base_sector`.
///
/// Uses the cycle (juggling) rotation with `buf1` as the carry buffer and `buf2`
/// to save the sector that is about to be erased. Every sector is erased and
/// programmed once. Returns false on the first failed sector write.
pub fn swap_areas<F: SectorFlash>(
    flash: &mut F,
    base_sector: u32,
    a: u32,
    b: u32,
    buf1: &mut [u8; SECTOR],
    buf2: &mut [u8; SECTOR],
) -> bool {
    if a == 0 || b == 0 {
        return true;
    }
    let n = a + b;
    let g = gcd(n, b);
    for start in 0..g {
        flash.read_sector(base_sector + start, buf1);
        let mut cur = start;
        loop {
            // Sector `cur` moves to `cur + b (mod n)`.
            let next = (cur + b) % n;
            if next == start {
                if !flash.write_sector(base_sector + start, buf1) {
                    return false;
                }
                break;
            }
            flash.read_sector(base_sector + next, buf2);
            if !flash.write_sector(base_sector + next, buf1) {
                return false;
            }
            core::mem::swap(buf1, buf2);
            cur = next;
        }
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    struct MemFlash {
        sectors: Vec<[u8; SECTOR]>,
        writes: u32,
        fail_after: Option<u32>,
    }

    impl MemFlash {
        fn new(count: u32) -> Self {
            Self { sectors: vec![[0xFF; SECTOR]; count as usize], writes: 0, fail_after: None }
        }
    }

    impl SectorFlash for MemFlash {
        fn read_sector(&mut self, sector: u32, buf: &mut [u8; SECTOR]) {
            *buf = self.sectors[sector as usize];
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

    fn pat(tag: u8, i: usize) -> u8 {
        (i as u8).wrapping_mul(37).wrapping_add(tag.wrapping_mul(11))
    }

    fn fill_sector(s: &mut [u8; SECTOR], tag: u8) {
        for (i, b) in s.iter_mut().enumerate() {
            *b = pat(tag, i);
        }
    }

    fn check(flash: &MemFlash, base: u32, a: u32, b: u32) {
        let n = a + b;
        for j in 0..n {
            let old_idx = (j + a) % n;
            let want_tag = if old_idx < a { 0x10 + old_idx as u8 } else { 0x80 + (old_idx - a) as u8 };
            let mut want = [0u8; SECTOR];
            fill_sector(&mut want, want_tag);
            assert_eq!(flash.sectors[(base + j) as usize], want, "sector j={j} a={a} b={b}");
        }
    }

    #[test]
    fn small_unequal() {
        let mut f = MemFlash::new(6);
        for s in 0..5u32 {
            let tag = if s < 2 { 0x10 + s as u8 } else { 0x80 + (s - 2) as u8 };
            fill_sector(&mut f.sectors[(1 + s) as usize], tag);
        }
        let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
        assert!(swap_areas(&mut f, 1, 2, 3, &mut b1, &mut b2));
        check(&f, 1, 2, 3);
        assert_eq!(f.writes, 5);
    }

    #[test]
    fn equal_sizes() {
        let mut f = MemFlash::new(10);
        for s in 0..8u32 {
            let tag = if s < 4 { 0x10 + s as u8 } else { 0x80 + (s - 4) as u8 };
            fill_sector(&mut f.sectors[(1 + s) as usize], tag);
        }
        let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
        assert!(swap_areas(&mut f, 1, 4, 4, &mut b1, &mut b2));
        check(&f, 1, 4, 4);
        assert_eq!(f.writes, 8);
    }

    #[test]
    fn one_sector_side() {
        for (a, b) in [(1u32, 1u32), (1, 7), (7, 1)] {
            let mut f = MemFlash::new(a + b + 2);
            for s in 0..(a + b) {
                let tag = if s < a { 0x10 + s as u8 } else { 0x80 + (s - a) as u8 };
                fill_sector(&mut f.sectors[(1 + s) as usize], tag);
            }
            let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
            assert!(swap_areas(&mut f, 1, a, b, &mut b1, &mut b2), "a={a} b={b}");
            check(&f, 1, a, b);
            assert_eq!(f.writes, a + b);
        }
    }

    #[test]
    fn real_bitstream_sizes() {
        // SoundGrid 88 sectors + AoIP 66 sectors = 154 sectors.
        let (a, b) = (88u32, 66u32);
        let mut f = MemFlash::new(a + b + 2);
        for s in 0..(a + b) {
            let tag = if s < a { 0x10 + (s % 64) as u8 } else { 0x80 + ((s - a) % 64) as u8 };
            fill_sector(&mut f.sectors[(1 + s) as usize], tag);
        }
        // Make sector ids unique enough: check by copying expected before swap.
        let before: Vec<[u8; SECTOR]> = f.sectors.clone();
        let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
        assert!(swap_areas(&mut f, 1, a, b, &mut b1, &mut b2));
        for j in 0..(a + b) {
            let src = if j < b { 1 + a + j } else { 1 + (j - b) };
            assert_eq!(f.sectors[(1 + j) as usize], before[src as usize], "j={j}");
        }
        // And a second swap brings it back.
        assert!(swap_areas(&mut f, 1, b, a, &mut b1, &mut b2));
        assert_eq!(f.sectors, before);
        assert_eq!(f.writes, 2 * (a + b));
    }

    #[test]
    fn failure_stops() {
        let mut f = MemFlash::new(5);
        f.fail_after = Some(2);
        let (mut b1, mut b2) = ([0u8; SECTOR], [0u8; SECTOR]);
        assert!(!swap_areas(&mut f, 0, 2, 3, &mut b1, &mut b2));
        assert_eq!(f.writes, 2);
    }
}
