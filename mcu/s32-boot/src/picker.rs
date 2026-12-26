// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Power-on button picker for three modes: SoundGrid, AoIP, Stock.
//!
//! One button (Mute All, active low), polled every few ms:
//! - no press within 1 s -> SoundGrid
//! - press (stable 50 ms), release before 1 s -> AoIP (LED: port B green)
//! - keep holding 1 s after the press -> Stock (LED: port A red), release picks it
//!
//! The caller shows the LED for the mode in `Picker::led()` and stops when
//! `poll` returns `Pick::Chosen(mode)`.

use crate::archive::Mode3;

pub const PICK_WAIT_MS: u32 = 1000;
pub const PICK_DEBOUNCE_MS: u32 = 50;
pub const PICK_STOCK_HOLD_MS: u32 = 1000;

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum Pick {
    Continue,
    Chosen(Mode3),
}

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
enum State {
    /// Waiting for a press; `SoundGrid` is chosen when the wait window ends.
    Armed,
    /// Raw button is down; waiting for the 50 ms debounce.
    Debounce,
    /// Press accepted; AoIP until the hold threshold, then Stock.
    Held,
    Done,
}

pub struct Picker {
    t0: u32,
    state: State,
    down_since: u32,
    press_at: u32,
    led: Option<Mode3>,
}

impl Picker {
    pub fn new(now_ms: u32) -> Self {
        Self { t0: now_ms, state: State::Armed, down_since: now_ms, press_at: now_ms, led: None }
    }

    /// Current LED candidate (None until a press is accepted).
    pub fn led(&self) -> Option<Mode3> {
        self.led
    }

    pub fn poll(&mut self, now_ms: u32, button_down: bool) -> Pick {
        if self.state == State::Done {
            return Pick::Continue;
        }
        let elapsed = now_ms.wrapping_sub(self.t0);
        match self.state {
            State::Armed => {
                if button_down {
                    self.down_since = now_ms;
                    self.state = State::Debounce;
                } else if elapsed >= PICK_WAIT_MS {
                    self.led = Some(Mode3::SoundGrid);
                    self.state = State::Done;
                    return Pick::Chosen(Mode3::SoundGrid);
                }
            }
            State::Debounce => {
                if !button_down {
                    // Release before the debounce ended: ignore the glitch. Keep
                    // the original SoundGrid deadline.
                    self.state = State::Armed;
                    if elapsed >= PICK_WAIT_MS {
                        self.led = Some(Mode3::SoundGrid);
                        self.state = State::Done;
                        return Pick::Chosen(Mode3::SoundGrid);
                    }
                } else if now_ms.wrapping_sub(self.down_since) >= PICK_DEBOUNCE_MS {
                    self.press_at = now_ms;
                    self.led = Some(Mode3::Aoip);
                    self.state = State::Held;
                }
            }
            State::Held => {
                let held = now_ms.wrapping_sub(self.press_at);
                if button_down && held >= PICK_STOCK_HOLD_MS {
                    self.led = Some(Mode3::Stock);
                }
                if !button_down {
                    let mode = if held >= PICK_STOCK_HOLD_MS { Mode3::Stock } else { Mode3::Aoip };
                    self.led = Some(mode);
                    self.state = State::Done;
                    return Pick::Chosen(mode);
                }
            }
            State::Done => {}
        }
        Pick::Continue
    }
}
