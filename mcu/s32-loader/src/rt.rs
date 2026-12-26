// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! Loader startup: reset handler, vector table (SysTick only), fault loops.

use crate::board;

core::arch::global_asm!(
    r#"
    .syntax unified
    .thumb
    .section .text.Reset_Handler,"ax",%progbits
    .global Reset_Handler
    .type Reset_Handler,%function
    .thumb_func
Reset_Handler:
    cpsid   i
    ldr     r0, =0xE000E010      @ SYST_CSR: SysTick off
    movs    r1, #0
    str     r1, [r0]
    ldr     r0, =0xE000E180      @ NVIC_ICER0..2: disable all IRQs
    ldr     r2, =0xE000E280      @ NVIC_ICPR0..2: clear all pending
    mvns    r1, r1
    str     r1, [r0]
    str     r1, [r0, #4]
    str     r1, [r0, #8]
    str     r1, [r2]
    str     r1, [r2, #4]
    str     r1, [r2, #8]
    ldr     r0, =0xE000ED08      @ SCB_VTOR = loader vector table
    ldr     r1, =__VECTORS
    str     r1, [r0]
    dsb
    isb
    ldr     r0, =_estack
    msr     msp, r0
    ldr     r0, =_sdata          @ copy .data
    ldr     r1, =_edata
    ldr     r2, =_sidata
2:  cmp     r0, r1
    bhs     3f
    ldr     r3, [r2], #4
    str     r3, [r0], #4
    b       2b
3:  ldr     r0, =_sbss           @ zero .bss
    ldr     r1, =_ebss
    movs    r3, #0
4:  cmp     r0, r1
    bhs     5f
    str     r3, [r0], #4
    b       4b
5:  bl      loader_main
    udf     #0
    .ltorg
    .size Reset_Handler, . - Reset_Handler
"#
);

#[derive(Clone, Copy)]
#[repr(C)]
pub union Vector {
    handler: unsafe extern "C" fn(),
    sp: *const u8,
    reserved: usize,
}

// SAFETY: the table is immutable and only read by the hardware.
unsafe impl Sync for Vector {}

extern "C" {
    static _estack: u8;
    fn Reset_Handler();
}

unsafe extern "C" fn default_handler() {
    loop {
        cortex_m::asm::nop();
    }
}

unsafe extern "C" fn systick_handler() {
    board::systick_isr();
}

#[link_section = ".vector_table"]
#[no_mangle]
#[used]
pub static __VECTORS: [Vector; 16 + 68] = {
    let d = Vector { handler: default_handler };
    let z = Vector { reserved: 0 };
    let mut v = [d; 16 + 68];
    v[0] = Vector { sp: core::ptr::addr_of!(_estack) };
    v[1] = Vector { handler: Reset_Handler };
    // 0x1C..0x28: reserved header words (filled by tools/mcu_image.py in the packed image).
    v[7] = z;
    v[8] = z;
    v[9] = z;
    v[10] = z;
    v[15] = Vector { handler: systick_handler };
    v
};

#[panic_handler]
fn panic(_info: &core::panic::PanicInfo) -> ! {
    loop {
        cortex_m::asm::nop();
    }
}
