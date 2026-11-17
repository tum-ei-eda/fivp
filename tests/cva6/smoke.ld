ENTRY(_start)
SECTIONS {
    . = 0x80000080;
    .text : { *(.text.start) *(.text*) }
    . = ALIGN(4096);
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
}
