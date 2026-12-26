/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * Cortex-M3 reset handler for the S32 GD32F303 (hardware facts from
 * s32flex-plus rt.rs: stop SysTick, clear NVIC, set VTOR). */
    .syntax unified
    .thumb
    .section .text.Reset_Handler,"ax",%progbits
    .global Reset_Handler
    .type Reset_Handler,%function
    .thumb_func
Reset_Handler:
    cpsid   i
    ldr     r0, =0xE000E010      @ SYST_CSR: stop SysTick from the bootloader
    movs    r1, #0
    str     r1, [r0]
    ldr     r0, =0xE000E180      @ NVIC_ICER0..2
    ldr     r2, =0xE000E280      @ NVIC_ICPR0..2
    mvns    r1, r1
    str     r1, [r0]
    str     r1, [r0, #4]
    str     r1, [r0, #8]
    str     r1, [r2]
    str     r1, [r2, #4]
    str     r1, [r2, #8]
    ldr     r0, =0xE000ED08      @ SCB_VTOR = our vector table
    ldr     r1, =__VECTORS
    str     r1, [r0]
    dsb
    isb
    ldr     r0, =_estack
    msr     msp, r0
    ldr     r0, =_sdata
    ldr     r1, =_edata
    ldr     r2, =_sidata
1:  cmp     r0, r1
    bhs     2f
    ldr     r3, [r2], #4
    str     r3, [r0], #4
    b       1b
2:  ldr     r0, =_sbss
    ldr     r1, =_ebss
    movs    r3, #0
3:  cmp     r0, r1
    bhs     4f
    str     r3, [r0], #4
    b       3b
4:  bl      main
5:  b       5b
    .ltorg
    .size Reset_Handler, . - Reset_Handler
