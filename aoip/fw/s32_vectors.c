/* Copyright (c) 2026 S32 AoIP port contributors
 * License: PolyForm Noncommercial 1.0.0.
 *
 * Vector table for the S32 GD32F303 (16 core + 68 IRQ entries, as in
 * s32flex-plus rt.rs). Only SysTick and USB IRQ 20 have handlers. */
#include <stdint.h>

extern uint8_t _estack;
extern void Reset_Handler(void);
extern void s32_systick_isr(void);
extern void s32_usb_isr(void);

static void default_handler(void)
{
    for (;;) __asm__ volatile ("nop");
}

/* Weak default handlers: SysTick and USB are defined in s32_board.c / s32_usb.c
 * and override these. */
__attribute__((weak)) void SysTick_Handler(void) { s32_systick_isr(); }
__attribute__((weak)) void USB_LP_CAN1_RX0_IRQHandler(void) { s32_usb_isr(); }

#define D default_handler
#define V(n) (void (*)(void))(n)

__attribute__((section(".vector_table"), used))
const void *const __VECTORS[84] = {
    &_estack, Reset_Handler, default_handler, default_handler,
    default_handler, default_handler, default_handler, 0,
    0, 0, 0, default_handler, default_handler, 0, default_handler,
    SysTick_Handler,
    /* IRQ 0..67 */
    D, D, D, D, D, D, D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, V(USB_LP_CAN1_RX0_IRQHandler), D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, D, D, D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, D, D, D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, D
};
