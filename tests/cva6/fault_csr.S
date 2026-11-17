/* Trigger a reproducible CSR bit fault after the 64-bit value is committed. */
.section .text.start,"ax"
.globl _start, fault_csr_done
_start:
    .option norvc
    li t0, 0x123456789abcdef0
    csrw mscratch, t0
    .rept 64
    addi zero, zero, 0
    .endr
    csrr a1, mscratch
    la t1, fault_csr_data
    sd a1, 0(t1)
    li a0, 1
    sd a0, 8(t1)
    fence rw, rw
    fence.i
fault_csr_done:
    ebreak
    j fault_csr_done
.section .data,"aw"
.balign 4096
.globl fault_csr_data
fault_csr_data:
    .dword 0, 0
