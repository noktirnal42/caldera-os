#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/acpi.h"
#include "../kernel/fdt.h"
/* usage: platform_test [FILE.dtb GIC_VERSION GICD GICC_OR_GICR UART TIMER_INTID GICR_SIZE UART_INTID MSI_BASE PSCI NCPU]... (the expected values come from dtc's rendering of the same file); with no arguments only the ACPI part runs */
static uint8_t mem[0x4000];
static const uint8_t *rd(void *ctx, uint64_t p, uint64_t n) { (void)ctx; return p + n <= sizeof mem && p + n >= p ? mem + p : 0; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (8 * i)); }
static void fix(uint8_t *t, uint32_t len, uint32_t sumoff) { t[sumoff] = 0; uint8_t s = 0; for (uint32_t i = 0; i < len; ++i) s = (uint8_t)(s + t[i]); t[sumoff] = (uint8_t)-s; }
/* tables at: RSDP 0x100, XSDT 0x200, MADT 0x400, SPCR 0x800, GTDT 0xA00 */
static void header(uint8_t *t, const char *sig, uint32_t len) { memcpy(t, sig, 4); put32(t + 4, len); t[8] = 2; }
typedef struct { int version_byte; int with_gicc, with_gicr, with_gicd; uint64_t gicd, gicc, gicr; uint32_t gicr_len; int uart_kind; uint64_t uart; int spcr, gtdt; uint32_t gsiv; } cfg;
static uint64_t g_msi; static int g_msi_len = 24; static int g_ncpu = 0, g_fadt = 0, g_fadt_len = 276, g_short_gicc = 0; static uint8_t g_arm_boot = 0;
static void build(const cfg *c) {
    memset(mem, 0, sizeof mem);
    memcpy(mem + 0x100, "RSD PTR ", 8); mem[0x100 + 15] = 2; put32(mem + 0x100 + 20, 36); put64(mem + 0x100 + 24, 0x200); fix(mem + 0x100, 20, 8); fix(mem + 0x100, 36, 32);
    uint32_t nt = 1 + (c->spcr ? 1 : 0) + (c->gtdt ? 1 : 0) + (g_fadt ? 1 : 0); header(mem + 0x200, "XSDT", 36 + 8 * nt); uint32_t k = 0; put64(mem + 0x200 + 36 + 8 * k++, 0x400);
    if (c->spcr) put64(mem + 0x200 + 36 + 8 * k++, 0x800);
    if (c->gtdt) put64(mem + 0x200 + 36 + 8 * k++, 0xA00);
    if (g_fadt) put64(mem + 0x200 + 36 + 8 * k++, 0xC00);
    fix(mem + 0x200, 36 + 8 * nt, 9);
    if (g_fadt) { uint8_t *f = mem + 0xC00; header(f, "FACP", (uint32_t)g_fadt_len); f[129] = g_arm_boot; fix(f, (uint32_t)g_fadt_len, 9); }
    uint32_t e = 44; uint8_t *m = mem + 0x400; header(m, "APIC", 0);
    if (g_short_gicc) { m[e] = 0xB; m[e + 1] = 60; put32(m + e + 12, 1); e += 60; }                        /* a GICC entry too short to hold an MPIDR */
    for (int i = 0; i < g_ncpu; ++i) { m[e] = 0xB; m[e + 1] = 80; put32(m + e + 12, i == 3 ? 0 : 1); put64(m + e + 68, i == 1 ? 0x0000000100ull | 0x5500000000000000ull : (uint64_t)i); e += 80; }       /* the 4th is disabled; the 2nd has bits outside the affinity fields */
    if (c->with_gicc) { m[e] = 0xB; m[e + 1] = 80; put64(m + e + 32, c->gicc); put64(m + e + 60, c->gicr); e += 80; }
    if (c->with_gicd) { m[e] = 0xC; m[e + 1] = 24; put64(m + e + 8, c->gicd); m[e + 20] = (uint8_t)c->version_byte; e += 24; }
    if (g_msi) { m[e] = 0xD; m[e + 1] = (uint8_t)g_msi_len; put64(m + e + 8, g_msi); e += (uint32_t)g_msi_len; }
    if (c->with_gicr) { m[e] = 0xE; m[e + 1] = 16; put64(m + e + 4, c->gicr); put32(m + e + 12, c->gicr_len); e += 16; }
    put32(m + 4, e); fix(m, e, 9);
    if (c->spcr) { uint8_t *t = mem + 0x800; header(t, "SPCR", 80); t[36] = (uint8_t)c->uart_kind; t[40] = 0; t[41] = 32; put64(t + 44, c->uart); t[52] = 8; put32(t + 54, 33); fix(t, 80, 9); }
    if (c->gtdt) { uint8_t *t = mem + 0xA00; header(t, "GTDT", 104); put32(t + 56, c->gsiv); fix(t, 104, 9); }
}

