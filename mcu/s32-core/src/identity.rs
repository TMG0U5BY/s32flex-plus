// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! SoundGrid identity (`DSPro StageGrid 4000 v2`) wrapping `soundflex_devices::dspro`.

use crate::fpga::NO_CHANNEL;
use soundflex_devices::dspro::{DsProStageGrid, DSPRO_FPGA_PROP_ID};
use soundflex_protocol::device::SoundGridDevice;
use soundflex_protocol::eth::Mac;
use soundflex_protocol::node::{HardwareProfile, NodeProfile};
use soundflex_protocol::tunnel::{
    IoControlBackend, TunnelRequest, TunnelResult, TUNNEL_FLAG_METER,
};

#[derive(Clone, Copy, Debug)]
pub struct DsproS32 {
    inner: DsProStageGrid,
}

impl DsproS32 {
    pub fn new(mac: Mac) -> Self {
        let mut inner = DsProStageGrid::sg4000(mac);
        // S32Flex audio and converters support 48 kHz and its double rate only.
        // Never advertise 44.1/88.2 kHz until their PLL/NCO path exists.
        let hw = inner.hardware_profile_mut();
        hw.caps.rates = [48_000, 96_000, 0, 0, 0, 0, 0, 0];
        hw.caps.rate_count = 2;
        Self { inner }
    }

    pub fn hardware_profile(&self) -> HardwareProfile {
        self.inner.hardware_profile()
    }

    pub fn wants_meters(property_id: u32, flags: u16) -> bool {
        property_id == DSPRO_FPGA_PROP_ID && flags == TUNNEL_FLAG_METER
    }

    /// SG4000 v2 output channel -> S32 physical output (0..15 XLR, 16..23 ADAT1/AES3, 24..27 Phones).
    pub const fn rx_to_physical(local_ch: u16) -> u8 {
        if local_ch < 16 {
            local_ch as u8
        } else if local_ch >= 32 && local_ch < 40 {
            (local_ch - 16) as u8
        } else if local_ch >= 48 && local_ch < 52 {
            (local_ch - 24) as u8
        } else {
            NO_CHANNEL
        }
    }

    /// SG4000 v2 input channel -> S32 physical input (0..31 XLR preamps).
    pub const fn tx_to_physical(ch: u16) -> u8 {
        if ch < 32 { ch as u8 } else { NO_CHANNEL }
    }
}

impl SoundGridDevice for DsproS32 {
    fn profile(&self) -> NodeProfile {
        self.inner.profile()
    }

    fn handle_tunnel(
        &mut self,
        req: &TunnelRequest<'_>,
        backend: &mut dyn IoControlBackend,
        reply: &mut [u8],
    ) -> TunnelResult {
        self.inner.handle_tunnel(req, backend, reply)
    }

    fn clock_status_ex(&self, out: &mut [(u32, u32)]) -> Option<usize> {
        self.inner.clock_status_ex(out)
    }
}
