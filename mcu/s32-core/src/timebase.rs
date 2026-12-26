// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Audio-domain time base.
//!
//! `NodeCore` keeps its clock in microseconds. On the S32 those microseconds are
//! derived from the FPGA `PLL_OUT` (49.152 MHz) tick counter, never from the 12 MHz
//! MCU crystal, so `sample_time`, audio streams and `sync.beacon` share one source.

/// `PLL_OUT` frequency at 48 kHz (`1024 * fs`).
pub const PLL_OUT_HZ: u32 = 49_152_000;
/// `PLL_OUT` ticks per audio sample at 48 kHz.
pub const TICKS_PER_SAMPLE: u32 = 1024;
/// Ticks per 100 ms audio-domain period (one `sync.beacon` interval at 48 kHz).
pub const TICKS_PER_100MS: u64 = 4_915_200;

/// `us = ticks * 125 / 6144` (49.152 MHz = 6144 / 125 ticks per microsecond).
const US_NUM: u32 = 125;
const US_DEN: u32 = 6144;
/// Largest tick delta converted in one 32-bit step (`delta * 125 + rem` must fit `u32`).
const MAX_STEP_TICKS: u64 = ((u32::MAX - US_DEN) / US_NUM) as u64;

/// Exact incremental `PLL_OUT` tick to microsecond converter using only 32-bit division.
#[derive(Clone, Copy, Debug)]
pub struct TickClock {
    base_tick: u64,
    base_us: u64,
    rem: u32,
}

impl TickClock {
    pub const fn new() -> Self {
        Self {
            base_tick: 0,
            base_us: 0,
            rem: 0,
        }
    }

    /// Re-anchor so that `tick` maps to `floor(tick * 125 / 6144)` microseconds.
    pub fn reset(&mut self, tick: u64) {
        self.base_tick = 0;
        self.base_us = 0;
        self.rem = 0;
        self.advance(tick);
    }

    /// Advance to `tick` (monotonic) and return the current microsecond value.
    pub fn advance(&mut self, tick: u64) -> u64 {
        let delta = tick.wrapping_sub(self.base_tick);
        if delta > (1u64 << 63) {
            // Counter went backwards (FPGA reload): keep time monotonic.
            self.base_tick = tick;
            return self.base_us;
        }
        // Fold 2^32-tick blocks in O(1): 2^32 * 125 = 87_381_333 * 6144 + 2048 (2048 = 6144 / 3).
        let hi = delta >> 32;
        if hi > 0 {
            let rem_sum = self.rem + ((hi % 3) as u32) * 2048;
            self.base_us += hi * 87_381_333 + (hi / 3) + u64::from(rem_sum / US_DEN);
            self.rem = rem_sum % US_DEN;
        }
        let mut lo = delta as u32;
        while lo > 0 {
            let step = lo.min(MAX_STEP_TICKS as u32);
            let x = self.rem + step * US_NUM;
            self.base_us += u64::from(x / US_DEN);
            self.rem = x % US_DEN;
            lo -= step;
        }
        self.base_tick = tick;
        self.base_us
    }

    /// Microsecond value of an earlier or later `tick` without moving the anchor.
    ///
    /// Used for RX frame timestamps latched by the FPGA, which are slightly in the past.
    pub fn us_at(&self, tick: u64) -> u64 {
        if tick >= self.base_tick {
            let delta = tick - self.base_tick;
            if delta > MAX_STEP_TICKS {
                let mut c = *self;
                return c.advance(tick);
            }
            let x = self.rem + (delta as u32) * US_NUM;
            self.base_us + u64::from(x / US_DEN)
        } else {
            let back = self.base_tick - tick;
            if back > MAX_STEP_TICKS / 2 {
                // Older than ~0.35 s: never expected; approximate without 64-bit division.
                return self.base_us.saturating_sub((back * 1333) >> 16);
            }
            // floor((rem - back * 125) / 6144); fits i32 because back <= 17.18 M ticks.
            let y = self.rem as i32 - (back as i32) * US_NUM as i32;
            let den = US_DEN as i32;
            let q = if y >= 0 { y / den } else { -((-y + den - 1) / den) };
            if q < 0 {
                self.base_us.saturating_sub(q.unsigned_abs() as u64)
            } else {
                self.base_us + q as u64
            }
        }
    }
}

impl Default for TickClock {
    fn default() -> Self {
        Self::new()
    }
}
