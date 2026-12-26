// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! S32 native `+21 dBu` EIN-aware hybrid gain mapping (Q4.20 digital trim).

include!(concat!(env!("OUT_DIR"), "/trim_lut.rs"));

pub const GAIN_MIN_DB: i8 = -4;
pub const GAIN_MAX_DB: i8 = 60;
pub const GAIN_TABLE_LEN: usize = (GAIN_MAX_DB as i16 - GAIN_MIN_DB as i16 + 1) as usize;
pub const ANALOG_STEPS: u8 = 20;
pub const ANALOG_BASE_HALF_DB: i16 = -4; // -2.0 dB (+23 dBu max input)
pub const ANALOG_STEP_HALF_DB: i16 = 5;  // 2.5 dB per analog step
const SAFE_ZONE_MAX_DB: i16 = 18;
pub const RAMP_SAMPLES: u32 = 96; // 2.0 ms @ 48 kHz for smooth digital-only moves
pub const ANALOG_CANCEL_RAMP_SAMPLES: u32 = 4; // ~83 us matching CS5368 step transition
pub const ADC_GROUP_DELAY_TICKS: u64 = 38 * 1024; // CS5368 48 kHz group delay (~38.6 samples)
pub const ANALOG_STEP_INTERVAL_MS: u32 = 4; // max 1 analog step (2.5 dB) per 4 ms
pub const UNITY_Q420: u32 = 1 << 20;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GainCurve {
    LiveSafe,
    LowNoise,
}

const fn build_steps(cap_step: u8, safe_margin: u8) -> [u8; GAIN_TABLE_LEN] {
    let mut t = [0u8; GAIN_TABLE_LEN];
    let mut i = 0;
    while i < GAIN_TABLE_LEN {
        let g = GAIN_MIN_DB as i16 + i as i16;
        let num = 2 * g - ANALOG_BASE_HALF_DB;
        let mut step = if num <= 0 { 0 } else { num / ANALOG_STEP_HALF_DB };
        if g <= SAFE_ZONE_MAX_DB {
            step -= safe_margin as i16;
        }
        if step < 0 {
            step = 0;
        }
        if step > cap_step as i16 {
            step = cap_step as i16;
        }
        t[i] = step as u8;
        i += 1;
    }
    t
}

pub static STEPS_LIVE_SAFE: [u8; GAIN_TABLE_LEN] = build_steps(17, 1);
pub static STEPS_LOW_NOISE: [u8; GAIN_TABLE_LEN] = build_steps(ANALOG_STEPS - 1, 0);

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GainPoint {
    pub step: u8,
    pub trim_half_db: i8,
    /// Linear Q4.20 gain coefficient directly consumed by FPGA `fp_gain`.
    pub q420: u32,
}

pub fn resolve(curve: GainCurve, gain_db: i8, cal_half_db: i8) -> GainPoint {
    let g = gain_db.clamp(GAIN_MIN_DB, GAIN_MAX_DB);
    let idx = (g as i16 - GAIN_MIN_DB as i16) as usize;
    let step = match curve {
        GainCurve::LiveSafe => STEPS_LIVE_SAFE[idx],
        GainCurve::LowNoise => STEPS_LOW_NOISE[idx],
    };
    let analog_half = ANALOG_BASE_HALF_DB + i16::from(cal_half_db) + ANALOG_STEP_HALF_DB * i16::from(step);
    let trim = (2 * i16::from(g) - analog_half).clamp(i16::from(TRIM_MIN_HALF_DB), i16::from(TRIM_MAX_HALF_DB));
    GainPoint {
        step,
        trim_half_db: trim as i8,
        q420: TRIM_Q420[(trim - i16::from(TRIM_MIN_HALF_DB)) as usize],
    }
}

pub fn q420_for_step(gain_db: i8, step: u8, cal_half_db: i8) -> u32 {
    let g = gain_db.clamp(GAIN_MIN_DB, GAIN_MAX_DB);
    let analog_half = ANALOG_BASE_HALF_DB + i16::from(cal_half_db) + ANALOG_STEP_HALF_DB * i16::from(step);
    let trim = (2 * i16::from(g) - analog_half).clamp(i16::from(TRIM_MIN_HALF_DB), i16::from(TRIM_MAX_HALF_DB));
    TRIM_Q420[(trim - i16::from(TRIM_MIN_HALF_DB)) as usize]
}

/// Per-sample Q4.20 ramp step to traverse `prev -> next` in `samples` audio ticks.
pub const fn ramp_delta_samples(prev_q420: u32, next_q420: u32, samples: u32) -> u32 {
    let diff = prev_q420.abs_diff(next_q420);
    if diff == 0 || samples == 0 {
        0
    } else {
        diff.div_ceil(samples)
    }
}

/// Per-sample Q4.20 ramp step to traverse `prev -> next` in `RAMP_SAMPLES`.
pub const fn ramp_delta(prev_q420: u32, next_q420: u32) -> u32 {
    ramp_delta_samples(prev_q420, next_q420, RAMP_SAMPLES)
}
