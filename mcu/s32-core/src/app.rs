// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Behringer S32 SoundGrid control loop (`DSPro StageGrid 4000 v2`).

use crate::fpga::{
    BeaconCfg, FpgaPort, HwRxStream, HwTxStream, Port, PortMode, TxDesc, HW_RX_STREAMS,
    HW_TX_STREAMS, MAX_FRAME, MAX_STREAM_MAP, METER_INPUTS, METER_SLOTS,
};
use crate::gain::{self, GainCurve, UNITY_Q420};
use crate::identity::DsproS32;
use crate::lag::{self, LagSupervisor};
use crate::phantom::{PhantomRamp, DEFAULT_PER_SLOT, DEFAULT_SLOT_MS};
use crate::preamp::{self, PREAMP_PHANTOM};
use crate::sched::{self, Assign, Plan};
use crate::servo::{BeaconOutcome, ClockServo, ServoMode};
use crate::timebase::{TickClock, TICKS_PER_100MS};
use soundflex_protocol::clock::ClockEvent;
use soundflex_protocol::control::{SyncBeacon, ROUTED_RX_FLAGS};
use soundflex_protocol::eth::{parse_eth_frame, Mac, ETH_HEADER_LEN, ETH_VLAN_HEADER_LEN};
use soundflex_protocol::header::{
    CommonHeader, HEADER_LEN, OP_CLOCK_PROPERTY, OP_SYNC_03, OP_SYNC_BEACON, SVC_CLOCK, SVC_SYNC,
};
use soundflex_protocol::node::{NodeCore, NodeEvent, TxFrame};
use soundflex_protocol::tunnel::{IoControlBackend, IoControlCommand};

pub const PREAMP_CHANNELS: usize = 32;
pub const MAX_RX_PER_POLL: usize = 8;
pub const UNMUTE_DELAY_MS: u32 = 500;
const CONV_RESET_HOLD_MS: u32 = 20;
pub const LINK_POLL_MS: u32 = 100;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MuteState {
    Running = 0,
    Muted = 1,
    MutedNoClock = 2,
}

pub trait Board {
    fn millis(&mut self) -> u32;
    fn preamp_write(&mut self, bank: u8, image: &[u8; preamp::IMAGE_BYTES]);
    fn set_mute(&mut self, state: MuteState);
    fn set_rate(&mut self, _hz: u32) {}
    fn set_identify(&mut self, on: bool);
    fn feed_watchdog(&mut self);
}

#[derive(Clone, Debug)]
pub struct S32Backend {
    pub gain_db: [i8; PREAMP_CHANNELS],
    pub gain_dirty: u32,
    pub phantom: PhantomRamp,
    pub meters_in: [u32; METER_INPUTS],
    pub meters_out: [u32; METER_SLOTS - METER_INPUTS],
    pub clip_level_db: i8,
    pub clip_hold: u8,
    pub digital_clock_port: u8,
    pub identify: Option<bool>,
}

impl S32Backend {
    pub const fn new() -> Self {
        Self {
            gain_db: [20; PREAMP_CHANNELS], // DefaultPreset.xml default = +20 dB
            gain_dirty: u32::MAX,
            phantom: PhantomRamp::new(DEFAULT_SLOT_MS, DEFAULT_PER_SLOT),
            meters_in: [0; METER_INPUTS],
            meters_out: [0; METER_SLOTS - METER_INPUTS],
            clip_level_db: -3,
            clip_hold: 0,
            digital_clock_port: 0,
            identify: None,
        }
    }
}

impl Default for S32Backend {
    fn default() -> Self { Self::new() }
}

impl IoControlBackend for S32Backend {
    fn on_command(&mut self, cmd: IoControlCommand) {
        match cmd {
            IoControlCommand::SetPreampGain { ch, tenth_db } => {
                let ch = usize::from(ch);
                if ch < PREAMP_CHANNELS {
                    let db = (i32::from(tenth_db) + if tenth_db >= 0 { 5 } else { -5 }) / 10;
                    self.gain_db[ch] = db.clamp(i32::from(gain::GAIN_MIN_DB), i32::from(gain::GAIN_MAX_DB)) as i8;
                    self.gain_dirty |= 1 << ch;
                }
            }
            IoControlCommand::SetPhantom48v { ch, on } => self.phantom.request(usize::from(ch), on),
            IoControlCommand::SetClipLevel { level_db } => self.clip_level_db = level_db,
            IoControlCommand::SetClipHoldTime { mode } => self.clip_hold = mode,
            IoControlCommand::SetDigitalClock { port } => self.digital_clock_port = port,
            IoControlCommand::SetIdentifyLed { blink } => self.identify = Some(blink),
            IoControlCommand::SetOutputHeadroom { .. } => {}
        }
    }

