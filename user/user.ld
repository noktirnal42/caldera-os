ENTRY(_start)
PHDRS {
    text PT_LOAD FLAGS(5);    /* read, execute */
    data PT_LOAD FLAGS(6);    /* read, write */
}
SECTIONS {
    . = 0x400000;
    .text : { *(.text.start) *(.text .text.*) } :text
    .rodata : { *(.rodata .rodata.*) } :text
    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.* COMMON) } :data
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
