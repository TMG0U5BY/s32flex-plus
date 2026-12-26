/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * S32 GD32F303 AoIP application image linker script.
 * Standalone application image for the standard app slot at 0x08002000
 * (bootloader blocks 4..0x7F, 248 KB = 0x3E000). The stock bootloader starts
 * it directly at 0x08002000. The image is packed with mcu_image.py before
 * flashing. RAM is 48 KB. Nothing here flashes the box. */
MEMORY
{
    FLASH (rx) : ORIGIN = 0x08002000, LENGTH = 0x3E000
    RAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 48K
}

ENTRY(Reset_Handler)

_estack = ORIGIN(RAM) + LENGTH(RAM);
_min_stack = 0x1000;

SECTIONS
{
    .vector_table ORIGIN(FLASH) :
    {
        KEEP(*(.vector_table))
    } > FLASH

    .text :
    {
        *(.text .text.*)
        . = ALIGN(4);
    } > FLASH

    .rodata :
    {
        *(.rodata .rodata.*)
        *(.data.rel.ro .data.rel.ro.*)
        . = ALIGN(4);
    } > FLASH

    .data : ALIGN(4)
    {
        _sdata = .;
        *(.data .data.*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH
    _sidata = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /DISCARD/ :
    {
        *(.ARM.exidx .ARM.exidx.*)
        *(.ARM.extab .ARM.extab.*)
    }
}

ASSERT(ADDR(.vector_table) == ORIGIN(FLASH), "vector table must sit at the app base")
ASSERT(SIZEOF(.vector_table) == 84 * 4, "vector table must hold 16 + 68 entries")
ASSERT(_ebss + _min_stack <= _estack, "less than 4 KB RAM left for the stack")