    fn input_meter_24bit(&self, ch: usize) -> u32 {
        self.meters_in.get(ch).copied().unwrap_or(0)
    }

    fn output_meter_24bit(&self, slot: usize) -> u32 {
        self.meters_out.get(slot).copied().unwrap_or(0)
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub rx_frames: u32,
    pub tx_frames: u32,
    pub tx_dropped: u32,
    pub beacon_updates: u32,
    pub nco_writes: u32,
    pub phase_jams: u32,
    pub rejected_streams: u32,
    pub probes_sent: u32,
    pub meter_snapshots: u32,
}

struct Emit<'a, F: FpgaPort> {
    fpga: &'a mut F,
    buf: &'a mut [u8; MAX_FRAME],
    mac: Mac,
    port: Port,
    beacon_cfg: &'a mut BeaconCfg,
    stats: &'a mut Stats,
}

fn sync_opcode(payload: &[u8]) -> Option<u8> {
    let h = CommonHeader::decode(payload)?;
    (h.src_port == SVC_SYNC && h.dst_port == SVC_SYNC).then_some(h.opcode)
}

impl<F: FpgaPort> Emit<'_, F> {
    fn send(&mut self, tx: TxFrame<'_>) {
        let sync_op = sync_opcode(tx.payload);
        if sync_op == Some(OP_SYNC_BEACON) {
            // FPGA hardware builds and stamps the 10 Hz beacon directly on the audio boundary.
            if let Some(body) = tx.payload.get(HEADER_LEN..) {
                if let Some(b) = SyncBeacon::decode_body(body) {
                    let next = BeaconCfg {
                        enable: true,
                        vlan: tx.vlan_tci.is_some(),
                        port: self.port,
                        transition_state: b.transition_state,
                        transition_value: b.transition_value,
                    };
                    if next != *self.beacon_cfg {
                        self.fpga.set_beacon(next);
                        *self.beacon_cfg = next;
                        self.stats.beacon_updates += 1;
                    }
                }
            }
            return;
        }
        let Some(len) = tx.encode_eth(self.mac, self.buf) else {
            self.stats.tx_dropped += 1;
            return;
        };
        let poff = if tx.vlan_tci.is_some() { ETH_VLAN_HEADER_LEN } else { ETH_HEADER_LEN };
        let patch_st_at = (sync_op == Some(OP_SYNC_03)).then_some((poff + HEADER_LEN + 20) as u16);
        if self.fpga.tx_send(&self.buf[..len], TxDesc { port: self.port, patch_st_at }) {
            self.stats.tx_frames += 1;
        } else {
            self.stats.tx_dropped += 1;
        }
    }
}

fn tunnel_request(payload: &[u8]) -> Option<(u32, u16)> {
    let h = CommonHeader::decode(payload)?;
    if !h.is_ctrl_to_dev() || h.src_port != SVC_CLOCK || h.opcode != OP_CLOCK_PROPERTY {
        return None;
    }
    let b = payload.get(HEADER_LEN..HEADER_LEN + 8)?;
    Some((u32::from_le_bytes([b[0], b[1], b[2], b[3]]), u16::from_le_bytes([b[6], b[7]])))
}

