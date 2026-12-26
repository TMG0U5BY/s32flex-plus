// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Behringer S32 multi-mode boot loader.
//!
//! Runs from the internal slot at 0x08002000 (blocks 4..11), holds `PROGRAMN`
//! low, picks the mode directly at power-on (Mute All held = AoIP,
//! released = SoundGrid), checks the images, swaps the bitstream areas when
//! needed, releases the FPGA and jumps to the MCU slot (AoIP at 0x0801D000 or
//! SoundGrid at 0x08009000). No config page, no menu, no internal flash writes.

#![no_std]
#![no_main]

mod board;
mod regs;
mod rt;

use s32_boot::layout::Mode;
use s32_boot::{InternalFlash, SectorFlash};

struct ExtFlash;

impl SectorFlash for ExtFlash {
    fn read_sector(&mut self, sector: u32, buf: &mut [u8; s32_boot::SECTOR]) {
        board::flash_read_sector(sector, buf);
    }
    fn write_sector(&mut self, sector: u32, buf: &[u8; s32_boot::SECTOR]) -> bool {
        board::flash_write_sector(sector, buf)
    }
}

struct IntFlash;

impl InternalFlash for IntFlash {
    fn read(&mut self, addr: u32, out: &mut [u8]) -> bool {
        board::int_read(addr, out)
    }
}

fn mode_led(mode: Mode) -> u32 {
    match mode {
        Mode::SoundGrid => 0b0001, // port A green
        Mode::Aoip => 0b0010,      // port A red
    }
}

fn print_mode(mode: Mode) {
    board::con_puts(mode.name());
}

fn fail_loop(msg: &str) -> ! {
    board::con_puts(msg);
    loop {
        board::leds(0xF);
        board::delay_ms(150);
        board::leds(0);
        board::delay_ms(150);
    }
}

#[no_mangle]
pub extern "C" fn loader_main() -> ! {
    board::init();
    board::systick_init();
    board::con_puts("\nS32 loader\n");
    let id = board::flash_jedec();
    board::con_puts("flash id=");
    board::con_hex(id, 6);
    board::con_puts("\n");

    // Power-on choice: Mute All (PB11) held 50 ms after start = AoIP;
    // released = SoundGrid. No saved state, no menu.
    board::delay_ms(50);
    let target = if board::mute_button_down() { Mode::Aoip } else { Mode::SoundGrid };
    board::con_puts("target=");
    print_mode(target);
    board::con_puts("\n");

    let mut buf1 = [0u8; 4096];
    let mut buf2 = [0u8; 4096];
    let mut intf = IntFlash;
    let mut extf = ExtFlash;
    let crcs = [Mode::SoundGrid.bitstream_crc(), Mode::Aoip.bitstream_crc()];
    let plan = s32_boot::loader::select_mode(&mut extf, &mut intf, target, crcs, &mut buf1, &mut buf2);
    let Some(p) = plan else {
        fail_loop("selected mode is invalid (or flash error); stay in loader\n");
    };

    board::con_puts("mode=");
    print_mode(p.mode);
    board::con_puts(" swapped=");
    board::con_dec(u32::from(p.swapped));
    board::con_puts("\nmcu base=");
    board::con_hex(p.mcu_base, 8);
    board::con_puts(" reset=");
    board::con_hex(p.mcu.reset, 8);
    board::con_puts(" sp=");
    board::con_hex(p.mcu.sp, 8);
    board::con_puts("\n");

    board::leds(mode_led(p.mode));
    // Keep PROGRAMN low: the app configures the FPGA itself, like stock boot.
    board::con_puts("jump\n");
    board::jump(p.mcu_base, p.mcu.sp, p.mcu.reset);
}
