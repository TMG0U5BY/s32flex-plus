// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! S32 FPGA-MCU SPI register map (mirrored in fpga/rtl/regs.vh).

pub const REG_ID_MAGIC: u32 = 0x5333_3202;

pub const REG_ID: u16 = 0x0000;
pub const REG_CTRL: u16 = 0x0001;
pub const REG_MAC_HI: u16 = 0x0002;
pub const REG_MAC_LO: u16 = 0x0003;
pub const REG_NCO_STEP: u16 = 0x0004;
pub const REG_TICK_LO: u16 = 0x0005;
pub const REG_TICK_HI: u16 = 0x0006;
pub const REG_ST_NOW: u16 = 0x0007;
pub const REG_ST_LOAD_TLO: u16 = 0x0008;
pub const REG_ST_LOAD_THI: u16 = 0x0009;
pub const REG_ST_LOAD_VAL: u16 = 0x000A;
pub const REG_BEACON_TRANS: u16 = 0x000B;
pub const REG_BEACON_VAL: u16 = 0x000C;
pub const REG_SHADOW_TOKEN: u16 = 0x000D;
pub const REG_ACT_ST: u16 = 0x000E;
pub const REG_ACT_CTRL: u16 = 0x000F;
pub const REG_GAIN_TARGET: u16 = 0x0010;
pub const REG_GAIN_COMMIT: u16 = 0x0011;
pub const REG_METER_CTRL: u16 = 0x0012;
pub const REG_PHY_MDIO: u16 = 0x0013;
pub const REG_RX_CTRL: u16 = 0x0014;
pub const REG_RX_TS_LO: u16 = 0x0015;
pub const REG_RX_TS_HI: u16 = 0x0016;
pub const REG_TX_CTRL: u16 = 0x0017;
pub const REG_RX_FILL: u16 = 0x0018;
pub const REG_ACTIVE_TOKEN: u16 = 0x0019;

pub const REG_CNT_BAD_A: u16 = 0x001A;
pub const REG_CNT_BAD_B: u16 = 0x001B;
pub const REG_CNT_DROP_A: u16 = 0x001C;
pub const REG_CNT_DROP_B: u16 = 0x001D;
pub const REG_CNT_RX_REJ: u16 = 0x001E;
pub const REG_CNT_RX_ACC: u16 = 0x001F;
pub const REG_CNT_TX_LOST_A: u16 = 0x0020;
pub const REG_CNT_TX_LOST_B: u16 = 0x0021;
pub const REG_CNT_CTRL_DROP: u16 = 0x0022;
pub const REG_CNT_MISSES: u16 = 0x0023;
pub const REG_RATE: u16 = 0x0024;

pub const RATE_DBL: u32 = 1 << 0;

pub const REG_TX_TABLE_BASE: u16 = 0x0100;
pub const REG_RX_TABLE_BASE: u16 = 0x0180;
pub const REG_METER_BASE: u16 = 0x0200;
pub const REG_RX_WIN_BASE: u16 = 0x0800;
pub const REG_TX_WIN_BASE: u16 = 0x1000;

pub const NCO_STEP_NOMINAL: u32 = 131_941_395;
pub const NCO_STEP_MIN: u32 = 131_915_007;
pub const NCO_STEP_MAX: u32 = 131_967_783;

// REG_CTRL bit positions
pub const CTRL_BEACON_EN: u32 = 1 << 0;
pub const CTRL_BEACON_VLAN: u32 = 1 << 1;
pub const CTRL_BEACON_PORT_B: u32 = 1 << 2;
pub const CTRL_CODEC_NRST: u32 = 1 << 3;
pub const CTRL_A_TX: u32 = 1 << 4;
pub const CTRL_B_TX: u32 = 1 << 5;
pub const CTRL_A_RX: u32 = 1 << 6;
pub const CTRL_B_RX: u32 = 1 << 7;
pub const CTRL_STAT_CS2000_DONE: u32 = 1 << 16;
pub const CTRL_STAT_PLL_LOCK: u32 = 1 << 17;
pub const CTRL_STAT_PLL_AUX: u32 = 1 << 18;
