// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Stateless asymmetric per-stream TX overflow scheduler over two 100BASE-TX ports.
//!
//! Priority: 0-ch clock-only streams first, then configuration order. Primary port fills
//! up to 85 Mbps (minus 0.5 Mbps control reserve); overflow streams spill atomically to
//! the secondary port when Static LAG is active, or are refused to protect the main mix.

use crate::fpga::{Port, PortMode, HW_TX_STREAMS};
use soundflex_protocol::control::{TxStreamCfg, MAX_TX_STREAMS};

pub const PORT_BUDGET_BPS: u32 = 85_000_000;
pub const CTRL_RESERVE_BPS: u32 = 500_000;

const WIRE_EXTRA_BYTES: u32 = 24;
const FRAME_HEADER_BYTES: u32 = 48;
const MIN_FRAME_BYTES: u32 = 60;
pub const MAX_AUDIO_PAYLOAD: u32 = 1500 - 34;

pub fn stream_bps(channels: u16, fpp: u16, sample_rate: u32) -> Option<u32> {
    if fpp == 0 {
        return None;
    }
    let payload = u32::from(channels) * u32::from(fpp) * 4;
    if payload > MAX_AUDIO_PAYLOAD {
        return None;
    }
    let frame = (FRAME_HEADER_BYTES + payload).max(MIN_FRAME_BYTES) + WIRE_EXTRA_BYTES;
    Some(frame * 8 * sample_rate / u32::from(fpp))
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RejectReason {
    TableFull,
    OverBudget,
    Invalid,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Assign {
    Port { port: Port, slot: u8 },
    Rejected(RejectReason),
}

#[derive(Clone, Copy, Debug)]
pub struct Plan {
    pub assign: [Assign; MAX_TX_STREAMS],
    pub count: usize,
    pub load_bps: [u32; 2],
}

impl Plan {
    pub const EMPTY: Self = Self {
        assign: [Assign::Rejected(RejectReason::Invalid); MAX_TX_STREAMS],
        count: 0,
        load_bps: [0, 0],
    };

    pub fn rejected(&self) -> usize {
        self.assign[..self.count]
            .iter()
            .filter(|a| matches!(a, Assign::Rejected(_)))
            .count()
    }
}

/// Stateless two-pass greedy bin packer (clock-only streams first, then config order).
pub fn plan(streams: &[TxStreamCfg], sample_rate: u32, mode: PortMode) -> Plan {
    let n = streams.len().min(MAX_TX_STREAMS);
    let streams = &streams[..n];

    let primary = mode.primary();
    let mut capacity = [0u32; 2];
    for port in [Port::A, Port::B] {
        if mode.can_tx(port) {
            capacity[port as usize] = PORT_BUDGET_BPS
                - if port == primary { CTRL_RESERVE_BPS } else { 0 };
        }
    }

    let mut out = Plan::EMPTY;
    out.count = n;
    let mut slots_used = 0u8;

    for pass_clock_only in [true, false] {
        for (i, s) in streams.iter().enumerate() {
            if (s.channel_count == 0) != pass_clock_only {
                continue;
            }
            let Some(bps) = stream_bps(s.channel_count, s.fpp, sample_rate) else {
                out.assign[i] = Assign::Rejected(RejectReason::Invalid);
                continue;
            };
            if usize::from(slots_used) >= HW_TX_STREAMS {
                out.assign[i] = Assign::Rejected(RejectReason::TableFull);
                continue;
            }
            let mut chosen = None;
            for port in [primary, primary.other()] {
                if mode.can_tx(port) && out.load_bps[port as usize] + bps <= capacity[port as usize] {
                    chosen = Some(port);
                    break;
                }
            }
            match chosen {
                Some(port) => {
                    out.load_bps[port as usize] += bps;
                    out.assign[i] = Assign::Port { port, slot: slots_used };
                    slots_used += 1;
                }
                None => out.assign[i] = Assign::Rejected(RejectReason::OverBudget),
            }
        }
    }
    out
}
