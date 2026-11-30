/* The user programs, embedded as ELF executables (built by tools/build-user.sh before the kernel is linked). */
.section .rodata,"a"
.balign 16
.macro BLOB name
.global caldera_blob_\name
.global caldera_blob_\name\()_end
caldera_blob_\name:
    .incbin "build/arm64/user/\name\().elf"
caldera_blob_\name\()_end:
.balign 16
.endm
BLOB ping
BLOB ipcecho
BLOB evil
BLOB isolate
BLOB spin
