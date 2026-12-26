# S32 dual-protocol boot: design (1 MB flash)

Dual-protocol boot loader for the Behringer S32. It boots one of two modes:

- **SoundGrid** (S32Flex+)
- **AoIP** (AoIP network audio)

The mode is chosen at power-on with the **Mute All** button: released = SoundGrid,
held = AoIP. Each mode has one FPGA bitstream and one MCU image. The two bitstream
records sit next to each other in external flash and swap in place when the selected
one is not at offset 0. There is no config page, no menu, and no silent fallback.

Status (2026-12-26): S32Flex+ is one all-in-one firmware set for **SoundGrid** and
**AoIP**, with support for **48 kHz and 96 kHz**. The loader, both MCU slots and both
bitstream records are written on the owner's S32. The loader swaps the bitstream areas
in both directions and boots both modes. SoundGrid 48/96 kHz audio and AoIP channel 1
loopback at 48 and 96 kHz passed. Both modes are functional. The rebuilt AoIP MCU with
the `AoIP mode` label was flashed and passed AoIP channel 1 loopback at 48 and 96 kHz.
Swap timing and power-loss recovery are not measured (section 11).

## 1. Can the MCU configure the ECP5 directly from a stored offset?

**No, not with the stock hardware.**

- The ECP5 configuration mode is strapped for master SPI. The MCU cannot change
  `CFG[2:0]`. The ECP5 always loads from external flash offset 0.
- The MCU shares the SPI bus with the flash and the ECP5 (`PA5` CLK, `PA7` MOSI/DI,
  `PA6` MISO/DO, `PA0` flash /CS). During configuration the ECP5 and the flash would
  both drive MISO if the MCU tried to act as a virtual flash.
- The MCU internal flash is 248 KB. The SoundGrid bitstream is 358,317 B and the AoIP
  bitstream is 267,195 B. Neither fits, and the MCU cannot read external flash while
  the ECP5 clocks it on the same bus.
- The selected bitstream must therefore be at external flash offset 0 before the ECP5
  is configured. The loader changes offset 0 by swapping the two flash areas.

## 2. What the box gives us

### MCU internal flash (GD32F303, 256 KB, 2 KB blocks)

| Blocks | Address | Size | Use |
|---|---|---|---|
| 0..3 | 0x08000000..0x08001FFF | 8 KB | Stock USB-HID bootloader. Cannot be overwritten |
| 4..0x7F | 0x08002000..0x0803FFFF | 248 KB | Loader and MCU slots |

- The bootloader accepts writes at blocks 4..0x7F. It rejects blocks above 0x7F
  inside the MCU, and blocks above 0x11FF in the external flash.
- The bootloader XOR-decodes the image while it writes. Internal flash holds the
  plain image.
- The image header holds the tag `S32 `, length, header CRC and Reset address.
  `s32flash.py` checks Reset against the target slot base.
- Current images: loader 6,144 B (3 blocks), SoundGrid MCU 71,680 B (35 blocks),
  AoIP MCU 47,104 B (23 blocks).
- At power-on with USB connected, the stock bootloader stays in update mode. Without
  USB, it starts the loader at 0x08002000.

### FPGA config and external SPI flash

- External flash: Winbond **W25Q80, 1 MB (8 Mbit)**, JEDEC `EF 40 14`. The bootloader
  window (blocks 0x1000..0x11FF = SPI 0x000000..0x0FFFFF) is the whole chip.
- Stored bitstream format: 4-byte big-endian length + raw `.bit`. The installer pads
  each record to a 2 KB block; the flash areas are padded to 4 KB sectors.
- ECP5 configuration starts from offset 0. `PROGRAMN` is `PC13`, `DONE` is `PC14`.
- Flash chip select is `PA0`. `PA4` is not the flash select.
- **The MCU can read or write external flash only while the FPGA is held in reset**
  (`PROGRAMN` low). After configuration the ECP5 drives MISO and flash reads return
  zeros. The loader keeps `PROGRAMN` low and jumps to the app; the app configures the
  FPGA itself.
