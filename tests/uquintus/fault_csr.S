# SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text
.globl _start
_start:
    li a0, 0
    li t0, 0x12345678
    csrw mscratch, t0
    # Injection is armed by the committed CSR value, before its readback.
    .rept 64
    addi zero, zero, 0
    .endr
    csrr a1, mscratch
    la t1, csr_data
    sw a1, 0(t1)
    li a0, 1
    sw a0, 4(t1)
    fence rw, rw
.globl csr_done
csr_done:
    ebreak
    j csr_done

.section .data
.balign 4
csr_data:
    .word 0, 0
