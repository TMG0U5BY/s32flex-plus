#!/usr/bin/env python3
# Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
"""Rebuild the SoundGrid MCU firmware for its loader slot (0x08009000, 80 KB).

Builds `s32-fw` with S32_SLOT_BASE / S32_SLOT_SIZE (the vector table and
Reset_Handler move to the slot base), converts the ELF to a raw binary, stamps
the Behringer image header with the slot base check and XOR-masks it for the
stock USB-HID bootloader.

Usage:
    relink_sg.py [--base 0x08009000] [--size 0x14000] [--out-dir build] \
        [--name s32flex_sg_slot] [--key tools/s32_mcu_xorkey.bin]

Outputs: <out-dir>/<name>_plain.bin and <out-dir>/<name>_mcubin.bin (cipher).
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MCU = ROOT / "mcu"
sys.path.insert(0, str(Path(__file__).resolve().parent))
import mcu_image  # noqa: E402


def find_tool(name: str) -> str:
    env = os.environ.get(name.upper().replace("-", "_"))
    if env:
        return env
    found = shutil.which(name)
    if found:
        return found
    # LLVM tools shipped inside the Rust sysroot.
    rustc = os.environ.get("RUSTC") or shutil.which("rustc")
    if rustc:
        try:
            sysroot = subprocess.check_output([rustc, "--print", "sysroot"], text=True).strip()
            vv = subprocess.check_output([rustc, "-vV"], text=True)
            host = next(l.split(":", 1)[1].strip() for l in vv.splitlines() if l.startswith("host:"))
            cand = Path(sysroot) / "lib" / "rustlib" / host / "bin" / f"llvm-{name}"
            if cand.exists():
                return str(cand)
        except Exception:
            pass
    sys.exit(f"error: {name} not found (set {name.upper().replace('-', '_')} or add Rust tools to PATH)")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", default="0x08009000")
    ap.add_argument("--size", default="0x14000")
    ap.add_argument("--out-dir", default=str(ROOT / "build"))
    ap.add_argument("--name", default="s32flex_sg_slot")
    ap.add_argument("--key", default=str(ROOT / "tools" / "s32_mcu_xorkey.bin"))
    ap.add_argument("--tag", default="S32 ")
    ap.add_argument("--no-build", action="store_true")
    a = ap.parse_args()

    base, size = int(a.base, 0), int(a.size, 0)
    out_dir = Path(a.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    elf = MCU / "target" / "thumbv7m-none-eabi" / "release" / "s32-fw"

    if not a.no_build:
        env = os.environ.copy()
        env["S32_SLOT_BASE"] = hex(base)
        env["S32_SLOT_SIZE"] = hex(size)
        cargo = os.environ.get("CARGO") or shutil.which("cargo") or sys.exit("error: cargo not found")
        cmd = [cargo, "build", "-p", "s32-fw", "--target", "thumbv7m-none-eabi", "--release"]
        print("+", " ".join(cmd), f"(S32_SLOT_BASE={base:#x} S32_SLOT_SIZE={size:#x})")
        subprocess.run(cmd, cwd=MCU, env=env, check=True)
    if not elf.exists():
        sys.exit(f"error: {elf} missing (build first or drop --no-build)")
    if elf.stat().st_mtime < max((MCU / "s32-fw" / "src").rglob("*.rs"), key=lambda p: p.stat().st_mtime).stat().st_mtime and a.no_build:
        print("warning: ELF is older than the sources (--no-build)")

    objcopy = find_tool("objcopy")
    raw_path = out_dir / f"{a.name}.raw"
    subprocess.run([objcopy, "-O", "binary", str(elf), str(raw_path)], check=True)
    raw = raw_path.read_bytes()
    if len(raw) > size:
        sys.exit(f"error: raw image {len(raw):#x} exceeds slot size {size:#x}")
    sp, reset = struct.unpack_from("<II", raw, 0)
    if not base <= reset < base + len(raw):
        sys.exit(f"error: Reset {reset:#010x} is not inside the slot at {base:#010x} (wrong link base?)")
    if sp >> 24 != 0x20:
        sys.exit(f"error: SP {sp:#010x} is not in SRAM")

    tag = a.tag.encode("latin-1").ljust(4, b" ")[:4]
    key = Path(a.key).read_bytes()
    plain = mcu_image.build_plain(raw, tag, base)
    cipher = mcu_image.xor_mask(plain, key)
    if mcu_image.xor_mask(cipher, key) != plain:
        sys.exit("error: XOR round-trip failed")
    plain_path = out_dir / f"{a.name}_plain.bin"
    cipher_path = out_dir / f"{a.name}_mcubin.bin"
    plain_path.write_bytes(plain)
    cipher_path.write_bytes(cipher)
    print(f"slot {base:#010x}..{base + size:#010x}: raw {len(raw):#x} B, "
          f"plain {len(plain):#x} B ({len(plain) // 2048} blocks), Reset={reset:#010x} SP={sp:#010x}")
    print(f"wrote {plain_path}")
    print(f"wrote {cipher_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
