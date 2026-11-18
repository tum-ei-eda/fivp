// SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text
.globl _start
_start:
    li t0, 0x12345678
    csrw mscratch, t0
    .rept 128
    nop
    .endr

#if VARIANT == 1
    // Preserve the wrong value only in RAM, outside the application output.
    csrr a1, mscratch
    la t1, scratch
    sw a1, 0(t1)
    csrw mscratch, t0
    li a1, 0
    li t1, 0
#elif VARIANT == 2 || VARIANT == 3
    // Bit 5 starts set. Injection clears it and changes the path length while
    // both paths reach the same EBREAK with the same architectural answer.
    csrr a1, mscratch
    andi a1, a1, 32
#if VARIANT == 2
    bnez a1, 1f
#else
    beqz a1, 1f
#endif
    .rept 128
    nop
    .endr
1:
    csrw mscratch, t0
    li a1, 0
#endif

    .rept 64
    nop
    .endr
    la t1, output
    li a0, 1
    sw a0, 0(t1)
    fence rw, rw
    .rept 16
    nop
    .endr
.globl eos_done
eos_done:
    ebreak
    j eos_done

.section .data
.balign 4
output:
    .word 0
scratch:
    .word 0
