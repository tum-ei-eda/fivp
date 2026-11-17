# SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text
.globl _start
_start:
    li a0, 0
    li t0, 1
    beq t0, t0, first_taken
.globl wrong_path_ebreak0
wrong_path_ebreak0:
    ebreak
first_taken:
    li a0, 1
    li t0, 2
    bne t0, zero, second_taken
.globl wrong_path_ebreak1
wrong_path_ebreak1:
    ebreak
second_taken:
    li a0, 2
    la t1, branch_data
    sw a0, 0(t1)
    li a1, 0x4252414e
    sw a1, 4(t1)
    fence rw, rw
.globl branch_done
branch_done:
    ebreak
    j branch_done

.section .data
.balign 4
branch_data:
    .word 0, 0
