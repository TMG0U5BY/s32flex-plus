# S32Flex+

Open-source SoundGrid FPGA and MCU firmware for the Behringer S32 stagebox.

S32Flex+ is based on [S32flex](https://github.com/soundflex-audio/s32flex) and adds features on top of it (5 s Mute All reset, link and activity LEDs, prebuilt images and flasher).

## Current status: SoundGrid only

S32Flex+ currently runs **SoundGrid only**. Both network ports (port A and port B) are SoundGrid ports.
It does not run AES67, AES50, Dante or any other audio protocol at this time.
The AES67 code from earlier work is not in this build and is not enabled.
More features are planned for future versions.

## Hardware

Verified on the hardware revision equipped with Lattice ECP5 `LFE5U-25F`, GigaDevice `GD32F303`, and 2x `KSZ8081` Ethernet PHYs. Other hardware revisions are untested.

## Install on an S32

This installs S32Flex+ (SoundGrid only) on a Behringer S32. It writes two images from `prebuilt/` into the box:

- `s32flex_fpga.bit` — FPGA image. It runs the SoundGrid audio and the SoundGrid network ports A and B.
- `s32flex_mcubin.bin` — MCU image. It runs the controls, the LEDs and the 5 s reset.

You need:

- A Mac or Linux computer.
- A USB cable.
- Python 3 (`python3`). On macOS, also run `python3 -m pip install hidapi`.

Install steps:

1. Remove the power from the S32. Keep the network cables as they are.
2. Connect the USB cable between the S32 and the computer.
3. Apply power to the S32. The box sees USB first and stops in bootloader mode. It does not start the normal firmware in this mode.
4. Open a terminal in this folder.
5. Run `./flash.sh list`. The output must show `1397:00f7`. If it does not, check the USB cable and power-cycle the box.
6. Run `./flash.sh install`. It writes the FPGA image, writes the MCU image, and starts the box. This takes about 25 s. Do not remove USB or power while it runs.
7. Remove and re-apply power to the S32. The box now runs S32Flex+.
8. Look at the LEDs: port A is green when port A has a link, and red when it has no link.

The script checks both images against `prebuilt/SHA256SUMS` before it writes.

If the write stops with an error, put the box in bootloader mode again (steps 1 to 3) and run `./flash.sh install` again.

To go back to the Behringer firmware, run the stock Behringer S32 firmware 3.1 update while the box is in bootloader mode. The bootloader cannot be overwritten, so this always works.

On Linux, copy `tools/99-behringer-update.rules` to `/etc/udev/rules.d/` and reload udev to use the box without root. Or run the commands once as root.

Other script actions: `./flash.sh fpga` writes only the FPGA image, `./flash.sh mcu` writes only the MCU image, and `./flash.sh start` leaves bootloader mode.

### Let an AI agent do the install

Copy the prompt below into your AI agent (for example Freebuff, Claude Code or Codex). The agent then runs the install and tells you when to touch the box.

````text
Install S32Flex+ on my Behringer S32. Work only in this repository folder.

1. Check that `python3` is available. On macOS, run `python3 -c "import hid"`. If it fails, run `python3 -m pip install hidapi`.
2. Ask me to remove power from the S32, connect USB, and then apply power. This puts the box in bootloader mode (USB ID 1397:00f7). Wait for my answer.
3. Run `./flash.sh list`. It must show 1397:00f7. If it does not, ask me to check the USB cable and power-cycle the box, then try again.
4. Run `./flash.sh install`. It writes prebuilt/s32flex_fpga.bit and prebuilt/s32flex_mcubin.bin, then starts the box. It takes about 25 s. Tell me not to remove USB or power during the write.
5. When it finishes, ask me to power-cycle the S32.
6. After the box starts, tell me what to check: port A LED green = link, red = no link; port B LED green flash = traffic; hold Mute All for 5 s = box resets.

Do not change files. Only run ./flash.sh commands and the python3 check. If an image checksum check fails, stop and tell me. Do not run git commands or push.
````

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

