// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! STM32/GD32-style CRC32 (poly 0x04C11DB7, init 0xFFFFFFFF, no final xor,
//! little-endian 32-bit words). Matches `tools/mcu_image.py:mcu_crc`.

#[derive(Clone)]
pub struct WordCrc {
    state: u32,
    tail: [u8; 4],
    tail_len: usize,
}

impl WordCrc {
    pub const fn new() -> Self {
        Self { state: 0xFFFF_FFFF, tail: [0; 4], tail_len: 0 }
    }

    pub fn update(&mut self, data: &[u8]) {
        for &b in data {
            self.tail[self.tail_len] = b;
            self.tail_len += 1;
            if self.tail_len == 4 {
                let w = u32::from_le_bytes(self.tail);
                self.word(w);
                self.tail_len = 0;
            }
        }
    }

    fn word(&mut self, w: u32) {
        let mut c = self.state ^ w;
        for _ in 0..32 {
            c = if c & 0x8000_0000 != 0 { (c << 1) ^ 0x04C1_1DB7 } else { c << 1 };
        }
        self.state = c;
    }

    /// Pad a partial word with `pad` bytes and return the CRC.
    pub fn finish(mut self, pad: u8) -> u32 {
        if self.tail_len > 0 {
            for i in self.tail_len..4 {
                self.tail[i] = pad;
            }
            let w = u32::from_le_bytes(self.tail);
            self.word(w);
        }
        self.state
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn known_vectors() {
        let mut c = WordCrc::new();
        c.update(&[1, 2, 3, 4, 5, 6, 7, 8]);
        assert_eq!(c.finish(0), 0xA314_1BDA);

        let mut c = WordCrc::new();
        c.update(b"abc");
        assert_eq!(c.finish(0xFF), 0x6E40_26EC);

        let mut c = WordCrc::new();
        for chunk in (0u8..32).collect::<Vec<_>>().chunks(5) {
            c.update(chunk);
        }
        assert_eq!(c.finish(0), 0x6369_9701);
    }
}
