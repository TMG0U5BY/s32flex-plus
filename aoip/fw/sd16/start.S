/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Start-up: global pointer, stack, .bss set to zero, then main(). No interrupts. */
    .section .init
    .globl _start
_start:
    .option push
    .option norelax                 /* or the linker makes "gp = gp" of it */
    la   gp, __global_pointer$
    .option pop
    la   sp, _stack_top
    la   a0, _bss_start
    la   a1, _bss_end
1:  bgeu a0, a1, 2f
    sw   zero, 0(a0)
    addi a0, a0, 4
    j    1b
2:  call main
3:  j    3b
