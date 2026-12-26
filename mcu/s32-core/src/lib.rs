// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! `no_std`, zero-alloc SoundGrid control-plane core for Behringer S32.

#![no_std]

pub mod app;
pub mod fpga;
pub mod gain;
pub mod identity;
pub mod lag;
pub mod phantom;
pub mod preamp;
pub mod regs;
pub mod sched;
pub mod servo;
pub mod timebase;