- External flash write (write enable, status, 4 KB sector erase, page program) was
  checked on hardware (section 8).

## 3. External flash layout: two bitstreams, swapped in place

Both bitstreams fit in 1 MB, aligned to 4 KB sectors:

| Area | Size | Content |
|---|---|---|
| 0x000000..0x057FFF | 88 sectors (0x58000) | First record: SoundGrid or AoIP, sector padded |
| 0x058000..0x099FFF | 66 sectors (0x42000) | Second record: the other mode, sector padded |
| 0x09A000..0x0FFFFF | 102 sectors (0x66000) | Free |

- SoundGrid record: 4 + 358,317 B = 358,321 B, padded to 88 sectors.
- AoIP record: 4 + 267,195 B = 267,199 B, padded to 66 sectors.
- Total used: 88 + 66 = 154 sectors.
- Whichever mode is selected sits at offset 0. The other record sits directly after
  it at the size boundary of the record at offset 0.
- Swap at boot, only when the selected bitstream is not at offset 0:
  1. Read the length word at offset 0 to identify the record there.
  2. Validate the target MCU slot (SP in RAM and 8-byte aligned, Reset inside the slot,
     tag, marker, extent, header CRC) before any flash write.
  3. Check both bitstream records (length + CRC) before erasing anything.
  4. Swap the two areas in place on 4 KB sectors with the cycle rotation (A B -> B A).
     No scratch sector is needed; two 4 KB RAM buffers are used. Every used sector is
     erased and programmed once.
  5. Check both records again after the swap.
  6. Release the reset only through the app jump; the app configures the FPGA.
- Boot with the selected bitstream already at offset 0 checks one record and writes
  nothing.
- Cost: a mode change erases and programs 154 sectors. The earlier 5-sector hardware
  test took 246 ms, so expect roughly 8 to 15 s; the full swap has not been timed yet.
- Wear: each switch erases each used sector once. The W25Q80 sector endurance is far
  above this need.
- **Power loss during a swap can damage both bitstreams.** The loader then stops on a
  record check and keeps the FPGA in reset. Recovery: enter the stock USB bootloader
  and run `tools/multiboot_install.py` again.
- **A third mode does not fit on 1 MB.** The free area is 408 KB. See section 12 for
  the 4 MB plan.

## 4. MCU layout with the permanent loader

| Blocks | Address | Size | Content |
|---|---|---|---|
| 4..11 | 0x08002000..0x08005FFF | 16 KB | **Loader** slot (image uses blocks 4..6) |
| 12..17 | 0x08006000..0x08008FFF | 12 KB | Free (legacy stock slot, unused) |
| 18..57 | 0x08009000..0x0801CFFF | 80 KB | SoundGrid MCU slot (image uses 18..52) |
| 58..126 | 0x0801D000..0x0803F7FF | 138 KB | AoIP MCU slot (image uses 58..80) |
| 127 | 0x0803F800..0x0803FFFF | 2 KB | Not used (no config page) |

- Loader target size is 8 KB; the slot allows up to 16 KB.
- SoundGrid and AoIP images are relinked to their slot base. Each app sets
  `SCB->VTOR` to its own base before it enables interrupts. `link.ld` takes the slot
  base and size as build parameters.
- Loader jump: disable interrupts, set `VTOR` to the slot base, set `MSP` from slot
  word 0, branch to slot word 1. The loader keeps the reset clock (HSI 8 MHz) and
  starts no PLL, so the app sees clean `RCC` state and runs its normal clock init.
- The loader never writes internal flash. It holds `PROGRAMN` low and leaves FPGA
  configuration to the selected app.

## 5. Power-on selection

The only user input used is the **Mute All** button (PB11, active low).

- Mute All **released** at power-on: SoundGrid.
- Mute All **held** at power-on (checked 50 ms after start): AoIP.
- LEDs: port A green = SoundGrid, port A red = AoIP. All LEDs blinking = loader
  stopped on an error; the FPGA stays in reset.
