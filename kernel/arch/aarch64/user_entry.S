.section .text,"ax"
.global caldera_enter_user
.type caldera_enter_user,%function
/* x0 = entry, x1 = user stack pointer, x2 = kernel stack top (SP_EL1 for every later exception from EL0),
 * x3 = value for x0 (argc), x4 = value for x1 (argv). Drops to EL0t with IRQs enabled and no kernel register values left behind. */
caldera_enter_user:
    /* Mask IRQs first: ELR_EL1/SPSR_EL1 are overwritten by any exception taken at EL1, so a timer tick between the msr below and the
     * eret would send the process to a kernel address (an instruction abort at EL0). The eret restores SPSR = 0, so EL0 runs unmasked. */
    msr daifset, #2
    msr elr_el1, x0
    msr sp_el0, x1
    msr spsr_el1, xzr
    mov sp, x2
    mov x0, x3
    mov x1, x4
    .irp n,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    mov x\n, xzr
    .endr
    eret
