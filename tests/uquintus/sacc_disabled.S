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
.globl illegal_word0
illegal_word0:
    # rd=x6, condition=x5, immNZ=-32, immZ=31, funct3=0.
    .word 0x7e02832b
.globl illegal_word1
illegal_word1:
    # The same valid SACC form with a zero condition (x0).
    .word 0x7e00032b
    li a0, 1
    li a1, 0x494c4c32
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
    .space 4 * 9