- A full 5 s hold after boot is still the SoundGrid app reset. The loader is no longer
  running then.

## 6. Loader flow

1. Minimal init: HSI clock, GPIO (LEDs, PB11, SPI1 pins, `PROGRAMN` low at once),
   USART1 debug output.
2. Wait 50 ms, read PB11: held = AoIP, released = SoundGrid.
3. Validate the target MCU slot. Stop on error; no fallback.
4. Read the length word at external flash offset 0 to detect the mode there. If it is
   not the target, check both bitstream records and swap the two areas.
5. Check the bitstream record(s) again. Stop on error; no fallback.
6. Set the mode LED. Keep `PROGRAMN` low; disable interrupts, set `VTOR` and `MSP`,
   and jump to the target MCU slot reset. The selected app configures the FPGA.
7. On any validation or flash error: blink all LEDs and stay in the loader with the
   FPGA in reset.

## 7. Host tools and build

- `tools/multiboot_install.py`: writes loader, both MCU slots and both bitstream
  records through the stock USB-HID bootloader. It checks image tags, slot bases,
  header CRCs, bitstream lengths and bitstream record CRCs before writing.
  `--dry-run` lists the blocks without opening a box. It does **not** send `go`:
  unplug USB and power-cycle after the write.
- `tools/s32flash.py`: `--first-block` option for `flash` and `fpga`; checks block
  ranges and validates Reset against the target slot base.
- `tools/relink_sg.py`: builds `s32-fw` at base `0x08009000`, size `0x14000`, and
  writes the SoundGrid slot image to `build/`.
- `aoip/`: AoIP gateware and firmware sources for the second mode. `make -C aoip synth`
  builds `aoip/build/top.bit`; `make -C aoip fw-pack` builds the AoIP MCU slot image.
  The key is not in the source export; pass `MCU_KEY=<key>` and `--key <key>`.

Dry-run output for the current images:

- loader: MCU blocks 4..6 (3 blocks, 0x1800)
- SoundGrid MCU: MCU blocks 18..52 (35 blocks, 0x11800)
- AoIP MCU: MCU blocks 58..80 (23 blocks, 0xb800)
- SoundGrid bitstream record: external blocks 0x1000..0x10AE (175 blocks, 358,400 B)
- AoIP bitstream record: external blocks 0x10B0..0x1132 (131 blocks, 268,288 B)

Build the five images (tools from `PATH`):

```bash
# Boot helper tests (host only)
cd mcu && cargo test -p s32-core && cargo test -p s32-boot

# SoundGrid bitstream and MCU slot
python3 fpga/run.py synth
python3 tools/relink_sg.py --key tools/s32_mcu_xorkey.bin

# Loader MCU
cd mcu
cargo build -p s32-loader --target thumbv7m-none-eabi --release
arm-none-eabi-objcopy -O binary target/thumbv7m-none-eabi/release/s32-loader ../build/s32loader_fw.raw
cd ..
python3 tools/mcu_image.py pack build/s32loader_fw.raw tools/s32_mcu_xorkey.bin \
  build/s32loader_mcubin.bin --tag "S32 " --base 0x08002000 \
  --plain build/s32loader_plain.bin

# AoIP bitstream and MCU slot
make -C aoip synth
make -C aoip fw-pack MCU_KEY=../tools/s32_mcu_xorkey.bin

# Check images and block list without a box
python3 tools/multiboot_install.py --dry-run --key tools/s32_mcu_xorkey.bin
```

## 8. Hardware check history

### 2026-12-25: external flash and bootloader limits

- External SPI flash: JEDEC `EF 40 14` = Winbond W25Q80, 1 MB. SFDP header
  `53 46 44 50 05 01 00 FF`. No memory above 1 MB.
- Flash read before FPGA configuration returned the bitstream record at offset 0.
  Reads return zeros after the FPGA is configured.
