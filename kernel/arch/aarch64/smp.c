#include "smp.h"
#include "platform_kernel.h"
#include "timer.h"
#define MAX_CPUS 8
#define STACK 16384
/* One record per started processor; its address is the context id PSCI passes to caldera_secondary_entry (entry.S), so the field offsets are used there. */
typedef struct { UINT64 sp, ttbr0, tcr, mair, sctlr, vbar; volatile UINT32 online; UINT32 pad; UINT64 mpidr; } caldera_smp_boot;
static caldera_smp_boot boot[MAX_CPUS] __attribute__((aligned(64)));
static UINT8 stacks[MAX_CPUS][STACK] __attribute__((aligned(16)));
extern char caldera_vectors[];
extern void caldera_secondary_entry(void);
void caldera_secondary_main(caldera_smp_boot *b) {
    __asm__ volatile("dsb ish" ::: "memory");
    b->online = 1;                                                       /* the MMU is on with the same cacheable mappings: the boot processor sees this */
    __asm__ volatile("dsb ish\n\tsev" ::: "memory");
}
static INT64 psci_cpu_on(UINT32 method, UINT64 mpidr, UINT64 entry, UINT64 ctx) {
    register UINT64 x0 __asm__("x0") = 0xC4000003ULL, x1 __asm__("x1") = mpidr, x2 __asm__("x2") = entry, x3 __asm__("x3") = ctx;
    if (method == 2) __asm__ volatile("hvc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17");
    else __asm__ volatile("smc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17");
    return (INT64)x0;
}
static void hex(char *o, UINT64 v) { static const char d[] = "0123456789abcdef"; int i = 0; o[i++] = '0'; o[i++] = 'x'; int started = 0; for (int s = 60; s >= 0; s -= 4) { int n = (int)((v >> s) & 15); if (n || started || s == 0) { o[i++] = d[n]; started = 1; } } o[i] = 0; }
static void line(void (*log)(const char *), const char *a, UINT64 v, const char *b) { char buf[160]; unsigned i = 0; for (; *a && i < 100; ++a) buf[i++] = *a; char h[20]; hex(h, v); for (char *q = h; *q; ++q) buf[i++] = *q; for (; *b && i < 150; ++b) buf[i++] = *b; buf[i] = 0; log(buf); }
unsigned caldera_smp_start(unsigned *listed, void (*log)(const char *line)) {
    const caldera_plat_cfg *c = caldera_plat();
    if (listed) *listed = c->ncpu;
    if (!c->psci || c->ncpu < 2) return 1;
    UINT64 me; __asm__ volatile("mrs %0, mpidr_el1" : "=r"(me)); me &= 0xFF00FFFFFFULL;
    UINT64 ttbr0, tcr, mair, sctlr;
    __asm__ volatile("mrs %0, ttbr0_el1" : "=r"(ttbr0)); __asm__ volatile("mrs %0, tcr_el1" : "=r"(tcr)); __asm__ volatile("mrs %0, mair_el1" : "=r"(mair)); __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    unsigned online = 1, idx = 0;
    for (UINT32 i = 0; i < c->ncpu && i < MAX_CPUS; ++i) {
        UINT64 mp = c->cpu_mpidr[i]; if (mp == me) continue;
        caldera_smp_boot *b = &boot[idx++];
        b->sp = (UINT64)(UINTN)&stacks[idx - 1][STACK]; b->ttbr0 = ttbr0; b->tcr = tcr; b->mair = mair; b->sctlr = sctlr; b->vbar = (UINT64)(UINTN)caldera_vectors; b->online = 0; b->mpidr = mp;
        for (UINT64 a = (UINT64)(UINTN)b & ~63ULL; a < (UINT64)(UINTN)b + sizeof *b; a += 64) __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");           /* the new processor reads this with its caches off */
        __asm__ volatile("dsb sy" ::: "memory");
        INT64 r = psci_cpu_on(c->psci, mp, (UINT64)(UINTN)caldera_secondary_entry, (UINT64)(UINTN)b);
        if (r != 0) { line(log, "SMP: PSCI CPU_ON refused for MPIDR ", mp, ""); line(log, "SMP:   PSCI status ", (UINT64)(r < 0 ? -r : r), " (negated)"); continue; }
        UINT64 f = caldera_counter_frequency(), t0 = caldera_counter_read(); int up = 0;
        while (caldera_counter_read() - t0 < f) { __asm__ volatile("dc ivac, %0" :: "r"((UINT64)(UINTN)&b->online) : "memory"); if (b->online) { up = 1; break; } }
        if (up) { ++online; line(log, "SMP: processor with MPIDR ", mp, " is online and parked"); } else line(log, "SMP: processor with MPIDR ", mp, " did not come up within a second");
    }
    return online;
}
