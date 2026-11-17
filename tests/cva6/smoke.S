/* RV64 regression: values above bit31, dual retirement/branches, FPR and AMO. */
    .section .text.start,"ax",@progbits
    .globl _start
    .globl smoke_pass
    .globl smoke_fail
    .option norelax
_start:
    li sp, 0x80010000
    li t0, 0x123456789abcdef0
    la t1, smoke_data
    sd t0, 0(t1)
    ld t2, 0(t1)
    bne t0, t2, smoke_fail
    li t3, 7
    amoadd.d t4, t3, (t1)
    bne t0, t4, smoke_fail
    add t0, t0, t3
    ld t2, 0(t1)
    bne t0, t2, smoke_fail
    csrw mscratch, t0
    csrr a1, mscratch
    bne t0, a1, smoke_fail
    li t3, 0x2000
    csrs mstatus, t3
    fmv.d.x f0, t0
    fmv.x.d a2, f0
    bne a2, t0, smoke_fail
    li a0, 1
    j smoke_pass
smoke_fail:
    li a0, 0xdead
smoke_pass:
    /* Publish a0 before the final breakpoint. fence.i flushes CVA6 D-cache. */
    sd a0, 8(t1)
    fence rw, rw
    fence.i
    .globl smoke_done
smoke_done:
    ebreak
    j smoke_done
    .section .data,"aw",@progbits
    .balign 64
    .globl smoke_data
smoke_data:
    .dword 0
    .dword 0
