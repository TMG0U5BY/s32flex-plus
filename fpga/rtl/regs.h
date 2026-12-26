// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
// S32 FPGA-MCU SPI register map (mirrored in mcu/s32-core/src/regs.rs)
localparam [31:0] REG_ID_MAGIC       = 32'h53333202;

localparam [14:0] REG_ID             = 15'h0000;
localparam [14:0] REG_CTRL           = 15'h0001;
localparam [14:0] REG_MAC_HI         = 15'h0002;
localparam [14:0] REG_MAC_LO         = 15'h0003;
localparam [14:0] REG_NCO_STEP       = 15'h0004;
localparam [14:0] REG_TICK_LO        = 15'h0005;
localparam [14:0] REG_TICK_HI        = 15'h0006;
localparam [14:0] REG_ST_NOW         = 15'h0007;
localparam [14:0] REG_ST_LOAD_TLO    = 15'h0008;
localparam [14:0] REG_ST_LOAD_THI    = 15'h0009;
localparam [14:0] REG_ST_LOAD_VAL    = 15'h000A;
localparam [14:0] REG_BEACON_TRANS   = 15'h000B;
localparam [14:0] REG_BEACON_VAL     = 15'h000C;
localparam [14:0] REG_SHADOW_TOKEN   = 15'h000D;
localparam [14:0] REG_ACT_ST         = 15'h000E;
localparam [14:0] REG_ACT_CTRL       = 15'h000F;
localparam [14:0] REG_GAIN_TARGET    = 15'h0010;
localparam [14:0] REG_GAIN_COMMIT    = 15'h0011;
localparam [14:0] REG_METER_CTRL     = 15'h0012;
localparam [14:0] REG_PHY_MDIO       = 15'h0013;
localparam [14:0] REG_RX_CTRL        = 15'h0014;
localparam [14:0] REG_RX_TS_LO       = 15'h0015;
localparam [14:0] REG_RX_TS_HI       = 15'h0016;
localparam [14:0] REG_TX_CTRL        = 15'h0017;
localparam [14:0] REG_RX_FILL        = 15'h0018;
localparam [14:0] REG_ACTIVE_TOKEN   = 15'h0019;

localparam [14:0] REG_CNT_BAD_A      = 15'h001A;
localparam [14:0] REG_CNT_BAD_B      = 15'h001B;
localparam [14:0] REG_CNT_DROP_A     = 15'h001C;
localparam [14:0] REG_CNT_DROP_B     = 15'h001D;
localparam [14:0] REG_CNT_RX_REJ     = 15'h001E;
localparam [14:0] REG_CNT_RX_ACC     = 15'h001F;
localparam [14:0] REG_CNT_TX_LOST_A  = 15'h0020;
localparam [14:0] REG_CNT_TX_LOST_B  = 15'h0021;
localparam [14:0] REG_CNT_CTRL_DROP  = 15'h0022;
localparam [14:0] REG_CNT_MISSES     = 15'h0023;
localparam [14:0] REG_RATE           = 15'h0024;

localparam [14:0] REG_TX_TABLE_BASE  = 15'h0100;
localparam [14:0] REG_RX_TABLE_BASE  = 15'h0180;
localparam [14:0] REG_METER_BASE     = 15'h0200;
localparam [14:0] REG_RX_WIN_BASE    = 15'h0800;
localparam [14:0] REG_TX_WIN_BASE    = 15'h1000;

localparam [31:0] NCO_STEP_NOMINAL   = 32'd131941395;
localparam [31:0] NCO_STEP_MIN       = 32'd131915007;
localparam [31:0] NCO_STEP_MAX       = 32'd131967783;