- `PA0` (active low) is flash chip select; `PA4` is not.
- Bootloader block writes: blocks 0x40 and 0x7F accepted; block 0x13BE rejected.
  Test data left in internal blocks 0x40 and 0x7F (unused, harmless).

### 2026-12-26: SPI write and swap prototype

- `PA0` must be set to output again before flash access after boot; the FPGA boot
  helper leaves it as an input.
- With `PROGRAMN` low, JEDEC ID and offset 0 reads work.
- Sector erase and page program passed on sector 0xE0000: 0 bad bytes in 4096 B.
- 5-sector swap test on free sectors 0xE0000..0xE4FFF (A = 2, B = 3): swap finished
  in 246 ms, readback 0 bad bytes, B + A order correct. Test data remains in that
  free area.
- Host swap tests cover 88 + 66 sectors and swap back.

### 2026-12-26: dual-protocol layout and SoundGrid boot

- Flashed with `multiboot_install.py`: loader blocks 4..6 (3/3), SoundGrid MCU
  blocks 18..52 (35/35), AoIP MCU blocks 58..80 (23/23), SoundGrid bitstream record
  blocks 0x1000..0x10AE (175/175), AoIP bitstream record blocks 0x10B0..0x1132
  (131/131). All writes OK.
- Booted without USB in SoundGrid mode: loader validates the images and jumps to the
  SoundGrid MCU slot. SoundGrid link is active at 100 Mbps.
- 48 kHz and 96 kHz channel 2 loopback passed on the new gateware:
  - 48 kHz: amp 0.261461 (-11.65 dBFS), RMS 0.184881, peak 0.261561, off about
    -127 to -131 dBFS.
  - 96 kHz: amp 0.261356 (-11.66 dBFS), RMS 0.184807, peak 0.261440, off about
    -122 dBFS.
- 96 kHz fix: double-rate TDM input timing now uses `phase[5:1]` for bit index and
  `phase[8:6]` for slot index (previously `phase[4:1]` / `phase[8:5]`). Converter
  reset and rate release also changed for double rate.
- 48 V control: all 32 inputs were toggled at 96 kHz in the control page, then the
  owner checked all 32 inputs at 48 kHz and 96 kHz. All 48 V was left off after the
  test.

### 2026-12-26: AoIP boot and channel 1 loopback

- Booted AoIP by holding Mute All at power-on. The loader swapped the two bitstream
  areas and started the AoIP MCU and bitstream. The S32 was at 96000 Hz with PLL
  96000 Hz.
- DVS was stopped; started it in the DVS app. DVS ran as device 0 at 96 kHz.
  S32 RX01 was subscribed to `01@313-Macbook`. DVS input 1 captured the S32 TX01
  return.
- 96 kHz run, 1 kHz tone at -14 dBFS on DVS output 1:
  - S32 input 1 meter: -14 dB. S32 output 1 meter: -14 dB on each sample.
  - DVS input 1 capture: RMS 0.1500, peak 0.2122, 1 kHz amplitude -13.47 dBFS.
  - S32 RX state `[3, 0, ...]`, `damaged = 0`, `gaps = 0`.
- 48 kHz run, after the swap-back check. The S32 booted AoIP at its default 48 kHz.
  DVS was set to 48 kHz (device 0), and S32 RX01 was subscribed to
  `01@313-Macbook`.
  - S32 rate 48000 Hz, PLL 48000 Hz, converter cell `[127, 128]`.
  - 1 kHz tone at -14 dBFS on DVS output 1:
    - S32 input 1 meter: -14 dB. S32 output 1 meter: -14 dB on each sample.
    - DVS input 1 capture: RMS 0.1501, peak 0.2120, 1 kHz amplitude -13.46 dBFS.
    - S32 RX state `[3, 0, ...]`, `damaged = 0`, `gaps = 0`.
- After the tone stopped in each run, S32 input 1 and output 1 returned to -94 dB.
  The tone was stopped. DVS was left running with the channel 1 routes in place.
  48 V stayed off.
