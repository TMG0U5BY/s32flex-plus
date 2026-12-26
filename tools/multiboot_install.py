#!/usr/bin/env python3
# Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
"""Install the S32 dual-protocol boot layout through the stock USB-HID bootloader.

Writes (only when the box is in bootloader mode, USB 1397:00f7):
  internal flash, blocks 4..6       loader            (build/s32loader_mcubin.bin)
  internal flash, blocks 18..52     SoundGrid MCU     (build/s32flex_sg_slot_mcubin.bin)
  internal flash, blocks 58..80     AoIP MCU          (build/aoip_slot_mcubin.bin)
  external flash, block 0x1000..    SoundGrid bitstream record at SPI offset 0
  external flash, block 0x10B0..    AoIP bitstream record at SPI offset 0x58000

No config page and no internal flash writes from the loader: the mode is chosen
at power-on (Mute All held = AoIP, released = SoundGrid).

Does not send the "go" command. Unplug USB and power-cycle to run the loader.
Use --dry-run to check inputs and show the exact block list without a box.
"""
import argparse
import struct
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
import mcu_image  # noqa: E402
import s32flash  # noqa: E402

BLOCK = 2048
LOADER_FIRST_BLOCK = 4
SG_FIRST_BLOCK = 18
AOIP_FIRST_BLOCK = 58
FPGA_FIRST_BLOCK = 0x1000
AOIP_AREA_OFFSET = 0x58000
AOIP_AREA_BLOCK = FPGA_FIRST_BLOCK + AOIP_AREA_OFFSET // BLOCK  # 0x10B0
SG_BITSTREAM_LEN = 358317
AOIP_BITSTREAM_LEN = 267195
SG_BITSTREAM_CRC = 0xF9BB5EDB
AOIP_BITSTREAM_CRC = 0xD7CE5071
SG_MCU_BASE = 0x08009000
SG_MCU_SIZE = 0x14000
AOIP_MCU_BASE = 0x0801D000
AOIP_MCU_SIZE = 0x22800
LOADER_BASE = 0x08002000
LOADER_SIZE = 0x4000


def crc_words(data: bytes) -> int:
    """STM32/GD32 word CRC32 (LE words, poly 0x04C11DB7, init 0xFFFFFFFF)."""
    rem = len(data) % 4
    if rem:
        data = data + b"\xFF" * (4 - rem)
    crc = 0xFFFFFFFF
    for (w,) in struct.iter_unpack("<I", data):
        crc ^= w
        for _ in range(32):
            crc = (((crc << 1) ^ 0x04C11DB7) if crc & 0x80000000 else (crc << 1)) & 0xFFFFFFFF
    return crc


def record_bytes(bit_path: Path, want_len: int, want_crc: int) -> bytes:
    bit = bit_path.read_bytes()
    if len(bit) != want_len:
        sys.exit(f"error: {bit_path}: {len(bit)} bytes, expected {want_len}")
    wire = len(bit).to_bytes(4, "big") + bit
    got = crc_words(wire)
    if got != want_crc:
        sys.exit(f"error: {bit_path}: record CRC {got:#010x} != loader expects {want_crc:#010x}")
    return wire + b"\xFF" * ((-len(wire)) % BLOCK)


def load_mcu(path: Path, key: bytes, base: int, size: int) -> bytes:
    cipher = path.read_bytes()
    if len(cipher) % BLOCK or not BLOCK <= len(cipher) <= size:
        sys.exit(f"error: {path}: {len(cipher):#x} bytes not a whole-block image for a {size:#x} slot")
    plain = mcu_image.xor_mask(cipher, key)
    tag = plain[mcu_image.TAG_OFF:mcu_image.TAG_OFF + 4]
    if tag != b"S32 ":
        sys.exit(f"error: {path}: bad tag {tag!r}")
    reset = struct.unpack_from("<I", plain, 4)[0]
    if not base <= reset < base + len(cipher):
        sys.exit(f"error: {path}: Reset {reset:#010x} not in slot {base:#010x}")
    stored = struct.unpack_from("<I", plain, mcu_image.CRC_OFF)[0]
    if mcu_image.mcu_crc(plain, struct.unpack("<I", tag)[0]) != stored:
        sys.exit(f"error: {path}: header CRC mismatch")
    return cipher


