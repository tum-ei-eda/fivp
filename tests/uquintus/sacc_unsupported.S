# SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text
.globl _start
_start:
    li a0, 0
    la t6, illegal_data
    la t0, illegal_handler
    csrw mtvec, t0
    li t0, 1
    li t1, 0x12345678
    # Every unsupported funct3 (1..7) traps, including the tempting SMV form.
.globl illegal_word0
illegal_word0:
    .word 0x7e02932b
.globl illegal_word1
illegal_word1:
    .word 0x7e02a32b
.globl illegal_word2
illegal_word2:
    .word 0x7e02b32b
.globl illegal_word3
illegal_word3:
    .word 0x7e02c32b
.globl illegal_word4
illegal_word4:
    .word 0x7e02d32b
.globl illegal_word5
illegal_word5:
    .word 0x7e02e32b
.globl illegal_word6
illegal_word6:
    .word 0x7e02f32b
    li a0, 1
    li a1, 0x494c4c37
    sw a1, 0(t6)
    fence rw, rw
.globl illegal_done
illegal_done:
    ebreak
    j illegal_done

.balign 4
illegal_handler:
    csrr a2, mcause
    csrr a3, mepc
    csrr a4, mtval
    sw t1, 0(t6)
    sw a2, 4(t6)
    sw a3, 8(t6)
    sw a4, 12(t6)
    addi t6, t6, 16
    addi t2, a3, 4
    csrw mepc, t2
    mret

.section .data
.balign 4
illegal_data:
    .space 4 * 29
