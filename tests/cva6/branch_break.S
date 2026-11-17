/* A speculative/squashed EBREAK must not stop the runtime. */
.section .text.start,"ax"
.globl _start, branch_done
_start:
    .option norvc
    li a0, 0
    li t0, 1
    beq t0, t0, 1f
    ebreak
1:
    li a0, 1
    li t0, 2
    bne t0, zero, 2f
    ebreak
2:
    li a0, 2
branch_done:
    ebreak
    j branch_done
