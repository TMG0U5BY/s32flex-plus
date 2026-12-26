# Copyright (c) 2026 S32 AoIP port contributors
# Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
# S32 AoIP Phase 2 firmware build and host tests.
# Firmware target: Cortex-M3 (GD32F303) with arm-none-eabi-gcc.
# Host targets compile the hardware-free ATSB sources with the system C compiler.
# Nothing here writes to the S32.
CROSS ?= arm-none-eabi-
ifeq ($(CROSS),)
$(error no arm-none-eabi-gcc found: pass CROSS=<prefix>)
endif
CC ?= cc
PYTHON ?= python3
B ?= ../build/aoip_slot
HB ?= ../build/aoip_slot-host
UT := ../third_party/atsb-aoip/tests
SD16 := sd16
REUSED := util.c crc32.c mode.c rxphase.c outputs.c settle.c peaks.c sg_gain.c sg_mute.c \
          net.c net_arp.c net_dhcp.c net_linklocal.c net_tcp.c web.c web_api.c web_number.c
FW_SRC := $(filter-out main_sd16.c,$(wildcard *.c)) $(addprefix $(SD16)/,$(REUSED))
FW_ASM := s32_startup.S
FW_INC := -I. -I$(SD16) -I$(B) -include shadow.h
FW_CFLAGS := -mcpu=cortex-m3 -mthumb -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
             -std=c11 -Wall -Wextra -Werror -g $(FW_INC) -DFW_STAMPED
LIBGCC := $(shell $(CROSS)gcc -mcpu=cortex-m3 -mthumb -print-libgcc-file-name)
LDFLAGS := -nostdlib -static -Wl,-T,$(LDSCRIPT) -Wl,--gc-sections -Wl,-Map,$(B)/fw.map
ROM_BYTES := 141312                                   # AoIP slot: blocks 58..126 (0x22800)
RAM_BYTES := 49152
STACK_BYTES := 4096
# Packing is optional and needs local tools and a key that are not in this repository.
MCU_PACK ?= ../../tools/mcu_image.py
MCU_KEY  ?= ../../tools/s32_mcu_xorkey.bin

HOSTCC := $(CC) -std=c11 -D_DEFAULT_SOURCE -g -O1 -Wall -Wextra -Werror \
          -fsanitize=address,undefined -fno-sanitize-recover=all -I. -I$(SD16) -I$(UT) -include shadow.h
SHARED_SRC := device.c rate.c msg.c dns.c $(UT)/platform.c $(SD16)/util.c
CLOCK_SRC := ptp1.c follow.c rate.c
RX_SRC := rx.c rx_arc.c rx_find.c rx_flow.c arc.c arc_set.c names.c mdns.c stencil.c txflow.c $(UT)/rx_world.c
TXCTL_SRC := arc.c arc_set.c info.c info_set.c names.c address.c mdns.c txflow.c stencil.c $(UT)/others.c $(SD16)/peaks.c
RXSEEDS ?= 20
SEEDS ?= 10
FUZZ ?= 300000

.PHONY: all fw fw-pack test test-platform test-follow test-rx test-txflow test-requests clean

all: fw

fw: $(B)/fw.elf $(B)/fw.bin
	@$(CROSS)size $(B)/fw.elf
	@$(CROSS)size $(B)/fw.elf | awk 'NR == 2 { flash = $$1 + $$2; ram = $$2 + $$3; printf "flash %d of $(ROM_BYTES) bytes (%d free); RAM %d, %d free above stack\n", flash, $(ROM_BYTES) - flash, ram, $(RAM_BYTES) - $(STACK_BYTES) - ram; if (flash > $(ROM_BYTES)) { print "flash overflow"; exit 1 } if (ram + $(STACK_BYTES) > $(RAM_BYTES)) { print "RAM overflow"; exit 1 } }'
	@echo "raw: $(B)/fw.bin; packed: $(B)/fw_mcubin.bin (tag S32, slot 0x0801D000)"

