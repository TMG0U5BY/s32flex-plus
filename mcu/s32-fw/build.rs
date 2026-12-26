// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Passes the S32 linker script to the firmware binary only.
//!
//! `S32_SLOT_BASE` / `S32_SLOT_SIZE` select the link address (default: the
//! normal app slot at 0x08002000, 248 KB). The SoundGrid slot uses
//! 0x08009000 / 0x14000 (tools/relink_sg.py sets these).

use std::env;
use std::fs;
use std::path::PathBuf;

fn main() {
    let dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let base = env::var("S32_SLOT_BASE").unwrap_or_else(|_| "0x08002000".into());
    let size = env::var("S32_SLOT_SIZE").unwrap_or_else(|_| "0x3E000".into());
    let base_v = u32::from_str_radix(base.trim_start_matches("0x"), 16).expect("S32_SLOT_BASE must be hex");
    let size_v = u32::from_str_radix(size.trim_start_matches("0x"), 16).expect("S32_SLOT_SIZE must be hex");
    assert!(base_v % 2048 == 0 && size_v % 2048 == 0, "slot base and size must be 2 KB aligned");
    assert!(base_v >= 0x0800_2000 && base_v + size_v <= 0x0804_0000, "slot outside the MCU app flash");

    let template = fs::read_to_string(dir.join("link.ld")).unwrap();
    let script = template
        .replace("@FLASH_ORIGIN@", &format!("{base_v:#010x}"))
        .replace("@FLASH_LENGTH@", &format!("{size_v:#x}"));
    let out = PathBuf::from(env::var("OUT_DIR").unwrap()).join("s32-fw-link.ld");
    fs::write(&out, script).unwrap();

    println!("cargo:rustc-link-search={}", dir.display());
    println!("cargo:rustc-link-arg-bins=-T{}", out.display());
    println!("cargo:rustc-link-arg-bins=--gc-sections");
    println!("cargo:rustc-link-arg-bins=-Map={}", PathBuf::from(env::var("OUT_DIR").unwrap()).join("s32-fw.map").display());
    println!("cargo:rerun-if-changed=link.ld");
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=S32_SLOT_BASE");
    println!("cargo:rerun-if-env-changed=S32_SLOT_SIZE");
}
