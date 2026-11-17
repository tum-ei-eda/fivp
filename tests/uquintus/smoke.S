# SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text
.globl _start
_start:
    li a0, 0
    la t0, smoke_data
    li s0, 0x89abcdef
    li s1, 7
    add s2, s0, s1
    xor s3, s2, s1
    srli s4, s3, 4
    slli s4, s4, 4
    or a1, s4, s1
    sw a1, 0(t0)
    lw a2, 0(t0)
    bne a1, a2, fail
    blt a2, zero, signed_ok
    j fail
signed_ok:
    bltu a2, a1, fail
    bgeu a2, a1, unsigned_ok
    j fail
unsigned_ok:
    sltu s5, zero, a2
    sb s5, 4(t0)
    lbu s6, 4(t0)
    bne s5, s6, fail
    sh a1, 6(t0)
    lhu s7, 6(t0)
    li t1, 0xcdf7
    bne s7, t1, fail
    sw a2, 8(t0)
    li a0, 1
    sw a0, 12(t0)
    fence rw, rw
.globl smoke_done
smoke_done:
    ebreak
    j smoke_done
fail:
    li a0, 0xdead
    ebreak
    j fail

.section .data
.balign 4
smoke_data:
    .word 0, 0, 0, 0
