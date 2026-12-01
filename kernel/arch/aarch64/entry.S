.section .text.entry,"ax"
.global _start
_start:
    msr spsel, #1
    /* The image may be larger than an old loader reserved: the handoff must carry CALDERA_RESERVE_MAGIC (offset 152) and a ReserveEnd (offset 160) of at least 0x42240000, else say so and stop
     * (the stack would sit in memory the firmware may hand to something else). Offsets are asserted in main.c. */
    cbz x0, 9f
    ldr w2, [x0, #152]
    ldr w3, =0x32565352
    cmp w2, w3
    b.ne 9f
    ldr x2, [x0, #160]
    ldr x3, =0x42240000
    cmp x2, x3
    b.lo 9f
    ldr x1, =0x42240000
    mov sp, x1
    bl kernel_main
1:  wfi
    b 1b
9:  ldr x1, =0x09000000                   /* QEMU virt's PL011; other machines see nothing but still stop */
    adr x2, 8f
7:  ldrb w3, [x2], #1
    cbz w3, 1b
    strb w3, [x1]
    b 7b
8:  .asciz "CALDERA ARM64: the boot loader reserved too little memory for this kernel: update the loader (BOOTAA64.EFI) first\r\n"
    .balign 4

.global caldera_secondary_entry
caldera_secondary_entry:                  /* a processor started by PSCI CPU_ON: x0 = the address of its caldera_smp_boot record; MMU off, interrupts masked */
    msr daifset, #0xf
    ldr x6, [x0, #0]                      /* sp */
    ldr x1, [x0, #8]                      /* ttbr0 */
    ldr x2, [x0, #16]                     /* tcr */
    ldr x3, [x0, #24]                     /* mair */
    ldr x4, [x0, #32]                     /* sctlr */
    ldr x5, [x0, #40]                     /* vbar */
    msr mair_el1, x3
    msr tcr_el1, x2
    msr ttbr0_el1, x1
    isb
    tlbi vmalle1
    dsb nsh
    isb
    msr sctlr_el1, x4                     /* the MMU and caches on, with the boot processor's tables: the kernel is identity mapped */
    isb
    msr vbar_el1, x5
    mov sp, x6
    bl caldera_secondary_main
1:  wfe
    b 1b

.section .text.vectors,"ax"
.align 11
.global caldera_vectors
caldera_vectors:
/* 16 vectors: [0-3] current EL/SP0, [4-7] current EL/SPx, [8-11] lower EL A64, [12-15] lower EL A32.
 * Each saves a full caldera_exception_frame (see exception.h) and tags it with its index. */
.macro VEC n
    sub sp, sp, #304
    stp x0, x1, [sp, #0]
    mov x0, #\n
    b caldera_exc_common
    .balign 128
.endm
    VEC 0
    VEC 1
    VEC 2
    VEC 3
    VEC 4
    VEC 5
    VEC 6
    VEC 7
    VEC 8
    VEC 9
    VEC 10
    VEC 11
    VEC 12
    VEC 13
    VEC 14
    VEC 15

caldera_exc_common:
    str x0, [sp, #288]            /* vector index (x0/x1 already saved) */
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    str x30, [sp, #240]
    mrs x1, sp_el0
    mrs x2, elr_el1
    mrs x3, spsr_el1
    mrs x4, esr_el1
    mrs x5, far_el1
    str x1, [sp, #248]
    stp x2, x3, [sp, #256]
    stp x4, x5, [sp, #272]
    mov x0, sp
    bl caldera_exception_handler
    ldp x2, x3, [sp, #256]        /* handler may have adjusted ELR/SPSR */
    ldr x1, [sp, #248]
    msr elr_el1, x2
    msr spsr_el1, x3
    msr sp_el0, x1
    ldr x30, [sp, #240]
    ldp x28, x29, [sp, #224]
    ldp x26, x27, [sp, #208]
    ldp x24, x25, [sp, #192]
    ldp x22, x23, [sp, #176]
    ldp x20, x21, [sp, #160]
    ldp x18, x19, [sp, #144]
    ldp x16, x17, [sp, #128]
    ldp x14, x15, [sp, #112]
    ldp x12, x13, [sp, #96]
    ldp x10, x11, [sp, #80]
    ldp x8, x9, [sp, #64]
    ldp x6, x7, [sp, #48]
    ldp x4, x5, [sp, #32]
    ldp x2, x3, [sp, #16]
    ldp x0, x1, [sp, #0]
    add sp, sp, #304
    eret

.section .text,"ax"
.global caldera_exception_selftest
.type caldera_exception_selftest,%function
/* Fill x0..x28 and x30 with patterns, take a breakpoint the handler skips, verify all survived. */
caldera_exception_selftest:
    stp x19, x20, [sp, #-96]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28
    mov x\n, #(0xA500 + \n)
    .endr
    mov x29, #0xA5
    mov x30, #(0xA500 + 30)
    brk #0x42
    sub x29, x29, #0xA5
    cbnz x29, 2f
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28
    mov x29, #(0xA500 + \n)
    cmp x\n, x29
    b.ne 2f
    .endr
    mov x29, #(0xA500 + 30)
    cmp x30, x29
    b.ne 2f
    mov x0, #1
    b 3f
2:  mov x0, #0
3:  ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #96
    ret
