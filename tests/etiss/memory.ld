/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 Chair of EDA, Technical University of Munich */

OUTPUT_ARCH(riscv)
ENTRY(_start)
PHDRS { ram PT_LOAD FLAGS(7); }
SECTIONS {
    . = 0x80000000;
    .text : { *(.text*) } :ram
    .data : { *(.data*) } :ram
    .bss : { *(.bss*) } :ram
}
