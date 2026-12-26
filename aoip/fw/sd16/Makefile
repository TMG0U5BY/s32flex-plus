# Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
# SD16 port: Rieger Gergő
# Firmware of the RV32IC soft core. Pass another compiler prefix with CROSS=...
# Without it: a riscv32-unknown-elf-gcc of the system, else the one that the Arduino core for the RP2350 brings along, if it is there.
ARDUINO_GCC := $(patsubst %gcc,%,$(wildcard $(HOME)/Library/Arduino15/packages/rp2040/tools/pqt-gcc-riscv/*/bin/riscv32-unknown-elf-gcc))
CROSS ?= $(if $(shell command -v riscv32-unknown-elf-gcc 2>/dev/null),riscv32-unknown-elf-,$(firstword $(ARDUINO_GCC)))
ifeq ($(CROSS),)
$(error riscv32-unknown-elf-gcc not found: install a RISC-V toolchain or pass CROSS=<prefix>)
endif
# IDENTITY: empty (default) = IONIC 16; D = test image.
# The sample rates announced depend on the OUT switch at start-up (mode.h), not on the build. FWDEFS: extra definitions (simulation).
IDENTITY ?=
FWDEFS ?=
# NET: IPv4 address by DHCP and web page (net.h, web.h), part of the normal image. Any other value than 1 leaves them out; the
# gateware must be built the same way (parameter NET of rtl/top.v). NET_FLAGS: what makes that program smallest, found by
# trying (about 350 bytes).
NET ?= 1
override NET := $(filter 1,$(NET))
NET_FLAGS := -DNET -fno-inline-small-functions -fno-move-loop-invariants -fno-tree-vrp
# A folder for each kind of program: make looks at dates only, and would take one for the other.
B ?= ../build/fw$(if $(NET),,-no-net)
BIN2HEX := ../../../../tools/firmware/bin2hex.py
NET_SRC := $(if $(NET),peaks.c events.c event_watch.c net.c net_arp.c net_dhcp.c net_linklocal.c net_tcp.c web.c web_api.c web_state.c web_number.c page_rom.c)
SRC ?= main.c outputs.c settle.c sg.c sg_config.c sg_tables.c sg_preamp.c sg_gain.c sg_mute.c sg_status.c identity.c audio.c servo.c util.c crc32.c mode.c led.c rxphase.c $(NET_SRC)
START ?= start.S
CC := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE := $(CROSS)size
# Size: the program memory is 28 KB. Hence a single compilation unit (-fwhole-program, no LTO in this
# toolchain), compressed instructions, -msave-restore and no jump tables.
# -mstrict-align: rtl/cpu/rv32i.v carries out a misaligned load or store wrongly, without any error, so the compiler must never make one.
CFLAGS := -I. $(if $(NET),-I$(B) $(NET_FLAGS)) -march=rv32ic -mabi=ilp32 -mstrict-align -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
          -fwhole-program -msave-restore -fno-jump-tables \
          -Wall -Wextra -Werror -std=c11 -g
# Division, multiplication and the entry and exit of functions come from libgcc. For rv32ic alone the compiler takes the library of
# rv32i, without compressed instructions. That of rv32iac has them, 150 bytes less, if this compiler was built with it. Its atomic
# instructions, which the processor does not know, are in none of these functions; the rule of fw.elf looks.
LIBGCC := $(if $(filter rv32iac/ilp32,$(shell $(CC) -march=rv32iac -mabi=ilp32 -print-multi-directory)),$(shell $(CC) -march=rv32iac -mabi=ilp32 -print-libgcc-file-name),-lgcc)
# No C library: nothing comes from it, only libgcc (given explicitly below). -nostdlib also lets toolchains
# shipped without newlib (Ubuntu's gcc-riscv64-unknown-elf) link the firmware.
LDFLAGS := -march=rv32ic -mabi=ilp32 -nostdlib -static -Wl,-T,link.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-Map,$(B)/fw.map

all: $(B)/fw.hex

# The web page, compressed: web_page.bin beside the program, the rest of it in the header. The page is the one of every firmware of the
# SD16 (boxes/behringer-sd16/aoip/base/web); web/soundgrid.txt has what only this firmware shows.
PAGE := ../../web
$(B)/web_page.h: $(PAGE)/pack_page.py web/soundgrid.txt $(PAGE)/page.txt $(PAGE)/style.txt $(PAGE)/script.txt
	@mkdir -p $(B)
	python3 $< web/soundgrid.txt $@ $(B)/web_page.bin

$(B)/fw.elf: $(START) $(SRC) $(wildcard *.h) link.ld Makefile $(if $(NET),$(B)/web_page.h)
	@mkdir -p $(B)
	@printf '$(foreach f,$(SRC),#include "$(f)"\n)' > $(B)/unity.c
	$(CC) $(CFLAGS) $(if $(IDENTITY),-DIDENTITY_$(IDENTITY),-DSG_ONE_IDENTITY) $(FWDEFS) $(LDFLAGS) -o $@ $(START) $(B)/unity.c $(LIBGCC)
	@! $(CROSS)objdump -d $@ | grep -E '\s(lr\.w|sc\.w|amo[a-z]+\.w)' || { echo "atomic instructions: this processor has none"; exit 1; }
	@$(SIZE) $@
ifeq ($(IDENTITY),)
	@$(SIZE) $@ | awk 'NR == 2 { free = 8192 - 2048 - $$3; print free " bytes of RAM free above the stack guard"; exit free < 400 }'
endif

$(B)/fw.bin: $(B)/fw.elf
	$(OBJCOPY) -O binary $< $@

# 28 KB program memory made of four memories (rtl/cpu/prog_rom.v), 8 KB each but the last one with 4. The page lies beside the program.
$(B)/fw.hex: $(B)/fw.bin $(BIN2HEX)
	python3 $(BIN2HEX) --beside $(if $(NET),$(B)/web_page.bin,/dev/null) $< $@ 2048 $(B)/fw1.hex 2048 $(B)/fw2.hex 2048 $(B)/fw3.hex 1024

# For the tests that need the other tools of the compiler.
cross:
	@echo $(CROSS)

# A program that a check above refuses must not pass for a finished one at the next call.
.DELETE_ON_ERROR:
.PHONY: all cross
