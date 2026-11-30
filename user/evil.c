#include "libc.h"
/* One misbehaviour per run, chosen by the argument. Every case except 8 must get the process killed
 * by the kernel; reaching the end (exit code 99) means a protection did not work. */
int main(uint64_t arg, char **argv) {
    if (argv) arg = (uint64_t)atoi(argv[1]);                     /* started by spawn: the case number is argv[1]; otherwise it is x0 */
    switch (arg) {
    case 0: *(volatile uint64_t *)0x48000000ULL = 1; break;                 /* store to kernel RAM */
    case 1: (void)*(volatile uint64_t *)0x42000000ULL; break;               /* read kernel text */
    case 2: ((void (*)(void))0x42000000ULL)(); break;                       /* execute kernel code */
    case 3: *(volatile uint32_t *)(CALDERA_USER_BASE + 0x100) = 0; break;   /* write its own code */
    case 4: *(volatile uint64_t *)(CALDERA_USER_GUARD + 8) = 1; break;      /* stack guard page */
    case 5: __asm__ volatile(".inst 0x9e670000"); break;                    /* fmov d0, x0: floating point */
    case 6: { uint64_t v; __asm__ volatile("mrs %0, ttbr0_el1" : "=r"(v)); (void)v; } break;  /* read a system register */
    case 7: __asm__ volatile("msr vbar_el1, %0" :: "r"(0ULL)); break;       /* write a system register */
    case 8: {                                                               /* abuse the system calls instead */
        int fails = 0;
        message_t m = { 0, 0, 0 };
        if (caldera_syscall3(999, 0, 0, 0) != CALDERA_E_NOSYS) ++fails;
        if (sys_send(0, &m) != CALDERA_E_BADHANDLE) ++fails;                /* it has no handles at all */
        if (sys_recv(0, &m, CALDERA_RECV_WAIT) != CALDERA_E_BADHANDLE) ++fails;
        if (sys_print("x", 1) != CALDERA_E_PERM) ++fails;                   /* no debug capability */
        if (sys_getpid() <= 0) ++fails;
        return fails;
    }
    case 11: return sys_spawn("/BIN/HELLO.ELF", 0, 0) == CALDERA_E_PERM ? 0 : 1;      /* no spawn capability: refused */
    case 9: __asm__ volatile("brk #0"); break;                              /* breakpoint from EL0 */
    case 10: __asm__ volatile(".inst 0x00000000"); break;                   /* undefined instruction */
    }
    return 99;
}
