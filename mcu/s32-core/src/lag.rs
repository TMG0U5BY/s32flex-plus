// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Link supervisor with IEEE 802.1AX-style broadcast loop probe.
//!
//! With both links up, port A broadcasts a short probe (local experimental EtherType
//! `0x88B5`). A switch that is *not* configured as a static LAG floods it back out of
//! the second member, so seeing our own nonce on port B means "plain switch": fall back
//! to single-port operation. No echo within the window confirms the LAG and unlocks
//! dual-port scheduling. The probe repeats periodically and after every link change.

use crate::fpga::{LinkStatus, Port, PortMode};

pub const PROBE_ETHERTYPE: u16 = 0x88B5;
pub const PROBE_MAGIC: [u8; 6] = *b"S32LAG";
/// Probe frames per probe round and spacing between them.
pub const PROBE_BURST: u8 = 3;
pub const PROBE_SPACING_MS: u32 = 50;
/// Silence after the last probe that confirms a LAG.
pub const PROBE_WINDOW_MS: u32 = 300;
/// Re-probe interval while running dual or after a loop was detected.
pub const REPROBE_MS: u32 = 10_000;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LagState {
    /// Fewer than two links: no probing.
    Single,
    /// `keep_dual`: periodic re-probe of a running LAG keeps dual-port TX meanwhile.
    Probing { sent: u8, last_ms: u32, keep_dual: bool },
    /// Static LAG confirmed.
    Dual { since_ms: u32 },
    /// Our probe came back: plain switch, single port only.
    Loop { since_ms: u32 },
}

/// Build one probe frame into `out` (returns the frame length, 60 bytes).
pub fn encode_probe(src: [u8; 6], nonce: u32, out: &mut [u8]) -> Option<usize> {
    if out.len() < 60 {
        return None;
    }
    out[..60].fill(0);
    out[0..6].fill(0xFF);
    out[6..12].copy_from_slice(&src);
    out[12..14].copy_from_slice(&PROBE_ETHERTYPE.to_be_bytes());
    out[14..20].copy_from_slice(&PROBE_MAGIC);
    out[20..24].copy_from_slice(&nonce.to_le_bytes());
    Some(60)
}

/// Parse a probe frame, returning `(source MAC, nonce)`.
pub fn decode_probe(frame: &[u8]) -> Option<([u8; 6], u32)> {
    if frame.len() < 24 || frame[12..14] != PROBE_ETHERTYPE.to_be_bytes() || frame[14..20] != PROBE_MAGIC {
        return None;
    }
    let mut src = [0u8; 6];
    src.copy_from_slice(&frame[6..12]);
    Some((src, u32::from_le_bytes([frame[20], frame[21], frame[22], frame[23]])))
}

#[derive(Clone, Debug)]
pub struct LagSupervisor {
    state: LagState,
    links: LinkStatus,
    nonce: u32,
    loops_seen: u32,
}

impl LagSupervisor {
    pub const fn new() -> Self {
        Self {
            state: LagState::Single,
            links: LinkStatus { a_up: false, b_up: false },
            nonce: 0x5332_0000,
            loops_seen: 0,
        }
    }

    pub const fn state(&self) -> LagState {
        self.state
    }

    pub const fn loops_seen(&self) -> u32 {
        self.loops_seen
    }

    /// Current port mode for the scheduler and the FPGA port enables.
    pub fn mode(&self) -> PortMode {
        match (self.links.a_up, self.links.b_up) {
            (false, true) => PortMode::SingleB,
            (true, true) => match self.state {
                LagState::Dual { .. } => PortMode::Dual,
                LagState::Probing { keep_dual: true, .. } => PortMode::Dual,
                LagState::Probing { .. } => PortMode::ProbeA,
                _ => PortMode::SingleA,
            },
            _ => PortMode::SingleA,
        }
    }

    fn start_probe(&mut self, now_ms: u32, keep_dual: bool, send: &mut impl FnMut(u32)) {
        self.nonce = self.nonce.wrapping_add(1);
        send(self.nonce);
        self.state = LagState::Probing { sent: 1, last_ms: now_ms, keep_dual };
    }

    /// Advance the supervisor; `send(nonce)` transmits one probe on port A.
    pub fn poll(&mut self, now_ms: u32, links: LinkStatus, send: &mut impl FnMut(u32)) -> PortMode {
        let changed = links != self.links;
        self.links = links;
        if !(links.a_up && links.b_up) {
            self.state = LagState::Single;
            return self.mode();
        }
        match self.state {
            LagState::Single => self.start_probe(now_ms, false, send),
            _ if changed => self.start_probe(now_ms, false, send),
            LagState::Probing { sent, last_ms, keep_dual } => {
                let dt = now_ms.wrapping_sub(last_ms);
                if sent < PROBE_BURST {
                    if dt >= PROBE_SPACING_MS {
                        send(self.nonce);
                        self.state = LagState::Probing { sent: sent + 1, last_ms: now_ms, keep_dual };
                    }
                } else if dt >= PROBE_WINDOW_MS {
                    self.state = LagState::Dual { since_ms: now_ms };
                }
            }
            LagState::Dual { since_ms } | LagState::Loop { since_ms } => {
                if now_ms.wrapping_sub(since_ms) >= REPROBE_MS {
                    // Re-probing a running LAG must not migrate streams: it stays dual
                    // unless the probe actually loops back.
                    let keep_dual = matches!(self.state, LagState::Dual { .. });
                    self.start_probe(now_ms, keep_dual, send);
                }
            }
        }
        self.mode()
    }

    /// Feed a received probe; returns `true` when it proves a loop.
    pub fn on_probe(&mut self, now_ms: u32, own_mac: [u8; 6], rx_port: Port, frame: &[u8]) -> bool {
        let Some((src, nonce)) = decode_probe(frame) else {
            return false;
        };
        if src != own_mac || rx_port != Port::B || nonce != self.nonce {
            return false;
        }
        self.loops_seen = self.loops_seen.wrapping_add(1);
        self.state = LagState::Loop { since_ms: now_ms };
        true
    }
}

impl Default for LagSupervisor {
    fn default() -> Self {
        Self::new()
    }
}