def write_blocks(dev, first_block: int, data: bytes, label: str, dry: bool) -> None:
    if len(data) % BLOCK:
        sys.exit(f"internal error: {label} not block aligned")
    n = len(data) // BLOCK
    print(f"{label}: blocks {first_block}..{first_block + n - 1} "
          f"({first_block:#x}..{first_block + n - 1:#x}, {n} blocks, {len(data)} B)")
    if dry:
        return
    t0 = time.monotonic()
    for i in range(n):
        blk = first_block + i
        if not s32flash.flash_block(dev, blk, data[i * BLOCK:(i + 1) * BLOCK]):
            sys.exit(f"FAILED at block {blk} ({label}); box is incomplete - rerun in bootloader mode")
        if n >= 8 and (i + 1) % 16 == 0:
            print(f"  {label}: {i + 1}/{n} blocks")
    print(f"  {label}: done in {time.monotonic() - t0:.1f} s")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--loader", default=str(ROOT / "build" / "s32loader_mcubin.bin"))
    ap.add_argument("--sg-mcu", default=str(ROOT / "build" / "s32flex_sg_slot_mcubin.bin"))
    ap.add_argument("--aoip-mcu", default=str(ROOT / "build" / "aoip_slot_mcubin.bin"))
    ap.add_argument("--sg-bit", default=str(ROOT / "fpga" / "build" / "top.bit"))
    ap.add_argument("--aoip-bit", default=str(ROOT / "aoip" / "build" / "top.bit"))
    ap.add_argument("--key", default=str(ROOT / "tools" / "s32_mcu_xorkey.bin"))
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--wait", type=float, default=30)
    a = ap.parse_args()

    if not Path(a.key).is_file():
        sys.exit(f"error: key file not found: {a.key} (pass --key; the key is not in the repository)")
    key = Path(a.key).read_bytes()
    loader = load_mcu(Path(a.loader), key, LOADER_BASE, LOADER_SIZE)
    sg = load_mcu(Path(a.sg_mcu), key, SG_MCU_BASE, SG_MCU_SIZE)
    aoip = load_mcu(Path(a.aoip_mcu), key, AOIP_MCU_BASE, AOIP_MCU_SIZE)
    if len(loader) > LOADER_SIZE:
        sys.exit("error: loader exceeds blocks 4..11")
    if len(sg) > SG_MCU_SIZE or len(aoip) > AOIP_MCU_SIZE:
        sys.exit("error: MCU image exceeds its slot")
    sg_rec = record_bytes(Path(a.sg_bit), SG_BITSTREAM_LEN, SG_BITSTREAM_CRC)
    aoip_rec = record_bytes(Path(a.aoip_bit), AOIP_BITSTREAM_LEN, AOIP_BITSTREAM_CRC)
    if len(sg_rec) > AOIP_AREA_OFFSET:
        sys.exit("error: SoundGrid bitstream record exceeds its area")
    if AOIP_AREA_OFFSET + len(aoip_rec) > 0x100000:
        sys.exit("error: AoIP bitstream record exceeds the 1 MB flash")

    print(f"loader  {Path(a.loader)}: {len(loader)//BLOCK} blocks; "
          f"SoundGrid MCU {len(sg)//BLOCK} blocks; AoIP MCU {len(aoip)//BLOCK} blocks")
    print(f"SG bit record {len(sg_rec)//BLOCK} blocks (crc {SG_BITSTREAM_CRC:#010x}); "
          f"AoIP bit record {len(aoip_rec)//BLOCK} blocks (crc {AOIP_BITSTREAM_CRC:#010x})")
    if a.dry_run:
        print("DRY RUN - no device opened, nothing written")
        write_blocks(None, LOADER_FIRST_BLOCK, loader, "loader", True)
        write_blocks(None, SG_FIRST_BLOCK, sg, "SoundGrid MCU", True)
        write_blocks(None, AOIP_FIRST_BLOCK, aoip, "AoIP MCU", True)
        write_blocks(None, FPGA_FIRST_BLOCK, sg_rec, "SoundGrid bitstream record", True)
        write_blocks(None, AOIP_AREA_BLOCK, aoip_rec, "AoIP bitstream record", True)
        return 0

    dev = s32flash.open_device(a.wait)
    try:
        write_blocks(dev, LOADER_FIRST_BLOCK, loader, "loader", False)
        write_blocks(dev, SG_FIRST_BLOCK, sg, "SoundGrid MCU", False)
        write_blocks(dev, AOIP_FIRST_BLOCK, aoip, "AoIP MCU", False)
        write_blocks(dev, FPGA_FIRST_BLOCK, sg_rec, "SoundGrid bitstream record", False)
        write_blocks(dev, AOIP_AREA_BLOCK, aoip_rec, "AoIP bitstream record", False)
        print("all blocks written. 'go' not sent. Unplug USB and power-cycle the box.")
    finally:
        dev.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
