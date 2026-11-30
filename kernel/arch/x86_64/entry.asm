BITS 64

section .text
global _start
extern kernel_main

global caldera_load_gdt
global caldera_load_idt
global caldera_default_interrupt
global caldera_timer_interrupt
extern caldera_timer_tick

_start:
    cli
    mov rsp, 0x800000
    and rsp, -16
    mov rdi, rcx
    call kernel_main

.halt:
    hlt
    jmp .halt

caldera_load_gdt:
    lgdt [rdi]
    push 0x08
    lea rax, [rel .reload_cs]
    push rax
    retfq
.reload_cs:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    ret

caldera_load_idt:
    lidt [rdi]
    ret

caldera_default_interrupt:
    cli
.interrupt_halt:
    hlt
    jmp .interrupt_halt

caldera_timer_interrupt:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    call caldera_timer_tick
    mov al, 0x20
    out 0x20, al
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    iretq
