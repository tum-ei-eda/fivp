# SPDX-License-Identifier: Apache-2.0
.option norvc
.section .text

# Only funct3=0 is implemented. Numeric register arguments avoid requiring a
# custom assembler: rd += rs1 != 0 ? sext(imm_nz) : sext(imm_z), modulo 2**32.
.macro sacc rd, rs1, imm_nz, imm_z
    .word (((\imm_z) & 63) << 26) | (((\imm_nz) & 63) << 20) | ((\rs1) << 15) | ((\rd) << 7) | 0x2b
.endm
.macro record reg
    sw \reg, 0(t6)
    addi t6, t6, 4
.endm

# Each producer/consumer pair is adjacent, including all three SACC source
# relationships and both source positions of each RV32M operation.
.macro m_chain operation
    li s1, -7
    li s2, 3
    li t0, 1
    \operation t1, s1, s2
    sacc 6, 5, -32, 31
    record t1

    li t1, -7
    \operation t0, s1, s2
    sacc 6, 5, 31, -32
    record t1

    \operation t1, s1, s2
    sacc 6, 6, -7, 11
    record t1

    li t1, -7
    sacc 6, 0, -32, 31
    \operation t2, t1, s2
    record t2

    li t1, 3
    sacc 6, 0, -32, 31
    \operation t2, s1, t1
    record t2
.endm

.globl _start
_start:
    li a0, 0
    la t6, sacc_data
    m_chain mul
    m_chain mulh
    m_chain mulhsu
    m_chain mulhu
    m_chain div
    m_chain divu
    m_chain rem
    m_chain remu

    # Zero and full-width nonzero conditions, immediate bounds and wraparound.
    li t0, 0
    li t1, 0xffffffff
    sacc 6, 5, -32, 31
    record t1
    li t0, 0x80000000
    sacc 6, 5, -32, 31
    record t1
    li t0, 0xffffffff
    li t1, 0x7fffffff
    sacc 6, 5, 31, -32
    record t1

    # Alias rd=rs1 through zero/nonzero transitions and adjacent SACC updates.
    li t1, 0
    sacc 6, 6, 31, -32
    record t1
    sacc 6, 6, 31, -32
    sacc 6, 6, 1, -1
    record t1
    sacc 6, 6, 31, -32
    record t1

    sacc 0, 5, -32, 31
    record zero
    sacc 0, 0, -32, 31
    record zero
    li t1, 7
    sacc 6, 0, 31, -32
    record t1
    li t1, 7
    sacc 6, 0, 0, 0
    record t1

    # Immediate load-to-condition, load-to-old-rd and load-to-both hazards.
    la s3, sacc_input
    li t1, 100
    lw t0, 0(s3)
    sacc 6, 5, -32, 31
    record t1
    lw t1, 4(s3)
    sacc 6, 5, 31, -32
    record t1
    lw t1, 0(s3)
    sacc 6, 6, -32, 31
    record t1
    li t1, 100
    lw t0, 8(s3)
    sacc 6, 5, -32, 31
    add t2, t1, t1
    record t2

    # A branch immediately consumes the SACC result; the skipped EBREAK must
    # never become the runtime's terminating instruction.
    li t1, -31
    sacc 6, 0, -32, 31
    beq t1, zero, sacc_branch_taken
.globl sacc_wrong_path_ebreak
sacc_wrong_path_ebreak:
    ebreak
sacc_branch_taken:
    li a0, 1
    li a1, 0x53414343
    record a1
    fence rw, rw
.globl sacc_done
sacc_done:
    ebreak
    j sacc_done

.section .data
.balign 4
sacc_data:
    .space 0x200
sacc_input:
    .word 0x80000000, 0xffffffff, 0
