/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Program and constants in ROM (loaded with the bitstream), data and stack in RAM.
 * The RAM starts at zero: no initialised data is allowed (nothing is copied at start-up). */
MEMORY {
    rom (rx)  : ORIGIN = 0x00000000, LENGTH = 28K
    ram (rw)  : ORIGIN = 0x00010000, LENGTH = 8K
}
SECTIONS {
    /* Texts and small tables first: an address below 2 KB is loaded with one short instruction. The rest of the web page
     * (page_rest), used in one place only, stays behind the code. */
    .text : { KEEP(*(.init)) *(.rodata.str*) *(.srodata .srodata.*) *(.rodata.[!p]* .rodata.p[!a]*) *(.text .text.*) *(.rodata .rodata.*) } > rom
    .data : { *(.data .data.* .sdata .sdata.*) } > ram
    .bss  : { . = ALIGN(4); _bss_start = .; *(.bss.out .bss.rxbuf) *(.bss .bss.* .sbss .sbss.* COMMON) . = ALIGN(4); _bss_end = .; } > ram
    _end = .;
    /* Variables within 2 KB of gp are reached with one instruction instead of two. The two frame buffers, reached in few places,
     * lie at the start of the RAM, and gp so that the last variable is just within its reach. The linker shortens the code by
     * itself (relaxation) once this symbol exists. */
    __global_pointer$ = MAX(ORIGIN(ram) + 0x800, _bss_end - 0x7fc);
    _stack_top = ORIGIN(ram) + LENGTH(ram);
    ASSERT(SIZEOF(.data) == 0, "a variable starts with something else than zero: the RAM starts empty")
    ASSERT(_stack_top - _end >= 2048, "less than 2 KB left for the stack")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
