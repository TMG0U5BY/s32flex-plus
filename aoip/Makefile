# Copyright (c) 2026 S32 AoIP port contributors
# Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
# S32Flex+ AoIP build and simulation. Tools are installed by the user; nothing here writes to the S32.
U := third_party/atsb-aoip
MCU_PACK ?= $(abspath ../tools/mcu_image.py)
MCU_KEY ?= $(abspath ../tools/s32_mcu_xorkey.bin)
IVERILOG := iverilog -g2005 -DSIM -I$(U)/rtl/eth -I$(U)/sim
TOP_RTL := rtl/s32_top.v rtl/s32_regs.v rtl/s32_spi.v rtl/s32_clock.v \
    rtl/s32_mdio_poll.v rtl/s32_mdio_init.v rtl/s32_rmii_in.v rtl/adda_s32.v \
    rtl/audio_s32.v rtl/audio_rx_s32.v rtl/audio_tx_s32.v rtl/level_s32.v rtl/meter_s32.v \
    rtl/input_ring.v rtl/output_ring.v \
    $(U)/rtl/eth/eth_rx.v $(U)/rtl/eth/rx_filter.v \
    $(U)/rtl/eth/eth_rxq.v rtl/eth_txq.v \
    $(U)/base/sd16/rtl/audio/sample_clock.v $(U)/base/sd16/rtl/audio/pll_mon.v \
    $(U)/rtl/audio/net_time.v

.PHONY: all sim sim-top synth fw fw-pack test-fw clean

all: sim synth

sim: sim-top

build/top/tb.vvp: sim/tb_s32.v $(TOP_RTL) $(U)/sim/rmii.v $(U)/base/sd16/sim/phy_model.v | build/top
	$(IVERILOG) -s tb_s32 -o $@ sim/tb_s32.v $(U)/sim/rmii.v \
	  $(U)/base/sd16/sim/phy_model.v $(TOP_RTL)

build/top:
	mkdir -p $@

sim-top: build/top/tb.vvp
	python3 sim/s32_top_test.py prepare build/top
	(cd build/top && vvp -n tb.vvp > vvp.log 2>&1)
	python3 sim/s32_top_test.py run build/top

synth: build/top.bit

# Seed 6 closes 100 MHz timing on LFE5U-25F speed 8 CABGA381.
build/top.bit: synth.txt s32-pins.txt $(TOP_RTL)
	@mkdir -p build
	yosys -l build/yosys.log -s synth.txt > build/yosys.stdout 2>&1
	nextpnr-ecp5 --25k --package CABGA381 --speed 8 --freq 50 --seed 6 \
	  --router router2 --json build/top.json --lpf s32-pins.txt \
	  --textcfg build/top.config --report build/timing.json > build/route.log 2>&1
	ecppack --compress build/top.config build/top.bit

fw:
	$(MAKE) -C fw fw LDSCRIPT=s32_aip_slot.ld B=../build/aoip_slot MCU_PACK=$(MCU_PACK) MCU_KEY=$(MCU_KEY)

fw-pack:
	$(MAKE) -C fw fw-pack LDSCRIPT=s32_aip_slot.ld B=../build/aoip_slot MCU_PACK=$(MCU_PACK) MCU_KEY=$(MCU_KEY)
	mkdir -p ../build
	cp build/aoip_slot/fw_mcubin.bin ../build/aoip_slot_mcubin.bin
	cp build/aoip_slot/fw_plain.bin ../build/aoip_slot_plain.bin

test-fw:
	$(MAKE) -C fw test

clean:
	rm -rf build