- AoIP channel 1 was checked at 48 and 96 kHz. Other AoIP channels and other rates
  are not checked yet.
- Swap back to SoundGrid works (owner check). The loader swaps in both directions, and
  both modes are functional.
- Not measured: swap time. Not tested: power loss during a swap.

### 2026-12-26: AoIP label rebuild flash and 48/96 kHz loopback

- Flashed only the rebuilt AoIP MCU slot (blocks 58..80, 47,104 B) with
  `tools/s32flash.py ... flash build/aoip_slot_mcubin.bin --first-block 58 --no-go
  --key tools/s32_mcu_xorkey.bin --tag "S32 "`. All 23/23 blocks wrote OK in 2.0 s.
  SHA256 `7e8f4b17f3228e96cf41fce9f4c566f9d8682644b4bc9c5d32b7e81ded73ce31`. The
  loader, SoundGrid images and AoIP bitstream were unchanged.
- Booted AoIP by holding Mute All at power-on; port A LED was red. The S32 web page
  `/s` reported `label: "AoIP mode"`.
- 48 kHz run: S32 rate 48000 Hz, PLL 48000 Hz, converter cell `[127, 128]`. S32 RX01
  was subscribed to `01@313-Macbook`. With a 1 kHz tone at -14 dBFS on DVS output 1:
  - S32 input 1 meter: -14 dB. S32 output 1 meter: -14 dB on each sample.
  - DVS input 1 capture: RMS 0.150139, peak 0.211904, 1 kHz amplitude 0.212329
    (-13.46 dBFS).
  - S32 RX state `[3, 0, ...]`, `damaged = 0`, `gaps = 0`.
- 96 kHz run: S32 set to 96000 Hz, PLL 96000 Hz, converter cell `[127, 128]`; DVS
  device 0 set to 96 kHz. Same 1 kHz tone at -14 dBFS on DVS output 1:
  - S32 input 1 meter: -14 dB. S32 output 1 meter: -14 dB on each sample.
  - DVS input 1 capture: RMS 0.150127, peak 0.212279, 1 kHz amplitude 0.2123
    (-13.46 dBFS).
  - S32 RX state `[3, 0, ...]`, `damaged = 0`, `gaps = 0`.
- After the tone stopped in each run, S32 input 1 and output 1 returned to -94 dB.
  The tone was stopped. DVS was left running with the channel 1 routes in place.
  S32 and DVS were returned to 48 kHz after the test. 48 V stayed off and outputs
  stayed disconnected.
- AoIP channel 1 was checked at 48 and 96 kHz with the rebuilt label image. Other
  AoIP channels and other rates are not checked yet.

## 9. Host-tested code and checks

- `mcu/s32-boot`: layout, image checks, CRC, sector swap and `select_mode`. No config
  page, no menu, no fallback, no internal flash writes.
  `cargo test -p s32-boot`: 26 tests pass (6 unit, 8 loader integration, 6 archive,
  6 picker).
- `mcu/s32-core`: control-plane, clock servo and 48 V tests pass.
- FPGA simulation: 10 integrated tests pass, including 48/96 kHz loopback and rate
  change transients. Synthesis passes.
- Fixed expected bitstream record CRCs live in `mcu/s32-boot/src/layout.rs`:
  SoundGrid length 358,317 / CRC `0xF9BB5EDB`, AoIP length 267,195 / CRC `0xD7CE5071`.
  Update them and the installer constants if either bitstream changes.
- Installer refuses a changed bitstream length or record CRC, a bad MCU tag/CRC, or a
  Reset outside the target slot.
- Remaining risk: a power loss during a swap can damage both bitstreams. The loader
  stops on the record check; recovery is over USB with the stock bootloader.

## 10. Current images

