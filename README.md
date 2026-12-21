# S32flex

Open-source SoundGrid FPGA and MCU firmware for the Behringer S32 stagebox.

## Hardware

Verified on the hardware revision equipped with Lattice ECP5 `LFE5U-25F`, GigaDevice `GD32F303`, and 2x `KSZ8081` Ethernet PHYs. Other hardware revisions are untested.

## Layout

- `fpga/`: ECP5 RTL, integrated testbench, and Yosys / `nextpnr-ecp5` / `ecppack` build script (`run.py`).
- `mcu/s32-core/`: Control-plane, preamp/48V, clock servo, and FPGA register logic.
- `mcu/s32-fw/`: Bare-metal `GD32F303` firmware (`thumbv7m-none-eabi`).
- `mcu/tools/s32_image.py`: Firmware image header CRC and XOR packer/verifier.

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

## Firmware Assets

This repository does not include stock Behringer firmware binaries or bootloader XOR keys. Provide your own key file when packing images with `mcu/tools/s32_image.py`.

## License

GPL-3.0-only ([LICENSE](LICENSE)).

## Credit

- [SoundFlex](https://github.com/soundflex-audio/soundflex)
- [OpenStagebox](https://github.com/OpenMixerProject/OpenStagebox)
