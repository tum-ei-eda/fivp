/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 Chair of EDA, Technical University of Munich */

/* CASE selects one independently executed instruction/trap regression. */
.option norvc
.section .text
.global _start
_start:
    lui s0, 0x10000
    la t0, trap
    csrw mtvec, t0
    li t0, 0x6000
    csrs mstatus, t0
    la s1, data

#if CASE == 0
    li t0, 0x3fc00000  /* 1.5f */
    fmv.w.x f0, t0
    fadd.s f1, f0, f0
    fmv.x.w t1, f1
    sw t1, 4(s0)      /* 3.0f = 0x40400000 */
#elif CASE == 1
.option push
.option rvc
    c.flw f8, 0(s1)
    c.fsw f8, 4(s1)
.option pop
    lw t1, 4(s1)
    sw t1, 4(s0)
#elif CASE == 2
    fld f0, 8(s1)     /* 1.5 */
    fadd.d f1, f0, f0
    fsd f1, 16(s1)
    lw t1, 16(s1)
    sw t1, 4(s0)
    lw t1, 20(s1)
    sw t1, 4(s0)      /* 3.0 = 0x4008000000000000 */
#elif CASE == 3
.option push
.option rvc
    c.fld f8, 8(s1)
    c.fsd f8, 16(s1)
.option pop
    lw t1, 16(s1)
    sw t1, 4(s0)
    lw t1, 20(s1)
    sw t1, 4(s0)
#elif CASE == 4
    li t0, 5
    sw t0, 0(s1)
    li t0, 7
    amoadd.w t1, t0, (s1)
    sw t1, 4(s0)
    lw t1, 0(s1)
    sw t1, 4(s0)      /* Original value 5, new value 12. */
#elif CASE == 5
trap_instruction:
    .2byte 0x8002     /* Reserved C.JR/C.MV encoding: illegal instruction. */
#elif CASE == 6
trap_instruction:
    .2byte 0x9002     /* C.EBREAK: breakpoint. */
#elif CASE == 7
trap_instruction:
    .4byte 0x00100073 /* EBREAK: breakpoint, outside a semihosting sequence. */
#endif

complete:
    li t0, 0x600d
    sw t0, 0(s0)
1:  j 1b

.balign 4
trap:
    csrr t1, mcause
    sw t1, 4(s0)
    csrr t1, mepc
#if CASE >= 5
    la t0, trap_instruction
    sub t1, t1, t0    /* Check the trap originated at the selected opcode. */
#endif
    sw t1, 4(s0)
    j complete

.section .data
.balign 8
data:
    .word 0x3fc00000, 0
    .word 0, 0x3ff80000
    .word 0, 0
