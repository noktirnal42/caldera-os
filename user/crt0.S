.section .text.start,"ax"
.global _start
_start:
    mov x29, xzr
    bl main            /* x0 = the argument the kernel passed */
    mov x8, #1         /* CALDERA_SYS_EXIT with main's return value */
    svc #0
1:  b 1b