/* ---- a tiny device tree builder for the cases the two real QEMU trees do not contain ---- */
typedef struct { uint8_t s[2048]; size_t n; char str[1024]; size_t sn; } fb;
static void fput(fb *b, uint32_t v) { b->s[b->n++] = (uint8_t)(v >> 24); b->s[b->n++] = (uint8_t)(v >> 16); b->s[b->n++] = (uint8_t)(v >> 8); b->s[b->n++] = (uint8_t)v; }
static void fbegin(fb *b, const char *name) { fput(b, 1); size_t l = strlen(name) + 1; memcpy(b->s + b->n, name, l); b->n += l; while (b->n & 3) b->s[b->n++] = 0; }
static void fend(fb *b) { fput(b, 2); }
static void fprop(fb *b, const char *name, const void *v, uint32_t len) {
    fput(b, 3); fput(b, len); fput(b, (uint32_t)b->sn); size_t l = strlen(name) + 1; memcpy(b->str + b->sn, name, l); b->sn += l;
    memcpy(b->s + b->n, v, len); b->n += len; while (b->n & 3) b->s[b->n++] = 0;
}
static void fcells(fb *b, const char *name, const uint32_t *c, unsigned n) { uint8_t t[64]; for (unsigned i = 0; i < n; ++i) { t[4 * i] = (uint8_t)(c[i] >> 24); t[4 * i + 1] = (uint8_t)(c[i] >> 16); t[4 * i + 2] = (uint8_t)(c[i] >> 8); t[4 * i + 3] = (uint8_t)c[i]; } fprop(b, name, t, 4 * n); }
static void fcell1(fb *b, const char *name, uint32_t v) { fcells(b, name, &v, 1); }
static size_t fblob(fb *b, uint8_t *out) {                    /* header + structure block (+ end token) + strings */
    fput(b, 9); size_t total = 40 + b->n + b->sn; memset(out, 0, 40);
    uint32_t h[10] = { 0xd00dfeedu, (uint32_t)total, 40, (uint32_t)(40 + b->n), 40, 17, 16, 0, (uint32_t)b->sn, (uint32_t)b->n };
    for (int i = 0; i < 10; ++i) { out[4 * i] = (uint8_t)(h[i] >> 24); out[4 * i + 1] = (uint8_t)(h[i] >> 16); out[4 * i + 2] = (uint8_t)(h[i] >> 8); out[4 * i + 3] = (uint8_t)h[i]; }
    memcpy(out + 40, b->s, b->n); memcpy(out + 40 + b->n, b->str, b->sn); return total;
}
static void fcompat(fb *b, const char *a, const char *c) { char t[128]; size_t la = strlen(a) + 1, lc = c ? strlen(c) + 1 : 0; memcpy(t, a, la); if (c) memcpy(t + la, c, lc); fprop(b, "compatible", t, (uint32_t)(la + lc)); }
static uint8_t blob2[4096];
static void fdt_cases(void) {
    caldera_platform p; fb b; uint32_t r4[4], r8[8], tim[12] = { 1, 13, 4, 1, 14, 4, 1, 11, 4, 1, 10, 4 };
    /* one cell of address and size at the root, a GIC node whose OWN cell counts (for its children) differ: reg uses the PARENT's counts */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1);
    fbegin(&b, "intc@1000"); fcompat(&b, "arm,cortex-a15-gic", 0); fcell1(&b, "#address-cells", 2); fcell1(&b, "#size-cells", 2); r4[0] = 0x1000; r4[1] = 0x100; r4[2] = 0x2000; r4[3] = 0x200; fcells(&b, "reg", r4, 4); fend(&b);
    fend(&b); size_t n = fblob(&b, blob2);
    assert(caldera_fdt_platform(blob2, n, &p) == PLAT_GIC && p.gic_version == 2 && p.gicd_base == 0x1000 && p.gicc_base == 0x2000);
    /* the older compatible names are accepted; a GIC node with a single reg entry is not usable; neither is an unknown controller */
    static const char *const names[] = { "arm,cortex-a15-gic", "arm,cortex-a9-gic", "arm,cortex-a7-gic", "arm,gic-400", "arm,arm11mp-gic" };
    for (unsigned i = 0; i < 5; ++i) { memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "gic"); fcompat(&b, "vendor,thing", names[i]); fcells(&b, "reg", r4, 4); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == PLAT_GIC && p.gicd_base == 0x1000 && p.gicc_base == 0x2000); }
    memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "gic"); fcompat(&b, "arm,gic-400", 0); fcells(&b, "reg", r4, 2); fend(&b); fend(&b); n = fblob(&b, blob2);
    assert(caldera_fdt_platform(blob2, n, &p) == 0);                                              /* one reg entry only: no CPU interface */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "gic"); fcompat(&b, "acme,gic-400x", 0); fcells(&b, "reg", r4, 4); fend(&b); fend(&b); n = fblob(&b, blob2);
    assert(caldera_fdt_platform(blob2, n, &p) == 0);
    /* GICv3: distributor, then the redistributor range with its own size (a third entry, the ITS-style frame, is ignored) */
    r8[0] = 0x8000; r8[1] = 0x10000; r8[2] = 0x80A0; r8[3] = 0xF60000; r8[4] = 0x9999; r8[5] = 0x9999; memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "gic"); fcompat(&b, "arm,gic-v3", 0); fcells(&b, "reg", r8, 6); fend(&b); fend(&b); n = fblob(&b, blob2);
    assert(caldera_fdt_platform(blob2, n, &p) == PLAT_GIC && p.gic_version == 3 && p.gicd_base == 0x8000 && p.gicr_base == 0x80A0 && p.gicr_size == 0xF60000 && p.gicc_base == 0);
    { uint32_t r2[2] = { 0x2000, 0x1000 }; static const char *const names[] = { "arm,gic-v2m-frame" };
      memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "v2m"); fcompat(&b, names[0], 0); fcells(&b, "reg", r2, 2); fend(&b); fend(&b); n = fblob(&b, blob2);
      assert(caldera_fdt_platform(blob2, n, &p) == PLAT_MSI && p.msi_base == 0x2000);
      memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "v2m"); fcompat(&b, names[0], 0); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);     /* a frame without an address */
      memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "v2m"); fcompat(&b, "arm,gic-v2m-framex", 0); fcells(&b, "reg", r2, 2); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0); }
    /* a PL011 needs a reg; other UARTs are not recognised; the first PL011 wins */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "uart@1"); fcompat(&b, "arm,pl011", "arm,primecell"); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);
    r4[0] = 0x9000; r4[1] = 0x1000; r4[2] = 0xA000; r4[3] = 0x1000;
    memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "u"); fcompat(&b, "ns16550a", 0); fcells(&b, "reg", r4, 2); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);
    memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "u"); fcompat(&b, "arm,pl011", 0); fcells(&b, "reg", r4, 2); fend(&b); fbegin(&b, "v"); fcompat(&b, "arm,pl011", 0); fcells(&b, "reg", r4 + 2, 2); fend(&b); fend(&b); n = fblob(&b, blob2);
    assert(caldera_fdt_platform(blob2, n, &p) == PLAT_UART && p.uart_base == 0x9000 && p.uart_kind == PLAT_UART_PL011 && p.uart_intid == 0);
    { uint32_t ui[3] = { 0, 5, 4 }; memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "u"); fcompat(&b, "arm,pl011", 0); fcells(&b, "reg", r4, 2); fcells(&b, "interrupts", ui, 3); fend(&b); fend(&b); n = fblob(&b, blob2);
      assert(caldera_fdt_platform(blob2, n, &p) == PLAT_UART && p.uart_intid == 37);
      ui[0] = 1; memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "u"); fcompat(&b, "arm,pl011", 0); fcells(&b, "reg", r4, 2); fcells(&b, "interrupts", ui, 3); fend(&b); fend(&b); n = fblob(&b, blob2);
      assert(caldera_fdt_platform(blob2, n, &p) == PLAT_UART && p.uart_intid == 0);                                                                  /* a PPI is not a serial interrupt */
      ui[0] = 0; ui[1] = 988; memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "u"); fcompat(&b, "arm,pl011", 0); fcells(&b, "reg", r4, 2); fcells(&b, "interrupts", ui, 3); fend(&b); fend(&b); n = fblob(&b, blob2);
      assert(caldera_fdt_platform(blob2, n, &p) == PLAT_UART && p.uart_intid == 0);                                                                  /* beyond the last SPI */
      ui[1] = 5; memset(&b, 0, sizeof b); fbegin(&b, ""); fcell1(&b, "#address-cells", 1); fcell1(&b, "#size-cells", 1); fbegin(&b, "u"); fcompat(&b, "arm,pl011", 0); fcells(&b, "reg", r4, 2); fcells(&b, "interrupts", ui, 2); fend(&b); fend(&b); n = fblob(&b, blob2);
      assert(caldera_fdt_platform(blob2, n, &p) == PLAT_UART && p.uart_intid == 0); }                                                                /* a short interrupts property */
    /* timers: the second (non-secure physical) interrupt of either compatible name; SPI type or a short list is not a timer */
    static const char *const tn[2] = { "arm,armv8-timer", "arm,armv7-timer" };
    for (unsigned i = 0; i < 2; ++i) { memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "timer"); fcompat(&b, tn[i], 0); fcells(&b, "interrupts", tim, 12); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == PLAT_TIMER && p.timer_intid == 30); }
    uint32_t spi[12] = { 1, 13, 4, 0, 14, 4, 1, 11, 4, 1, 10, 4 };                                   /* the second entry is an SPI */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "timer"); fcompat(&b, "arm,armv8-timer", 0); fcells(&b, "interrupts", spi, 12); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);
    uint32_t big[12] = { 1, 13, 4, 1, 16, 4, 1, 11, 4, 1, 10, 4 };                                    /* PPI numbers are 0..15 */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "timer"); fcompat(&b, "arm,armv8-timer", 0); fcells(&b, "interrupts", big, 12); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "timer"); fcompat(&b, "arm,armv8-timer", 0); fcells(&b, "interrupts", tim, 3); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);      /* three cells: only the secure timer */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "timer"); fcompat(&b, "arm,armv8-timer", 0); fcells(&b, "interrupts", tim, 5); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);               /* the second entry is cut short */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "timer"); fcompat(&b, "arm,armv8-timer", 0); fcells(&b, "interrupts", tim, 6); fend(&b); fend(&b); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == PLAT_TIMER && p.timer_intid == 30);
    /* a node whose properties are cut off by the end of the structure block is ignored, not read */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "gic"); fcompat(&b, "arm,gic-400", 0); fcells(&b, "reg", r4, 4); n = fblob(&b, blob2); assert(caldera_fdt_platform(blob2, n, &p) == 0);               /* no closing tokens */
}

