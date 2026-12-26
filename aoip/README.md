# AoIP mode sources for S32Flex+

Copyright (c) 2026 S32 AoIP port contributors, Rieger Gergo and the OpenStagebox contributors.

This folder holds the AoIP gateware and firmware used by the S32Flex+ all-in-one
firmware for the Behringer S32. It provides 32 inputs, 16 analog outputs and AoIP
audio over port A, with 48 kHz and 96 kHz support. The SoundGrid firmware and the
dual-protocol boot loader are in the parent folders.

The firmware is based on ATSB AoIP 0.2.0 sources and Inferno-FPGA facts. The files
in this folder keep the PolyForm Noncommercial 1.0.0 licence; see `LICENSE.txt`.
`LICENSES/MIT-RadioFoundry.txt` covers the adapted USB stub. No compiled image and
no key are in this folder.

## Build

Needs `iverilog`, `yosys`, `nextpnr-ecp5`, `ecppack`, `arm-none-eabi-gcc`, Python 3
and a separate S32 image key.

```sh
make sim-top                 # top-level gateware simulation
make synth                   # build/top.bit
make fw                      # raw firmware in build/aoip_slot/
make fw-pack MCU_KEY=<key>   # packed image for the 0x0801D000 slot
make test-fw                 # host tests
```

`fw-pack` writes `../build/aoip_slot_mcubin.bin` and `../build/aoip_slot_plain.bin`
for `../tools/multiboot_install.py`.
