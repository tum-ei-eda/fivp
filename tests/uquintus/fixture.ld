ENTRY(_start)

SECTIONS
{
    . = 0x80000080;
    .text : { *(.text*) }
    ASSERT(. <= 0x80001000, "fixture code overlaps data")

    . = 0x80001000;
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    ASSERT(. <= 0x80100000, "fixture data exceeds RAM")
}
