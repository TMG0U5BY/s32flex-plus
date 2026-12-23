# S32Flex+

Open-source SoundGrid FPGA and MCU firmware for the Behringer S32 stagebox.

S32Flex+ is based on [S32flex](https://github.com/soundflex-audio/s32flex) and adds features on top of it (5 s Mute All reset, link and activity LEDs, prebuilt images and flasher).

## Hardware

Verified on the hardware revision equipped with Lattice ECP5 `LFE5U-25F`, GigaDevice `GD32F303`, and 2x `KSZ8081` Ethernet PHYs. Other hardware revisions are untested.

## Install on an S32 (prebuilt images)

`prebuilt/` holds the ready-to-flash SoundGrid images:

- `s32flex_fpga.bit` — FPGA bitstream (port A and port B are SoundGrid / LAG ports).
- `s32flex_mcubin.bin` — MCU image.

Steps on macOS or Linux (needs `python3`; on macOS also `python3 -m pip install hidapi`):

1. Unplug power from the S32. Keep the network cables connected as you like.
2. Plug the USB cable into the S32.
3. Apply power while USB is plugged in. The box stays in the bootloader (`1397:00f7`).
4. Run:

   ```bash
   ./flash.sh list      # must show the device
   ./flash.sh install   # write FPGA, write MCU, start
   ```

5. Power-cycle the box. It starts the SoundGrid app.

`./flash.sh fpga` and `./flash.sh mcu` write one image only. `./flash.sh start` leaves the bootloader. The images are checked against `prebuilt/SHA256SUMS` before a write.

The stock bootloader cannot be overwritten. To go back to the Behringer firmware, run the stock Behringer S32 firmware 3.1 update while the box is in bootloader mode.

On Linux, add `tools/99-behringer-update.rules` (from OpenStagebox) to get access to the HID device without root, or run the commands once as root.

### Behaviour of the MCU image

- Hold **Mute All** for 5 s: the box resets. A short press keeps the normal mute function.
- **Port A LED** (bicolor): green = port A link is up, red = port A link is down.
- **Port B LED** (bicolor): green flash = received traffic (100 ms pulse), red = off.
- Remote identify lights all four LEDs.
- Port B is a SoundGrid switch port (LAG member). With both links up, the box probes for a loop and falls back to single-port operation on a plain switch.

The LED pin-to-colour map comes from the stock firmware table. It is not yet confirmed on hardware.

## Layout

- `fpga/`: ECP5 RTL, integrated testbench, and Yosys / `nextpnr-ecp5` / `ecppack` build script (`run.py`).
- `mcu/s32-core/`: Control-plane, preamp/48V, clock servo, and FPGA register logic.
- `mcu/s32-fw/`: Bare-metal `GD32F303` firmware (`thumbv7m-none-eabi`).
- `mcu/tools/s32_image.py`: Firmware image header CRC and XOR packer/verifier.
- `prebuilt/`: Prebuilt FPGA bitstream and MCU image for `./flash.sh`.
- `tools/`: `s32flash.py` (USB-HID bootloader flasher), `mcu_image.py`, and the S32 image key.
- `flash.sh`: Flash script for the prebuilt images.

## Build

FPGA simulation and bitstream (requires `iverilog`, `yosys`, `nextpnr-ecp5`, `ecppack`):

```bash
python fpga/run.py sim
python fpga/run.py synth
```

MCU tests and bare-metal firmware:

```bash
cd mcu
cargo test -p s32-core
cargo build -p s32-fw --target thumbv7m-none-eabi --release
```

Pack the MCU image (`--key tools/s32_mcu_xorkey.bin` is the default path of `tools/s32flash.py`):

```bash
python mcu/tools/s32_image.py pack fw.raw ../tools/s32_mcu_xorkey.bin ../prebuilt/s32flex_mcubin.bin --tag "S32 "
```

## Firmware Assets

This repository does not include stock Behringer firmware binaries. The S32 image XOR key is in `tools/s32_mcu_xorkey.bin` so that `flash.sh` can check the MCU image header before it writes; the same key is published in OpenStagebox.

## License

GPL-3.0-only ([LICENSE](LICENSE)).

## Credit

S32Flex+ uses work from these projects:

- [WavesProtocol](https://github.com/shaneyake/WavesProtocol) — original reverse engineering of the Waves SoundGrid Layer-2 protocol.
- [SoundFlex](https://github.com/soundflex-audio/soundflex) — Rust SoundGrid protocol library used by the MCU firmware.
- [OpenStagebox](https://github.com/OpenMixerProject/OpenStagebox) — S32 hardware details, the USB-HID bootloader flasher (`tools/s32flash.py`), the image packer (`tools/mcu_image.py`), and the udev rule.
- [OpenAudioFPGA](https://github.com/OpenMixerProject/OpenAudioFPGA) — S32 FPGA reference used during the AES67 experiments.
- [malarisch/AES67](https://github.com/malarisch/AES67) — AES67 VHDL core tested in earlier experiments. It is not part of the current SoundGrid-only build.