| Image | Path | Size | SHA256 |
|---|---|---|---|
| Loader MCU | `build/s32loader_mcubin.bin` | 6,144 B | `0d67d0b280ba58f04028b34a3ef5a1c383dd1d468ba06a530804e5f55afd935d` |
| SoundGrid MCU | `build/s32flex_sg_slot_mcubin.bin` | 71,680 B | `b23977fec2205dc62e65a6ab6857e65a809f79f3a554d49e049731abb8cc546c` |
| SoundGrid bitstream | `fpga/build/top.bit` | 358,317 B | `030b14ae6a60817f8715b8a37e6d1802974da67dd64e3452d09886fa4b20128f` |
| AoIP MCU | `build/aoip_slot_mcubin.bin` | 47,104 B | `7e8f4b17f3228e96cf41fce9f4c566f9d8682644b4bc9c5d32b7e81ded73ce31` |
| AoIP bitstream | `aoip/build/top.bit` | 267,195 B | `a5ddeda226a7c81e32eb2640a1ea2b65d03e118afb0e7d49403341b5fdb310c9` |

The AoIP MCU label is `AoIP mode`. The rebuilt image was flashed and tested in
section 8. The loader, SoundGrid MCU and SoundGrid bitstream are unchanged. The AoIP
bitstream is unchanged.

Image headers:

- Loader: raw 4,892 B (`0x131c`), packed 6 KB, Reset `0x08002151`, header CRC
  `0xdfd221f0`.
- SoundGrid MCU: raw 71,668 B (`0x117f4`), packed `0x11800` (35 blocks), Reset
  `0x08009151`, header CRC `0xaa600310`.
- AoIP MCU: raw 46,300 B (`0xb4dc`), packed `0xb800` (23 blocks), Reset
  `0x0801d151`, header CRC `0x408bb5db`.

## 11. Multiboot hardware test status (owner approval required for flash writes)

Fresh approval is required before any flash write with exact image hashes. The
rebuilt AoIP MCU flash and the tests below were approved and done on the owner's S32
(section 8).

Done:

- SoundGrid boot and 48/96 kHz audio (section 8).
- Power-on with Mute All held: the loader swapped the 154 sectors and booted AoIP.
- AoIP at 96 and 48 kHz: channel 1 input/output loopback passed with the rebuilt
  `AoIP mode` label image.
- Swap back to SoundGrid works (owner check). Both modes are functional.

Still open:

1. Record the swap time in each direction.
2. Optional recovery test: interrupt power during a swap, then enter the stock USB
   bootloader and run `tools/multiboot_install.py` again.
3. Check AoIP channels other than 1 and rates other than 48 and 96 kHz if needed.

## 12. 4 MB three-mode plan (host-tested logic only)

Mode order: SoundGrid, AoIP, Stock. This needs a larger flash (W25Q32 4 MB or
W25Q64 8 MB); the 1 MB W25Q80 cannot hold three bitstreams.

Flash layout (4 KB sectors, 4 MB total):

- boot copy: sector 0, 0x90 sectors (0x90000); ECP5 boots here
- SoundGrid archive: sector 0x90, 0x51 sectors (0x51000)
- AoIP archive: sector 0xE1, 0x90 sectors (0x90000, size placeholder)
- Stock archive: sector 0x171, 0x90 sectors (0x90000)
- end at sector 0x201 (~2 MB); rest free

`mcu/s32-boot/src/archive.rs` (`select_archive_mode`): checks the target MCU slot and
the target archive record before any write; if the boot copy matches, no write; else
copies the record sectors from the archive to offset 0 and checks the boot copy again.
The archive is never written, so power loss during a copy only damages the boot copy
and the next boot copies again. Tests `tests/archive.rs`: 6 pass.

`mcu/s32-boot/src/picker.rs` (three-mode button picker): no press within 1 s =
SoundGrid; short press = AoIP; hold 1 s after press = Stock. Tests `tests/picker.rs`:
6 pass.

Not done: fit the 4 MB flash, write archive slots above 1 MB (the stock bootloader
only reaches 1 MB), add images/constants, wire the picker and archive copy into the
loader.

Copyright (c) 2026 xiaoyu and the S32Flex+ contributors.