fw-pack: $(B)/fw_mcubin.bin
	@echo "packed: $(B)/fw_mcubin.bin (tag S32, base 0x0801D000)"

$(B)/web_page.h: web/pack_page.py web/aoip.txt web/page.txt web/style.txt web/script.txt shadow.h Makefile | $(B)
	$(PYTHON) web/pack_page.py web/aoip.txt $@ $(B)/web_page.bin 0

$(B)/build.h: stamp.sh FORCE | $(B)
	@sh stamp.sh $@

$(B):
	@mkdir -p $@

FORCE:

$(B)/fw.elf: $(FW_SRC) $(FW_ASM) $(wildcard *.h $(SD16)/*.h) $(LDSCRIPT) Makefile $(B)/web_page.h $(B)/build.h
	@mkdir -p $(B)
	$(CROSS)gcc $(FW_CFLAGS) $(LDFLAGS) -o $@ $(FW_ASM) $(FW_SRC) $(LIBGCC)

$(B)/fw.bin: $(B)/fw.elf
	$(CROSS)objcopy -O binary $< $@

$(B)/fw_mcubin.bin: $(B)/fw.bin $(MCU_PACK) $(MCU_KEY)
	$(PYTHON) $(MCU_PACK) pack $(B)/fw.bin $(MCU_KEY) $@ --tag "S32 " --base 0x0801D000 --plain $(B)/fw_plain.bin

# ---- host tests ----
$(HB):
	@mkdir -p $(HB)

$(HB)/build.h: stamp.sh FORCE | $(HB)
	@sh stamp.sh $@

$(HB)/test_platform: tests/test_platform.c s32_hal.c s32_preamp.c s32_conv.c led.c led.h hal.h s32_preamp.h s32_conv.h | $(HB)
	@mkdir -p $(HB)
	$(CC) -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I. -Isd16 -o $@ tests/test_platform.c s32_hal.c s32_preamp.c s32_conv.c led.c

test-platform: $(HB)/test_platform
	$<

$(HB)/clock/test_follow: $(UT)/test_follow.c $(CLOCK_SRC) ptp1.h follow.h rate.h device.h | $(HB)
	@mkdir -p $(@D)
	$(HOSTCC) -O2 -o $@ $< $(CLOCK_SRC) -lm

test-follow: $(HB)/clock/test_follow
	@for hz in 44100 48000 88200 96000; do seq 0 10 | sed "s/$$/ $$hz/"; done | xargs -P 3 -L 1 sh -c 'o=$(HB)/clock/scene$$0_$$1.txt; $(HB)/clock/test_follow $(SEEDS) $$0 $$1 > $$o; r=$$?; cat $$o; exit $$r'

$(HB)/rx/test_rx: $(UT)/test_rx.c $(RX_SRC) $(SHARED_SRC) $(wildcard *.h $(SD16)/*.h) | $(HB)
	@mkdir -p $(@D)
	$(HOSTCC) -o $@ $< $(RX_SRC) $(SHARED_SRC)

test-rx: $(HB)/rx/test_rx
	$< $(RXSEEDS)

$(HB)/txctl/test_txflow: $(UT)/test_txflow.c $(TXCTL_SRC) $(SHARED_SRC) $(wildcard *.h $(SD16)/*.h) | $(HB)
	@mkdir -p $(@D)
	$(HOSTCC) -o $@ $< $(TXCTL_SRC) $(SHARED_SRC)

test-txflow: $(HB)/txctl/test_txflow
	$<

$(HB)/txctl/test_requests: $(UT)/test_requests.c preamp.c $(TXCTL_SRC) $(SHARED_SRC) $(wildcard *.h $(SD16)/*.h) | $(HB)
	@mkdir -p $(@D)
	$(HOSTCC) -o $@ $< preamp.c $(SD16)/sg_gain.c $(SD16)/sg_mute.c $(TXCTL_SRC) $(SHARED_SRC)

test-requests: $(HB)/txctl/test_requests
	$< $(FUZZ)

test: test-platform test-follow test-rx test-txflow test-requests

clean:
	rm -rf $(B) $(HB)
