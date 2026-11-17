/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 Chair of EDA, Technical University of Munich */

ENTRY(_start)
SECTIONS
{
    . = 0x80000080;
    .text : { *(.text*) }
    . = 0x80000800;
    .data : { *(.data*) }
    . = 0x80001000;
    .tohost : { *(.tohost) }
}
