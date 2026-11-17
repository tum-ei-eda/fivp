// SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text
.globl _start
_start:
    li t0, 0x12345678
    csrw mscratch, t0
    la t1, output
    sw t0, 0(t1)
#if SACC
    li a2, 0
#endif
    .rept 128
#if SACC
    // nz.sacc.i a2, zero, -32, 1: increment the accumulator on zero.
    .word 0x0600062b
#else
    nop
#endif
    .endr
#if MASKED == 1
    // Overwrite the injected bit before it can influence any committed effect.
    csrw mscratch, t0
#else
    nop
#endif
    .rept 32
    nop
    .endr
    csrr a1, mscratch
    sw a1, 4(t1)
#if MASKED == 2
    // Leave only a committed RAM difference: all architectural and pipeline
    // state reconverges, but CMSK must not forget the earlier erroneous store.
    csrw mscratch, t0
    li a1, 0
    .rept 64
    nop
    .endr
#endif
    li a0, 1
    sw a0, 8(t1)
    fence rw, rw
.globl checkpoint_done
checkpoint_done:
    ebreak
    j checkpoint_done

.section .data
.balign 4
output:
    .word 0, 0, 0
