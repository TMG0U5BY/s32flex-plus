/* Copyright (c) 2026 xiaoyu and the S32Flex+ contributors */
/*
 * Behringer S32 multi-mode loader slot (GD32F303).
 *
 * FLASH: 0x08002000 .. 0x08005FFF (bootloader blocks 4..11, 16 KB).
 * RAM:   0x20000000 .. 0x2000BFFF (48 KB). The loader keeps the reset clock
 *        (HSI 8 MHz) and does not start a PLL.
 */
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08002000, LENGTH = 16K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 48K
}

ENTRY(Reset_Handler)
EXTERN(__VECTORS)

_estack = ORIGIN(RAM) + LENGTH(RAM);
_min_stack = 0x1000;

SECTIONS
{
    .vector_table ORIGIN(FLASH) :
    {
        KEEP(*(.vector_table));
    } > FLASH

    .text :
    {
        *(.text .text.*);
        . = ALIGN(4);
    } > FLASH

    .rodata : ALIGN(4)
    {
        *(.rodata .rodata.*);
        *(.data.rel.ro .data.rel.ro.*);
        . = ALIGN(4);
    } > FLASH

    .data : ALIGN(4)
    {
        _sdata = .;
        *(.data .data.*);
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH
    _sidata = LOADADDR(.data);
    _app_end = LOADADDR(.data) + SIZEOF(.data);

    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.bss .bss.*);
        *(COMMON);
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /DISCARD/ :
    {
        *(.ARM.exidx .ARM.exidx.*);
        *(.ARM.extab .ARM.extab.*);
    }
}

ASSERT(ADDR(.vector_table) == 0x08002000, "vector table must sit at 0x08002000");
ASSERT(SIZEOF(.vector_table) == (16 + 68) * 4, "vector table must hold 16 + 68 entries");
ASSERT(_app_end <= 0x08006000, "loader exceeds its 16 KB slot (blocks 4..11)");
ASSERT(_ebss + _min_stack <= _estack, "less than 4 KB RAM left for the stack");
