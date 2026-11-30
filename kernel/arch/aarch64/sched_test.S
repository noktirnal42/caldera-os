.section .text,"ax"
.global caldera_register_torture
.type caldera_register_torture,%function
/* x0 = seed, x1 = stop pointer. Frame: patterns [0,240) for x0-x28 and x30, stop ptr 240, iterations 248,
 * saved x19-x30 [256,352). Returns iterations, or 0 if any register changed. */
caldera_register_torture:
    sub sp, sp, #352
    stp x19, x20, [sp, #256]
    stp x21, x22, [sp, #272]
    stp x23, x24, [sp, #288]
    stp x25, x26, [sp, #304]
    stp x27, x28, [sp, #320]
    stp x29, x30, [sp, #336]
    str x1, [sp, #240]
    str xzr, [sp, #248]
    mov x3, #0x0101
    movk x3, #0x0101, lsl #16
    movk x3, #0x0101, lsl #32
    movk x3, #0x0101, lsl #48
    mov x2, x0
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29
    str x2, [sp, #(8 * \n)]
    add x2, x2, x3
    .endr
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28
    ldr x\n, [sp, #(8 * \n)]
    .endr
    ldr x30, [sp, #232]
1:
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28
    ldr x29, [sp, #(8 * \n)]
    cmp x\n, x29
    b.ne 2f
    .endr
    ldr x29, [sp, #232]
    cmp x30, x29
    b.ne 2f
    ldr x29, [sp, #248]
    add x29, x29, #1
    str x29, [sp, #248]
    ldr x29, [sp, #240]
    ldr x29, [x29]
    cbz x29, 1b
    ldr x0, [sp, #248]
    b 3f
2:  mov x0, #0
3:  ldp x19, x20, [sp, #256]
    ldp x21, x22, [sp, #272]
    ldp x23, x24, [sp, #288]
    ldp x25, x26, [sp, #304]
    ldp x27, x28, [sp, #320]
    ldp x29, x30, [sp, #336]
    add sp, sp, #352
    ret