fn beacon_sample_time(payload: &[u8]) -> Option<u32> {
    let h = CommonHeader::decode(payload)?;
    if h.is_reply() || h.src_port != SVC_SYNC || h.dst_port != SVC_SYNC || h.opcode != OP_SYNC_BEACON {
        return None;
    }
    let b = payload.get(HEADER_LEN..HEADER_LEN + 48)?;
    Some(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
}

pub struct S32App {
    node: NodeCore,
    dev: Option<DsproS32>,
    pub backend: S32Backend,
    clock: TickClock,
    pub servo: ClockServo,
    servo_master: Option<Mac>,
    plan: Plan,
    pub lag: LagSupervisor,
    mode: PortMode,
    mac: Mac,
    pub curve: GainCurve,
    pub cal_half_db: i8,
    steps: [u8; PREAMP_CHANNELS],
    q420_applied: [u32; PREAMP_CHANNELS],
    pending_gain: [Option<(u64, u32, u32)>; PREAMP_CHANNELS],
    last_analog_ms: u32,
    images: [[u8; preamp::IMAGE_BYTES]; 2],
    images_valid: bool,
    tx_buf: [u8; MAX_FRAME],
    rx_buf: [u8; MAX_FRAME],
    streams_dirty: bool,
    programmed_token: u32,
    programmed_activation: Option<(u32, u32)>,
    last_100ms_tick: u64,
    rate_hz: u32,
    conv_release_at: Option<u32>,
    last_link_ms: u32,
    beacon_cfg: BeaconCfg,
    unmute_since: Option<u32>,
    mute: MuteState,
    last_rx_len: u16,
    pub stats: Stats,
}

impl S32App {
    pub const fn new_const() -> Self {
        Self {
            node: NodeCore::new_unconfigured(),
            dev: None,
            backend: S32Backend::new(),
            clock: TickClock::new(),
            servo: ClockServo::new(),
            servo_master: None,
            plan: Plan::EMPTY,
            lag: LagSupervisor::new(),
            mode: PortMode::SingleA,
            mac: Mac::ZERO,
            curve: GainCurve::LiveSafe,
            cal_half_db: 0,
            steps: [0; PREAMP_CHANNELS],
            q420_applied: [UNITY_Q420; PREAMP_CHANNELS],
            pending_gain: [None; PREAMP_CHANNELS],
            last_analog_ms: 0,
            images: [[0; preamp::IMAGE_BYTES]; 2],
            images_valid: false,
            tx_buf: [0; MAX_FRAME],
            rx_buf: [0; MAX_FRAME],
            streams_dirty: false,
            programmed_token: 0,
            programmed_activation: None,
            last_100ms_tick: 0,
            rate_hz: 48_000,
            conv_release_at: None,
            last_link_ms: 0,
            beacon_cfg: BeaconCfg::OFF,
            unmute_since: None,
            mute: MuteState::MutedNoClock,
            last_rx_len: 0,
            stats: Stats {
                rx_frames: 0,
                tx_frames: 0,
                tx_dropped: 0,
                beacon_updates: 0,
                nco_writes: 0,
                phase_jams: 0,
                rejected_streams: 0,
                probes_sent: 0,
                meter_snapshots: 0,
            },
        }
    }

    pub fn node(&self) -> &NodeCore { &self.node }
    pub fn port_mode(&self) -> PortMode { self.mode }
    pub fn plan(&self) -> &Plan { &self.plan }
    pub fn mute_state(&self) -> MuteState { self.mute }
    pub fn sample_rate(&self) -> u32 { self.rate_hz }
    pub fn last_rx(&self) -> &[u8] { &self.rx_buf[..usize::from(self.last_rx_len).min(MAX_FRAME)] }

    pub fn init<F: FpgaPort, B: Board>(&mut self, dev: DsproS32, mac: Mac, fpga: &mut F, board: &mut B) {
        self.mac = mac;
        fpga.set_mac(mac.0);
        let tick = fpga.ticks();
        self.clock.reset(tick);
        let now_us = self.clock.advance(tick);
        self.last_100ms_tick = tick;
        self.node.use_device(&dev, now_us);
        let st = fpga.sample_time();
        self.node.clock_mut().set_local_sample_time(now_us, st);
        self.dev = Some(dev);
        self.rate_hz = self.node.sample_rate();
        board.set_rate(self.rate_hz);
        self.servo = ClockServo::new();
        self.servo.set_sample_rate(self.rate_hz);
        self.servo_master = None;
        fpga.set_sample_rate(self.rate_hz);
        fpga.set_nco_step(self.servo.step());
        self.beacon_cfg = BeaconCfg::OFF;
        fpga.set_beacon(BeaconCfg::OFF);
        self.mode = PortMode::SingleA;
        fpga.set_port_mode(self.mode);
        for i in 0..HW_TX_STREAMS {
            fpga.write_tx_stream(i, &HwTxStream::DISABLED);
        }
        for i in 0..HW_RX_STREAMS {
            fpga.write_rx_stream(i, &HwRxStream::DISABLED);
        }
        fpga.set_shadow_token(0);
        fpga.arm_stream_swap(None);
        self.programmed_token = 0;
        self.programmed_activation = None;
        self.backend.gain_dirty = u32::MAX;
        self.images_valid = false;
        self.mute = MuteState::MutedNoClock;
        board.set_mute(self.mute);
        self.unmute_since = None;
        self.pending_gain = [None; PREAMP_CHANNELS];
        self.last_analog_ms = 0;
        self.apply_controls(board.millis(), fpga.ticks(), fpga, board);
    }

    pub fn poll<F: FpgaPort, B: Board>(&mut self, fpga: &mut F, board: &mut B) {
        let now_ms = board.millis();
        let now_tick = fpga.ticks();
        let now_us = self.clock.advance(now_tick);
        let port = self.mode.primary();

        // 1. Drain control RX FIFO (SoundGrid control + beacons + 0x88B5 LAG probes)
        for _ in 0..MAX_RX_PER_POLL {
            let Some(meta) = fpga.rx_pop(&mut self.rx_buf) else { break };
            self.last_rx_len = meta.len as u16;
            self.stats.rx_frames += 1;
            let frame = &self.rx_buf[..meta.len];
            if frame.len() >= 14 && frame[12..14] == lag::PROBE_ETHERTYPE.to_be_bytes() {
                self.lag.on_probe(now_ms, self.mac.0, meta.port, frame);
                continue;
            }
            let Some(eth) = parse_eth_frame(frame) else { continue };
            let Some(dev) = self.dev.as_mut() else { continue };

            if let Some((pid, flags)) = tunnel_request(eth.payload) {
                if DsproS32::wants_meters(pid, flags) {
                    let mut raw = [0u32; METER_SLOTS];
                    fpga.read_meters(&mut raw);
                    self.backend.meters_in.copy_from_slice(&raw[..METER_INPUTS]);
                    self.backend.meters_out.copy_from_slice(&raw[METER_INPUTS..]);
                    self.stats.meter_snapshots += 1;
                }
            }

            if let Some(st) = beacon_sample_time(eth.payload) {
                let from_master = !self.node.is_clock_master()
                    && self.node.clock_master().map(|m| m.mac) == Some(eth.src);
                if from_master {
                    match self.servo.on_master_beacon(meta.ts_tick, st) {
                        BeaconOutcome::Referenced | BeaconOutcome::Rejam => {
                            fpga.load_sample_time(meta.ts_tick, st);
                            self.stats.phase_jams += 1;
                        }
                        BeaconOutcome::Step(s) => {
                            fpga.set_nco_step(s);
                            self.stats.nco_writes += 1;
                        }
                        BeaconOutcome::Ignored | BeaconOutcome::Accumulated | BeaconOutcome::Rejected => {}
                    }
                }
            }

            let at_us = self.clock.us_at(meta.ts_tick);
            let mut emit = Emit {
                fpga: &mut *fpga,
                buf: &mut self.tx_buf,
                mac: self.mac,
                port,
                beacon_cfg: &mut self.beacon_cfg,
                stats: &mut self.stats,
            };
            let ev = self
                .node
                .handle_frame_for(&eth, at_us, dev, &mut self.backend, |tx| emit.send(tx));
            self.on_event(ev, fpga);
        }

        // 2. Clock / sync state machine
        {
            let mut emit = Emit {
                fpga: &mut *fpga,
                buf: &mut self.tx_buf,
                mac: self.mac,
                port,
                beacon_cfg: &mut self.beacon_cfg,
                stats: &mut self.stats,
            };
            let ev = self.node.tick(now_us, |tx| emit.send(tx));
            self.on_event(ev, fpga);
        }

        // 2b. Clock rate changes: switch the sample period and mute the outputs
        // until the new rate has been stable for the normal unmute delay.
        let rate = self.node.sample_rate();
        if rate != self.rate_hz {
            self.rate_hz = rate;
            board.set_rate(rate);
            self.servo.set_sample_rate(rate);
            // Hold the converters in reset across the clock change; release
            // them once the new MCLK/BCLK/FSYNC are stable, then write the
            // matching single/dual-rate setup at the unmute step.
            fpga.hold_converters();
            fpga.set_sample_rate(rate);
            self.conv_release_at = Some(now_ms.wrapping_add(CONV_RESET_HOLD_MS));
            // Keep the hardware sample counter with the SoundGrid clock engine.
            let st = self.node.sample_time_now(now_us);
            fpga.load_sample_time(now_tick, st);
            self.unmute_since = Some(now_ms);
            if self.mute != MuteState::Muted {
                self.mute = MuteState::Muted;
                board.set_mute(self.mute);
            }
        }
        if let Some(at) = self.conv_release_at {
            if now_ms.wrapping_sub(at) < 0x8000_0000 {
                fpga.release_converters();
                self.conv_release_at = None;
            }
        }

        // 3. Audio-domain 100 ms ramp back to nominal in Internal mode
        let dt_100ms = now_tick.wrapping_sub(self.last_100ms_tick);
        if dt_100ms > (1u64 << 63) {
            self.last_100ms_tick = now_tick;
        } else if dt_100ms > 10 * TICKS_PER_100MS {
            self.last_100ms_tick = now_tick;
            if let Some(s) = self.servo.on_100ms() {
                fpga.set_nco_step(s);
                self.stats.nco_writes += 1;
            }
        } else {
            while now_tick.wrapping_sub(self.last_100ms_tick) >= TICKS_PER_100MS {
                self.last_100ms_tick = self.last_100ms_tick.wrapping_add(TICKS_PER_100MS);
                if let Some(s) = self.servo.on_100ms() {
                    fpga.set_nco_step(s);
                    self.stats.nco_writes += 1;
                }
            }
        }

        // 4. Link status (rate-limited MDIO poll) + LAG supervisor
        if now_ms.wrapping_sub(self.last_link_ms) >= LINK_POLL_MS || self.last_link_ms == 0 {
            self.last_link_ms = now_ms;
            let links = fpga.link_status();
            let mac = self.mac;
            let tx_buf = &mut self.tx_buf;
            let stats = &mut self.stats;
            let mode = self.lag.poll(now_ms, links, &mut |nonce| {
                if let Some(n) = lag::encode_probe(mac.0, nonce, tx_buf) {
                    fpga.tx_send(&tx_buf[..n], TxDesc { port: Port::A, patch_st_at: None });
                    stats.probes_sent += 1;
                }
            });
            if mode != self.mode {
                self.mode = mode;
                fpga.set_port_mode(mode);
                if self.beacon_cfg.enable && self.beacon_cfg.port != mode.primary() {
                    self.beacon_cfg.port = mode.primary();
                    fpga.set_beacon(self.beacon_cfg);
                }
                self.streams_dirty = true;
            }
        }

        self.sync_streams(fpga);

        self.apply_controls(now_ms, now_tick, fpga, board);
        if let Some(on) = self.backend.identify.take() {
            board.set_identify(on);
        }

        self.update_mute(now_ms, board);
        board.feed_watchdog();
    }

    fn on_event<F: FpgaPort>(&mut self, ev: Option<NodeEvent>, fpga: &mut F) {
        match ev {
            Some(NodeEvent::Clock(ClockEvent::PromotedToMaster { .. })) => {
                if self.servo.mode() != ServoMode::Internal {
                    self.servo.enter_internal();
                }
                self.servo_master = Some(self.mac);
            }
            Some(NodeEvent::Clock(
                ClockEvent::MasterAnnounced { master, .. } | ClockEvent::StoodDown { new_master: master, .. },
            )) => {
                let same = self.servo_master == Some(master.mac) && self.servo.mode() != ServoMode::Internal;
                if !same {
                    self.servo.enter_soe();
                    self.servo_master = Some(master.mac);
                }
                if self.beacon_cfg.enable {
                    self.beacon_cfg.enable = false;
                    fpga.set_beacon(self.beacon_cfg);
                }
            }
            Some(NodeEvent::Clock(ClockEvent::MasterLost { .. })) => {
                if let Some(s) = self.servo.on_master_lost() {
                    fpga.set_nco_step(s);
                    self.stats.nco_writes += 1;
                }
            }
            Some(NodeEvent::ConfigUpdated { .. }) => self.streams_dirty = true,
            _ => {}
        }
    }

    fn sync_streams<F: FpgaPort>(&mut self, fpga: &mut F) {
        if self.streams_dirty {
            self.streams_dirty = false;
            let running = self.programmed_activation.is_some();
            match self.node.active_config() {
                Some(cfg) => {
                    self.plan = sched::plan(cfg.tx_streams(), cfg.sample_rate, self.mode);
                    let mut used = [false; HW_TX_STREAMS];
                    for (i, s) in cfg.tx_streams().iter().enumerate() {
                        if let Assign::Port { port, slot } = self.plan.assign[i] {
                            let mut e = HwTxStream::DISABLED;
                            e.enable = true;
                            e.port = port;
                            e.dst_mac = s.dst_mac.0;
                            e.dst_stream_id = s.dst_stream_id;
                            e.fpp = s.fpp;
                            let chs = s.channels();
                            e.ch_count = chs.len().min(MAX_STREAM_MAP) as u8;
                            for (c, &ch) in chs.iter().take(MAX_STREAM_MAP).enumerate() {
                                e.ch_map[c] = DsproS32::tx_to_physical(ch);
                            }
                            fpga.write_tx_stream(usize::from(slot), &e);
                            used[usize::from(slot)] = true;
                        }
                    }
                    for (slot, u) in used.iter().enumerate() {
                        if !u {
                            fpga.write_tx_stream(slot, &HwTxStream::DISABLED);
                        }
                    }
                    let mut rx_slot = 0;
                    for r in cfg.rx_streams().iter().filter(|r| r.latency_samples != ROUTED_RX_FLAGS) {
                        if rx_slot >= HW_RX_STREAMS {
                            break;
                        }
                        let mut e = HwRxStream::DISABLED;
                        e.enable = true;
                        e.src_mac = r.src_mac.0;
                        e.stream_id = r.stream_id;
                        e.fpp = r.fpp;
                        e.latency = r.latency_samples;
                        e.ch_count = r.channel_count.min(MAX_STREAM_MAP as u16) as u8;
                        for (idx, pair) in r.map().iter().enumerate() {
                            if let Some(slot) = e.ch_map.get_mut(idx) {
                                *slot = DsproS32::rx_to_physical(pair.local_ch);
                            }
                        }
                        fpga.write_rx_stream(rx_slot, &e);
                        rx_slot += 1;
                    }
                    for slot in rx_slot..HW_RX_STREAMS {
                        fpga.write_rx_stream(slot, &HwRxStream::DISABLED);
                    }
                    // Write shadow_token before arm_stream_swap promotes the bank.
                    fpga.set_shadow_token(cfg.token);
                    self.stats.rejected_streams = self.plan.rejected() as u32;
                    if self.programmed_token == cfg.token && running {
                        fpga.arm_stream_swap(None);
                    } else {
                        self.programmed_token = cfg.token;
                        self.programmed_activation = None;
                    }
                }
                None => {
                    for i in 0..HW_TX_STREAMS {
                        fpga.write_tx_stream(i, &HwTxStream::DISABLED);
                    }
                    for i in 0..HW_RX_STREAMS {
                        fpga.write_rx_stream(i, &HwRxStream::DISABLED);
                    }
                    fpga.set_shadow_token(0);
                    fpga.arm_stream_swap(None);
                }
            }
        }
        if let Some((tok, st)) = self.node.activation() {
            if tok == self.programmed_token && self.programmed_activation != Some((tok, st)) {
                fpga.arm_stream_swap(Some(st));
                self.programmed_activation = Some((tok, st));
            }
        }
    }

    fn apply_controls<F: FpgaPort, B: Board>(&mut self, now_ms: u32, now_tick: u64, fpga: &mut F, board: &mut B) {
        // 1. Dispatch any digital trim compensations whose CS5368 38-sample group delay has elapsed.
        let mut any_pending = false;
        for ch in 0..PREAMP_CHANNELS {
            if let Some((due_tick, target, delta)) = self.pending_gain[ch] {
                if now_tick.wrapping_sub(due_tick) < (1u64 << 63) {
                    fpga.commit_gain(ch, target, delta);
                    self.q420_applied[ch] = target;
                    self.pending_gain[ch] = None;
                } else {
                    any_pending = true;
                }
            }
        }

        let phantom_changed = self.backend.phantom.poll(now_ms).is_some();
        let dirty = self.backend.gain_dirty;
        let can_step_analog = !self.images_valid
            || (!any_pending && now_ms.wrapping_sub(self.last_analog_ms) >= gain::ANALOG_STEP_INTERVAL_MS);

        if dirty == 0 && !phantom_changed && self.images_valid {
            return;
        }

        let mut analog_moved = 0u32;
        let mut remaining_dirty = 0u32;
        for ch in 0..PREAMP_CHANNELS {
            if dirty & (1 << ch) == 0 {
                continue;
            }
            let target_p = gain::resolve(self.curve, self.backend.gain_db[ch], self.cal_half_db);
            if !self.images_valid {
                self.steps[ch] = target_p.step;
                analog_moved |= 1 << ch;
            } else if self.steps[ch] != target_p.step {
                if can_step_analog {
                    if self.steps[ch] < target_p.step {
                        self.steps[ch] += 1;
                    } else {
                        self.steps[ch] -= 1;
                    }
                    analog_moved |= 1 << ch;
                    if self.steps[ch] != target_p.step {
                        remaining_dirty |= 1 << ch;
                    }
                } else {
                    remaining_dirty |= 1 << ch;
                    if self.pending_gain[ch].is_none() {
                        let q = gain::q420_for_step(self.backend.gain_db[ch], self.steps[ch], self.cal_half_db);
                        if q != self.q420_applied[ch] {
                            let delta = gain::ramp_delta(self.q420_applied[ch], q);
                            fpga.commit_gain(ch, q, delta);
                            self.q420_applied[ch] = q;
                        }
                    }
                }
            } else if self.pending_gain[ch].is_none() {
                let q = target_p.q420;
                if q != self.q420_applied[ch] {
                    let delta = gain::ramp_delta(self.q420_applied[ch], q);
                    fpga.commit_gain(ch, q, delta);
                    self.q420_applied[ch] = q;
                }
            } else {
                remaining_dirty |= 1 << ch;
            }
        }
        self.backend.gain_dirty = remaining_dirty;

        if analog_moved != 0 || phantom_changed || !self.images_valid {
            let applied = self.backend.phantom.applied();
            let mut wrote_any = false;
            for (bank, base) in [(1u8, 0usize), (0u8, 16usize)] {
                let mut set = [0u8; 16];
                for (i, s) in set.iter_mut().enumerate() {
                    let ch = base + i;
                    *s = self.steps[ch] | if applied & (1 << ch) != 0 { PREAMP_PHANTOM } else { 0 };
                }
                let img = preamp::build_image(&set);
                let idx = usize::from(bank);
                if !self.images_valid || img != self.images[idx] {
                    self.images[idx] = img;
                    board.preamp_write(bank, &img);
                    wrote_any = true;
                }
            }
            let was_init = !self.images_valid;
            self.images_valid = true;
            if wrote_any {
                self.last_analog_ms = now_ms;
            }
            if analog_moved != 0 {
                let latch_tick = fpga.ticks();
                let due_tick = latch_tick.wrapping_add(gain::ADC_GROUP_DELAY_TICKS);
                for ch in 0..PREAMP_CHANNELS {
                    if analog_moved & (1 << ch) == 0 {
                        continue;
                    }
                    let q = gain::q420_for_step(self.backend.gain_db[ch], self.steps[ch], self.cal_half_db);
                    if was_init {
                        let delta = gain::ramp_delta(self.q420_applied[ch], q);
                        fpga.commit_gain(ch, q, delta);
                        self.q420_applied[ch] = q;
                    } else {
                        let delta = gain::ramp_delta_samples(
                            self.q420_applied[ch],
                            q,
                            gain::ANALOG_CANCEL_RAMP_SAMPLES,
                        );
                        self.pending_gain[ch] = Some((due_tick, q, delta));
                    }
                }
            }
        }
    }

    fn update_mute<B: Board>(&mut self, now_ms: u32, board: &mut B) {
        let clocked = self.node.is_clock_locked();
        let running = clocked && self.node.running_token() != 0;
        let target = if running {
            let since = *self.unmute_since.get_or_insert(now_ms);
            if now_ms.wrapping_sub(since) >= UNMUTE_DELAY_MS {
                MuteState::Running
            } else {
                self.mute
            }
        } else {
            self.unmute_since = None;
            if clocked { MuteState::Muted } else { MuteState::MutedNoClock }
        };
        if target != self.mute {
            self.mute = target;
            board.set_mute(target);
        }
    }
}
