/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 Chair of EDA, Technical University of Munich */

.option norvc
.section .text
.globl _start
_start:
  la t0, trap_vector
  csrw mtvec, t0
  li t0, 0x12345678
  li t1, 0x11111111
  add t2, t0, t1
  la t3, result
  sw t2, 0(t3)
  lw t4, 0(t3)
  bne t2, t4, fail
  li s2, 0x123
  li a0, 1
  la t3, tohost
  sw a0, 0(t3)
  nop
  nop
  nop
  ebreak
1: j 1b
fail:
  li a0, 2
  la t3, tohost
  sw a0, 0(t3)
  j fail
.balign 128
trap_vector:
  /* Nested unexpected traps raise the core's security alert. Keep the trap
     target in RAM when testing corrupt checkpoint interface sidebands. */
  .word 0
.section .data
.balign 4
result: .word 0
.section .tohost,"aw"
.balign 8
tohost: .dword 0
