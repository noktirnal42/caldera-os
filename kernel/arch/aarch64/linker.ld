OUTPUT_FORMAT(elf64-littleaarch64)
ENTRY(_start)
SECTIONS {
    . = 0x42000000;
    __caldera_text_start = .;
    .text : { *(.text.entry) *(.text .text.*) }
    . = ALIGN(4096);
    __caldera_text_end = .;
    .rodata : { *(.rodata .rodata.*) }
    . = ALIGN(4096);
    __caldera_rodata_end = .;
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.* COMMON) }
    . = ALIGN(4096);
    __caldera_image_end = .;
    ASSERT(. <= 0x42200000, "ARM64 kernel image and bss leave less than 256 KiB for the boot stack")
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
