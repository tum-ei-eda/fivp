# SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text

# Store each architectural result in opcode order; run.py holds literal answers.
.macro m_result operation
    \operation t3, t1, t2
    sw t3, 0(t0)
    addi t0, t0, 4
.endm
.macro m_row left, right
    li t1, \left
    li t2, \right
    m_result mul
    m_result mulh
    m_result mulhsu
    m_result mulhu
    m_result div
    m_result divu
    m_result rem
    m_result remu
.endm

.globl _start
_start:
    li a0, 0
    la t0, m_data
    m_row 0, 0
    m_row 1, 0
    m_row 0xffffffff, 3
    m_row 0x80000000, 0xffffffff
    m_row 0x80000000, 2
    m_row 0x7fffffff, 0xffffffff
    m_row 0xfffffff9, 3
    m_row 21, 0xfffffffd
    m_row 21, 3
    li a0, 1
    li a1, 0x4d504153
    sw a1, 0(t0)
    fence rw, rw
.globl m_done
m_done:
    ebreak
    j m_done

.section .data
.balign 4
m_data:
    .space 4 * 73