static void smp_cases(void) {
    caldera_platform p; cfg v2 = { 2, 1, 0, 1, 0x08000000, 0x08010000, 0, 0, 3, 0x09000000, 1, 1, 30 };
    g_ncpu = 4; g_fadt = 1; g_arm_boot = 3; build(&v2);
    int r = caldera_acpi_platform(0x100, rd, 0, &p); assert((r & PLAT_SMP) && p.psci == PLAT_PSCI_HVC && p.ncpu == 3 && p.cpu_mpidr[0] == 0 && p.cpu_mpidr[1] == 0x100 && p.cpu_mpidr[2] == 2);   /* the disabled one is not listed; unrelated bits are masked */
    g_arm_boot = 1; build(&v2); r = caldera_acpi_platform(0x100, rd, 0, &p); assert((r & PLAT_SMP) && p.psci == PLAT_PSCI_SMC);                                                           /* PSCI over SMC */
    g_arm_boot = 2; build(&v2); r = caldera_acpi_platform(0x100, rd, 0, &p); assert(!(r & PLAT_SMP) && p.psci == PLAT_PSCI_NONE && p.ncpu == 0);                                           /* not PSCI compliant: no way to start processors */
    g_arm_boot = 3; g_ncpu = 0; build(&v2); r = caldera_acpi_platform(0x100, rd, 0, &p); assert(!(r & PLAT_SMP) && p.ncpu == 0);                                                         /* PSCI but no processor list */
    g_ncpu = 10; build(&v2); r = caldera_acpi_platform(0x100, rd, 0, &p); assert((r & PLAT_SMP) && p.ncpu == 8);                                                                          /* at most eight are kept */
    g_ncpu = 4; g_fadt = 1; build(&v2); mem[0xC00 + 9] ^= 1; r = caldera_acpi_platform(0x100, rd, 0, &p); assert(!(r & PLAT_SMP) && !p.psci);                                            /* a bad FADT checksum */
    g_ncpu = 2; g_short_gicc = 1; build(&v2); r = caldera_acpi_platform(0x100, rd, 0, &p); assert((r & PLAT_SMP) && p.ncpu == 2); g_short_gicc = 0;                                                  /* the short entry adds no processor */
    g_fadt_len = 120; mem[0xC00 + 129] = 3; build(&v2); mem[0xC00 + 129] = 3; r = caldera_acpi_platform(0x100, rd, 0, &p); assert(!(r & PLAT_SMP) && !p.psci); g_fadt_len = 276;   /* an FADT too short to hold the boot flags */
    g_ncpu = 0; g_fadt = 0; g_arm_boot = 0;
    /* device tree: psci node (hvc or smc), cpu nodes with a one-cell address and no size */
    fb b; static uint8_t bl[4096]; uint32_t one = 1, zero = 0, c1 = 1, c3 = 3; size_t n;
    #define CPUNODE(mp) do { fbegin(&b, "cpu"); fprop(&b, "device_type", "cpu", 4); fcells(&b, "reg", &(uint32_t){ mp }, 1); fend(&b); } while (0)
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci-1.0", "arm,psci"); fprop(&b, "method", "hvc", 4); fend(&b);
    fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); CPUNODE(0); CPUNODE(1); CPUNODE(0x100); fend(&b); fend(&b); n = fblob(&b, bl);
    r = caldera_fdt_platform(bl, n, &p); assert(r == PLAT_SMP && p.psci == PLAT_PSCI_HVC && p.ncpu == 3 && p.cpu_mpidr[0] == 0 && p.cpu_mpidr[1] == 1 && p.cpu_mpidr[2] == 0x100);
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "smc", 4); fend(&b);
    fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); CPUNODE(0); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == PLAT_SMP && p.psci == PLAT_PSCI_SMC && p.ncpu == 1);
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "hvc", 4); fend(&b); fbegin(&b, "psci2"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "smc", 4); fend(&b);
    fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); CPUNODE(0); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == PLAT_SMP && p.psci == PLAT_PSCI_HVC);   /* the first PSCI node wins */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci-0.2", 0); fprop(&b, "method", "hvc", 4); fend(&b);
    fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); CPUNODE(0); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == PLAT_SMP);                    /* the 0.2 compatible alone */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "hvc", 4); fend(&b);
    fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); fbegin(&b, "cpu"); fprop(&b, "device_type", "cpu", 4); fend(&b); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == 0 && p.ncpu == 0);   /* a cpu node with no reg */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "foo", 4); fend(&b);
    fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); CPUNODE(0); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == 0 && p.psci == 0 && p.ncpu == 0);        /* an unknown method */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "hvc", 4); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == 0 && p.psci == PLAT_PSCI_HVC && p.ncpu == 0);   /* PSCI without processors */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1); CPUNODE(0); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == 0 && p.ncpu == 0);   /* processors without PSCI */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "psci"); fcompat(&b, "arm,psci", 0); fprop(&b, "method", "hvc", 4); fend(&b); fbegin(&b, "cpus"); fcells(&b, "#address-cells", &c1, 1); fcells(&b, "#size-cells", &zero, 1);
    for (int i = 0; i < 10; ++i) CPUNODE((uint32_t)i); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert((r & PLAT_SMP) && p.ncpu == PLAT_MAX_CPUS);          /* at most eight */
    memset(&b, 0, sizeof b); fbegin(&b, ""); fbegin(&b, "mem"); fprop(&b, "device_type", "memory", 7); fcells(&b, "reg", &(uint32_t){ 5 }, 1); fend(&b); fend(&b); n = fblob(&b, bl); r = caldera_fdt_platform(bl, n, &p); assert(r == 0 && p.ncpu == 0);
    (void)one; (void)c3;
}
/* ---- ACPI edge cases ---- */
static void acpi_cases(void) {
    caldera_platform p;
    { cfg c2 = { 2, 1, 0, 1, 0x08000000, 0x08010000, 0, 0, 3, 0x09000000, 1, 1, 30 }, c3 = { 3, 0, 1, 1, 0x08000000, 0, 0x080A0000, 0xF60000, 3, 0x09000000, 1, 1, 30 };   /* a GICv2m frame is the MSI doorbell of a GICv2; a GICv3 has none to offer */
      g_msi = 0x08020000; build(&c2); assert((caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_MSI) && p.msi_base == 0x08020000 && (p.have & PLAT_GIC));
      build(&c3); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_MSI) && p.msi_base == 0 && (p.have & PLAT_GIC));
      g_msi_len = 16; build(&c2); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_MSI)); g_msi_len = 24;                                           /* too short to be an MSI frame entry */
      g_msi = 0; build(&c2); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_MSI)); }
    { cfg c = { 2, 0, 0, 0, 0, 0, 0, 0, 3, 0x09000000, 1, 1, 30 }; build(&c); uint8_t *m = mem + 0x400; uint32_t e = 44;               /* a GICD entry, then a GICC entry too short to hold its base (20 bytes), whose neighbours look like a base address */
      m[e] = 0xC; m[e + 1] = 24; put64(m + e + 8, 0x08000000); m[e + 20] = 2; e += 24; m[e] = 0xB; m[e + 1] = 20; memset(m + e + 20, 0x11, 60); put32(m + 4, e + 80); fix(m, e + 80, 9);
      assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));
      m[e + 1] = 80; put64(m + e + 32, 0x08010000); fix(m, e + 80, 9); assert(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC); }                      /* the same entry at its proper length is used */
    cfg v3 = { 3, 1, 1, 1, 0x08000000, 0x08010000, 0x080A0000, 0xF60000, 0xE, 0x09000000, 1, 1, 30 };
    build(&v3); assert(caldera_acpi_platform(0x100, rd, 0, &p) == 7 && p.gic_version == 3 && p.gicc_base == 0 && p.gicr_base == 0x080A0000);                  /* GICC entries are present on v3 machines too (QEMU emits them): v3 ignores them */
    cfg v2 = { 2, 1, 0, 1, 0x08000000, 0x08010000, 0, 0, 3, 0x09000000, 1, 1, 30 };
    build(&v2); mem[0x800 + 40] = 1; fix(mem + 0x800, 80, 9); assert(caldera_acpi_platform(0x100, rd, 0, &p) == (PLAT_GIC | PLAT_TIMER));                       /* SPCR address in I/O space: not usable as memory */
    build(&v2); mem[0x800 + 52] = 1; fix(mem + 0x800, 80, 9); assert((caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART) && p.uart_intid == 0);                          /* an interrupt type that is not a GIC interrupt: no number */
    build(&v2); put32(mem + 0x800 + 54, 31); fix(mem + 0x800, 80, 9); assert(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART && p.uart_intid == 0);                    /* an SGI/PPI number is not a serial SPI */
    build(&v2); put32(mem + 0x800 + 54, 1020); fix(mem + 0x800, 80, 9); assert(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART && p.uart_intid == 0);
    build(&v2); put32(mem + 0x804, 56); fix(mem + 0x800, 56, 9); assert((caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART) && p.uart_intid == 0 && p.uart_base == 0x09000000);   /* a short SPCR still gives the address but not the interrupt */
    /* every table's checksum matters */
    build(&v2); mem[0x400 + 9] ^= 1; assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));
    build(&v2); mem[0x800 + 9] ^= 1; assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART));
    build(&v2); mem[0xA00 + 9] ^= 1; assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_TIMER));
    /* a table shorter than its fixed part is ignored even with a good checksum */
    build(&v2); put32(mem + 0x804, 48); fix(mem + 0x800, 48, 9); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART));
    build(&v2); put32(mem + 0xA04, 56); fix(mem + 0xA00, 56, 9); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_TIMER));
    build(&v2); put32(mem + 0x404, 40); fix(mem + 0x400, 40, 9); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));
    /* MADT entries: a zero-length entry ends the walk (no endless loop); an entry running past the table is not read; a GICC entry too short to hold its base is skipped */
    build(&v2); { uint8_t *m = mem + 0x400; uint32_t e = 44 + 80; m[e + 1] = 0; fix(m, (uint32_t)(m[4] | m[5] << 8), 9); } assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));
    build(&v2); { uint8_t *m = mem + 0x400; uint32_t l = (uint32_t)(m[4] | m[5] << 8); uint32_t e = 44 + 80; m[e + 1] = 200; (void)l; fix(m, l, 9); } assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));   /* the GICD entry claims 200 bytes: ignored */
    build(&v2); { uint8_t *m = mem + 0x400; m[44 + 1] = 20; fix(m, (uint32_t)(m[4] | m[5] << 8), 9); } assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));              /* a 20-byte GICC entry (needs 40) swallows the walk's alignment: nothing usable */
}
int main(int argc, char **argv) {
    caldera_platform p;
    cfg v2 = { 2, 1, 0, 1, 0x08000000, 0x08010000, 0, 0, 3, 0x09000000, 1, 1, 30 };
    build(&v2); assert(caldera_acpi_platform(0x100, rd, 0, &p) == (PLAT_GIC | PLAT_UART | PLAT_TIMER) && p.gic_version == 2 && p.gicd_base == 0x08000000 && p.gicc_base == 0x08010000 && p.gicr_base == 0);
    assert(p.uart_kind == PLAT_UART_PL011 && p.uart_base == 0x09000000 && p.timer_intid == 30 && p.uart_intid == 33);
    cfg v3 = { 3, 0, 1, 1, 0x08000000, 0, 0x080A0000, 0xF60000, 0xE, 0x09000000, 1, 1, 30 };
    build(&v3); assert(caldera_acpi_platform(0x100, rd, 0, &p) == 7 && p.gic_version == 3 && p.gicd_base == 0x08000000 && p.gicr_base == 0x080A0000 && p.gicr_size == 0xF60000 && p.gicc_base == 0 && p.uart_kind == PLAT_UART_PL011);
    cfg v0 = v3; v0.version_byte = 0; build(&v0); assert(caldera_acpi_platform(0x100, rd, 0, &p) == 7 && p.gic_version == 3);                              /* unspecified: the redistributor range says v3 */
    v0 = v2; v0.version_byte = 0; build(&v0); assert(caldera_acpi_platform(0x100, rd, 0, &p) == 7 && p.gic_version == 2);                                  /* ... and a CPU interface says v2 */
    cfg v1 = v2; v1.version_byte = 1; build(&v1); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));                                          /* GICv1 and v4 are not supported */
    v1.version_byte = 4; build(&v1); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));
    cfg nod = v2; nod.with_gicd = 0; build(&nod); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));                                           /* no distributor */
    nod = v2; nod.with_gicc = 0; build(&nod); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));                                               /* v2 without a CPU interface */
    nod = v3; nod.with_gicr = 0; build(&nod); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_GIC));                                               /* v3 without redistributors */
    cfg u = v2; u.uart_kind = 0; build(&u); assert(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART && p.uart_kind == PLAT_UART_OTHER);                  /* a 16550 is reported as another kind of port */
    u.uart = 0; build(&u); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_UART));
    u = v2; u.spcr = 0; u.gtdt = 0; build(&u); assert(caldera_acpi_platform(0x100, rd, 0, &p) == PLAT_GIC);
    u = v2; u.gsiv = 3; build(&u); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_TIMER));                                                        /* an SGI number is not a timer interrupt */
    u.gsiv = 1020; build(&u); assert(!(caldera_acpi_platform(0x100, rd, 0, &p) & PLAT_TIMER));
    build(&v2); assert(!caldera_acpi_platform(0x9000, rd, 0, &p) && p.have == 0);
    acpi_cases(); fdt_cases(); smp_cases();
    /* damage anything: never a read outside the buffer (ASan), and a result is only ever one the structures support */
    srand(7); long refused = 0, accepted = 0;
    for (int i = 0; i < 200000; ++i) {
        build(i % 2 ? &v2 : &v3);
        int n = 1 + rand() % 3; while (n--) { uint32_t base = rand() % 5 == 0 ? 0x100 : rand() % 4 == 0 ? 0x200 : rand() % 3 == 0 ? 0x400 : rand() % 2 ? 0x800 : 0xA00; mem[base + rand() % 112] ^= (uint8_t)(1 + rand() % 255); }
        int r = caldera_acpi_platform(0x100, rd, 0, &p);
        if (r == 0) ++refused; else ++accepted;
        if (p.have & PLAT_GIC) assert((p.gic_version == 2 && p.gicc_base) || (p.gic_version == 3 && p.gicr_base));
    }
    assert(refused > 1000 && accepted > 1000);
    printf("acpi platform: GICv2/GICv3, SPCR and GTDT parsed; 200000 damaged table sets handled (%ld refused, %ld still valid)\n", refused, accepted);
    for (int g = 1; g + 10 < argc + 0 && (argc - 1) % 11 == 0; g += 11) {
        FILE *f = fopen(argv[g], "rb"); assert(f); static uint8_t blob[1 << 21]; size_t n = fread(blob, 1, sizeof blob, f); fclose(f);
        unsigned long ver = strtoul(argv[g + 1], 0, 0), timer = strtoul(argv[g + 5], 0, 0); uint64_t gsize = strtoull(argv[g + 6], 0, 0); unsigned long uirq = strtoul(argv[g + 7], 0, 0); uint64_t msib = strtoull(argv[g + 8], 0, 0); unsigned psci = (unsigned)strtoul(argv[g + 9], 0, 0), ncpu = (unsigned)strtoul(argv[g + 10], 0, 0); uint64_t gicd = strtoull(argv[g + 2], 0, 0), second = strtoull(argv[g + 3], 0, 0), uart = strtoull(argv[g + 4], 0, 0);
        int r = caldera_fdt_platform(blob, n, &p);
        assert((r & 7) == 7 && p.gic_version == ver && p.gicd_base == gicd && p.uart_kind == PLAT_UART_PL011 && p.uart_base == uart && p.timer_intid == timer && p.uart_intid == uirq && p.msi_base == msib && ((r & PLAT_MSI) != 0) == (msib != 0) && p.psci == psci && p.ncpu == ncpu && ((r & PLAT_SMP) != 0) == (psci && ncpu));
        for (unsigned i = 0; i < ncpu; ++i) assert(p.cpu_mpidr[i] == i);
        assert(ver == 2 ? p.gicc_base == second && p.gicr_size == 0 : (p.gicr_base == second && p.gicr_size == gsize));
        uint32_t total = (uint32_t)blob[4] << 24 | blob[5] << 16 | blob[6] << 8 | blob[7];
        assert(!caldera_fdt_platform(blob, total - 1, &p) && p.have == 0);
        assert(!caldera_fdt_platform(0, 100, &p) && !caldera_fdt_platform(blob, 10, &p));
        long acc = 0;
        for (int i = 0; i < 20000; ++i) {
            size_t len = total; uint8_t *c = malloc(len); memcpy(c, blob, len);
            for (int k = 0, m = 1 + rand() % 8; k < m; ++k) c[rand() % (i % 2 ? len : 80)] = (uint8_t)rand();
            if (caldera_fdt_platform(c, len, &p)) ++acc;
            free(c);
        }
        for (size_t cut = 0; cut < total; cut += 97) { uint8_t *c = malloc(cut ? cut : 1); memcpy(c, blob, cut); (void)caldera_fdt_platform(c, cut, &p); free(c); }
        printf("fdt platform: GICv%lu at %#llx, UART %#llx, timer interrupt %lu found as dtc reports; truncations and %ld/20000 corruptions handled\n", ver, (unsigned long long)gicd, (unsigned long long)uart, timer, acc);
    }
    return 0;
}
