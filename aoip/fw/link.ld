/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Program and constants in ROM (loaded with the bitstream), data and stack in RAM. In place of ../base/sd16/fw/link.ld: 36 KB of ROM.
 * The RAM starts at zero: no initialised data is allowed (nothing is copied at start-up). */
MEMORY {
    rom (rx)  : ORIGIN = 0x00000000, LENGTH = 36K
    ram (rw)  : ORIGIN = 0x00010000, LENGTH = 8K
}
SECTIONS {
    .text : { KEEP(*(.init)) *(.text .text.*) *(.rodata .rodata.* .srodata .srodata.*) } > rom
    .data : { *(.data .data.* .sdata .sdata.*) } > ram
    /* Variables within 2 KB of gp are reached with one instruction instead of two. The large ones (-msmall-data-limit of the Makefile says
     * which) come first and the small ones last, with gp 2 KB below their end: every small one is within reach. */
    .bss  : { . = ALIGN(4); _bss_start = .; *(.bss .bss.* COMMON) *(.sbss .sbss.*) . = ALIGN(4); _bss_end = .; } > ram
    _end = .;
    __global_pointer$ = MAX(ORIGIN(ram) + 0x800, _bss_end - 0x800);
    _stack_top = ORIGIN(ram) + LENGTH(ram);
    ASSERT(SIZEOF(.data) == 0, "a variable starts with a value other than zero: the RAM starts empty")
    ASSERT(_stack_top - _end >= 2048, "less than 2 KB for the stack")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
