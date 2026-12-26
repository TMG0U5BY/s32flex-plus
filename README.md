# S32Flex+

S32Flex+ is an all-in-one firmware for the Behringer S32 stagebox. It contains
**SoundGrid** and **AoIP** in one dual-protocol layout, selected at power-on.
Both modes support **48 kHz and 96 kHz**.

S32Flex+ is based on [S32flex](https://github.com/soundflex-audio/s32flex) and adds
the dual-protocol loader, 5 s Mute All reset, link and activity LEDs, AoIP mode,
prebuilt images and flasher.

Copyright (c) 2026 xiaoyu and the S32Flex+ contributors. SoundGrid and the boot
loader are GPL-3.0-only; see `LICENSE`. The AoIP mode sources in `aoip/` keep their
PolyForm Noncommercial 1.0.0 licence; see `aoip/LICENSE.txt`.

## Current status

One firmware set boots two modes:

- **SoundGrid**: both network ports (A and B) are SoundGrid ports.
- **AoIP**: AoIP network audio over port A, with a web page for gain, 48 V and
  output levels.

At power-on, leave **Mute All** released for SoundGrid. Hold **Mute All** for AoIP.
The port A LED is green for SoundGrid and red for AoIP. See `docs/multiboot.md`.

Tested on one S32 unit:

- SoundGrid 48 kHz and 96 kHz loopback passed. All 32 inputs were checked at both
  rates for 48 V control.
- AoIP channel 1 loopback passed at 48 kHz and 96 kHz with the rebuilt `AoIP mode`
  label image, with clean meters and no damaged packets. Other AoIP channels and
  rates are not tested.
- The loader swapped the bitstream areas in both directions and booted both modes.
- 48 V stayed off and inputs 17-32 stayed at relay step 0 (-3 dB).

Limits:

- 44.1 kHz and 88.2 kHz are not supported yet. The clock path is fixed to the
  48 kHz family.
- ADAT is held quiet at 96 kHz. AES3 timing runs at double rate, but its
  channel-status rate bits are not changed yet.
- AoIP uses port A only in the tested build. Swap time and power-loss recovery
  during a swap are not measured.
- Not for live use. Read the safety notes in the AtSB package and keep a SoundGrid
  restore set before flashing.

## Hardware

Verified on the hardware revision with Lattice ECP5 `LFE5U-25F`, GigaDevice
`GD32F303`, and 2x `KSZ8081` Ethernet PHYs. Other hardware revisions are untested.

## Layout

- `fpga/`: SoundGrid ECP5 RTL, integrated testbench, and build script (`run.py`).
- `mcu/s32-core/`: SoundGrid control-plane, preamp/48V, clock servo and FPGA registers.
- `mcu/s32-fw/`: Bare-metal `GD32F303` SoundGrid firmware.
- `mcu/s32-boot/`: Boot loader library (layout, image checks, sector swap, tests).
- `mcu/s32-loader/`: Bare-metal `GD32F303` dual-protocol boot loader.
- `aoip/`: AoIP gateware and firmware sources for the second mode.
- `tools/`: `s32flash.py`, `multiboot_install.py`, `relink_sg.py`, `mcu_image.py`.
- `docs/multiboot.md`: layout, build steps and hardware test notes.
- `prebuilt/` and `flash.sh`: legacy SoundGrid-only images and flasher.

## Build and install

The all-in-one layout uses five images: the loader, the SoundGrid MCU and bitstream,
and the AoIP MCU and bitstream. The commands are in
[docs/multiboot.md](docs/multiboot.md#7-host-tools-and-build). The source repository
does not include the S32 image key or any compiled image in the AtSB export.

1. Remove power from the S32, connect USB, then apply power. The box stays in the
   stock bootloader (USB `1397:00f7`).
2. Build the five images, then run:
   `python3 tools/multiboot_install.py --key <key>`
3. Unplug USB and power-cycle the box. Leave Mute All released for SoundGrid or hold
   it for AoIP.
4. To restore the original firmware, enter the stock bootloader and run the official
   Behringer S32 firmware 3.1 update.

Do not remove USB or power during a write. The legacy `./flash.sh install` writes
only the old SoundGrid-only layout from `prebuilt/`.

## Licence and credit

GPL-3.0-only for the SoundGrid firmware, loader and tools. AoIP sources in `aoip/`
are PolyForm Noncommercial 1.0.0, with MIT notice for the USB stub. See
`LICENSES/` and `THIRD_PARTY_NOTICES.md` in AtSB.

S32Flex+ uses work from:

- [S32flex](https://github.com/soundflex-audio/s32flex)
- [WavesProtocol](https://github.com/shaneyake/WavesProtocol)
- [SoundFlex](https://github.com/soundflex-audio/soundflex)
- [OpenStagebox](https://github.com/OpenMixerProject/OpenStagebox)
- [OpenAudioFPGA](https://github.com/OpenMixerProject/OpenAudioFPGA)
- ATSB AoIP 0.2.0 sources and Inferno-FPGA facts
