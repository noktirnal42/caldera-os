#include "irq.h"
#include "platform_kernel.h"
#include "../../lock.h"

#define UNEXPECTED_LIMIT 10000
/* The interrupt controller is whatever the platform description says (kernel/arch/aarch64/platform_kernel.h; QEMU virt's GICv2 by default): GICv2 with its memory-mapped CPU interface, or GICv3 with
 * affinity routing, one redistributor for the boot CPU and the system-register CPU interface (ICC_*). One CPU either way. Interrupt ids: 0-15 SGIs, 16-31 PPIs, 32+ SPIs. */
typedef struct { caldera_irq_fn pre, post; void *ctx; volatile UINT64 count; } entry;
static entry table[CALDERA_IRQ_MAX];
static volatile UINT64 unexpected, spurious;
static int initialised;
static int v3;                                                    /* 1 once caldera_irq_init has set up a GICv3 */
static UINT64 gicd_base, gicc_base, rd_base;                      /* rd_base: the boot CPU's redistributor frame (RD_base); its SGI frame is 0x10000 above */

#define GICD(off) ((volatile UINT32 *)(UINTN)(gicd_base + (off)))
#define GICC(off) ((volatile UINT32 *)(UINTN)(gicc_base + (off)))
#define RDREG(off) ((volatile UINT32 *)(UINTN)(rd_base + (off)))
#define SGIREG(off) ((volatile UINT32 *)(UINTN)(rd_base + 0x10000 + (off)))
static volatile UINT8 *gicd8(UINT32 off) { return (volatile UINT8 *)(UINTN)(gicd_base + off); }
static volatile UINT8 *sgi8(UINT32 off) { return (volatile UINT8 *)(UINTN)(rd_base + 0x10000 + off); }

static UINT64 icc_read(int which) {
    UINT64 v = 0;
    switch (which) {
    case 0: __asm__ volatile("mrs %0, s3_0_c12_c12_5" : "=r"(v)); break;      /* ICC_SRE_EL1 */
    case 1: __asm__ volatile("mrs %0, s3_0_c12_c12_0" : "=r"(v)); break;      /* ICC_IAR1_EL1 */
    case 2: __asm__ volatile("mrs %0, s3_0_c12_c12_4" : "=r"(v)); break;      /* ICC_CTLR_EL1 */
    }
    return v;
}
static void icc_write(int which, UINT64 v) {
    switch (which) {
    case 0: __asm__ volatile("msr s3_0_c12_c12_5, %0" :: "r"(v)); break;      /* ICC_SRE_EL1 */
    case 1: __asm__ volatile("msr s3_0_c12_c12_1, %0" :: "r"(v)); break;      /* ICC_EOIR1_EL1 */
    case 2: __asm__ volatile("msr s3_0_c12_c12_4, %0" :: "r"(v)); break;      /* ICC_CTLR_EL1 */
    case 3: __asm__ volatile("msr s3_0_c4_c6_0, %0" :: "r"(v)); break;        /* ICC_PMR_EL1 */
    case 4: __asm__ volatile("msr s3_0_c12_c12_3, %0" :: "r"(v)); break;      /* ICC_BPR1_EL1 */
    case 5: __asm__ volatile("msr s3_0_c12_c12_7, %0" :: "r"(v)); break;      /* ICC_IGRPEN1_EL1 */
    }
}
static UINT64 boot_affinity(void) { UINT64 m; __asm__ volatile("mrs %0, mpidr_el1" : "=r"(m)); return (m & 0xFFFFFFULL) | ((m >> 32) & 0xFFULL) << 32; }   /* Aff3:Aff2:Aff1:Aff0 as GICR_TYPER[63:32] / GICD_IROUTER lay them out */

static void v2_init(void) {
    *GICC(0) = 0;
    *GICD(0) = 0;
    UINT32 lines = ((*GICD(0x004) & 31U) + 1) * 32;               /* ITLinesNumber */
    if (lines > CALDERA_IRQ_MAX) lines = CALDERA_IRQ_MAX;
    for (UINT32 i = 0; i < lines / 32; ++i) {
        GICD(0x180)[i] = 0xffffffffU;                             /* disable everything firmware left enabled */
        GICD(0x280)[i] = 0xffffffffU;                             /* and drop anything pending */
        GICD(0x080)[i] = 0xffffffffU;                             /* group 1: the group that the acknowledge path below handles */
    }
    for (UINT32 i = 32; i < lines; ++i) { *gicd8(0x400 + i) = 0x80; *gicd8(0x800 + i) = 0x01; } /* priority, target CPU 0 */
    *GICD(0x41c) = 0x80808080U;                                   /* PPIs 28-31 */
    *GICC(0x004) = 0xff;                                          /* priority mask: allow everything */
    *GICC(0x000) = 7;                                             /* both groups, acknowledge through IAR */
    *GICD(0x000) = 3;
}
static int v3_wait_rwp(void) { for (UINT32 i = 0; i < 1000000; ++i) if (!(*GICD(0) & 0x80000000U)) return 1; return 0; }
static int v3_init(const caldera_plat_cfg *c) {
    UINT64 aff = boot_affinity(), want = ((aff >> 32) & 0xFF) << 24 | (aff & 0xFFFFFF);               /* GICR_TYPER's affinity value: Aff3<<24 | Aff2<<16 | Aff1<<8 | Aff0 */
    UINT64 limit = c->gicr_size < 0x100000 ? c->gicr_size : 0x100000;                                   /* the mapped part of the redistributor range (the boot CPU must be among the first frames) */
    rd_base = 0;
    for (UINT64 a = c->gicr; a + 0x20000 <= c->gicr + limit; ) {
        UINT64 typer = *(volatile UINT64 *)(UINTN)(a + 0x08);
        if ((typer >> 32) == want) { rd_base = a; break; }
        if (typer & 0x10) break;                                                                         /* Last */
        a += (typer & 2) ? 0x40000 : 0x20000;                                                            /* VLPIS frames make a redistributor four frames long */
    }
    if (!rd_base) return 0;
    *GICD(0) = 0; if (!v3_wait_rwp()) return 0;
    UINT32 lines = ((*GICD(0x004) & 31U) + 1) * 32;
    if (lines > CALDERA_IRQ_MAX) lines = CALDERA_IRQ_MAX;
    for (UINT32 i = 1; i < lines / 32; ++i) { GICD(0x180)[i] = 0xffffffffU; GICD(0x280)[i] = 0xffffffffU; GICD(0x080)[i] = 0xffffffffU; }   /* SPIs: disabled, not pending, group 1 */
    for (UINT32 i = 32; i < lines; ++i) { *gicd8(0x400 + i) = 0x80; *(volatile UINT64 *)(UINTN)(gicd_base + 0x6000 + 8ULL * i) = boot_affinity(); }   /* priority, routed to the boot CPU */
    *GICD(0) = 0x13;                                                                                     /* affinity routing + group 1 (+ group 0 when security is off) */
    if (!v3_wait_rwp()) return 0;
    UINT32 waker = *RDREG(0x14); *RDREG(0x14) = waker & ~2U;                                              /* wake the redistributor */
    UINT32 i; for (i = 0; i < 1000000 && (*RDREG(0x14) & 4U); ++i) { }
    if (i == 1000000) return 0;
    *SGIREG(0x180) = 0xffffffffU; *SGIREG(0x280) = 0xffffffffU; *SGIREG(0x080) = 0xffffffffU;            /* SGIs and PPIs: disabled, not pending, group 1 */
    for (UINT32 k = 0; k < 32; ++k) *sgi8(0x400 + k) = 0x80;
    icc_write(0, icc_read(0) | 1);                                                                        /* system register interface on */
    __asm__ volatile("isb" ::: "memory");
    icc_write(2, icc_read(2) & ~2ULL);                                                                    /* EOImode 0: one write both drops priority and deactivates */
    icc_write(3, 0xff); icc_write(4, 0); icc_write(5, 1);
    return 1;
}

void caldera_irq_init(void) {
    if (initialised) return;
    caldera_irq_flags f = caldera_irq_save();
    const caldera_plat_cfg *c = caldera_plat();
    gicd_base = c->gicd; gicc_base = c->gicc; v3 = 0;
    if (c->gic_version == 3) v3 = v3_init(c);
    else v2_init();
    __asm__ volatile("dsb sy; isb" ::: "memory");
    initialised = 1;
    caldera_irq_restore(f);
}
int caldera_irq_gic_version(void) { return initialised ? (v3 ? 3 : 2) : 0; }

int caldera_irq_register(UINT32 id, caldera_irq_fn pre, caldera_irq_fn post, void *ctx) {
    if (id < 16 || id >= CALDERA_IRQ_MAX || (!pre && !post)) return 0;
    caldera_irq_flags f = caldera_irq_save();
    int ok = !table[id].pre && !table[id].post;
    if (ok) { table[id].ctx = ctx; table[id].count = 0; table[id].post = post; table[id].pre = pre; }
    caldera_irq_restore(f);
    return ok;
}

void caldera_irq_unregister(UINT32 id) {
    if (id >= CALDERA_IRQ_MAX) return;
    caldera_irq_flags f = caldera_irq_save();
    table[id].pre = table[id].post = 0;
    table[id].ctx = 0;
    caldera_irq_restore(f);
}

int caldera_irq_enable(UINT32 id, int edge) {
    if (id < 16 || id >= CALDERA_IRQ_MAX) return 0;
    caldera_irq_init();
    if (v3 != (caldera_plat()->gic_version == 3)) return 0;                          /* the controller could not be brought up */
    caldera_irq_flags f = caldera_irq_save();
    if (id >= 32) {
        UINT32 reg = (0xC00 / 4) + id / 16, shift = (id % 16) * 2;     /* ICFGR: bit 1 of the pair = edge */
        UINT32 v = GICD(0)[reg] & ~(3U << shift);
        GICD(0)[reg] = v | ((edge ? 2U : 0U) << shift);
        *gicd8(0x400 + id) = 0x80;
        if (v3) *(volatile UINT64 *)(UINTN)(gicd_base + 0x6000 + 8ULL * id) = boot_affinity(); else *gicd8(0x800 + id) = 0x01;
        GICD(0)[(0x280 / 4) + id / 32] = 1U << (id % 32);                  /* clear a stale pending bit */
        GICD(0)[(0x100 / 4) + id / 32] = 1U << (id % 32);
    } else if (v3) {                                                       /* SGIs and PPIs live in the redistributor's SGI frame */
        *sgi8(0x400 + id) = 0x80;
        *SGIREG(0x280) = 1U << id; *SGIREG(0x100) = 1U << id;
    } else {
        GICD(0)[(0x280 / 4) + id / 32] = 1U << (id % 32);
        GICD(0)[(0x100 / 4) + id / 32] = 1U << (id % 32);
    }
    __asm__ volatile("dsb sy; isb" ::: "memory");
    caldera_irq_restore(f);
    return 1;
}

void caldera_irq_disable(UINT32 id) {
    if (id < 16 || id >= CALDERA_IRQ_MAX) return;
    if (v3 && id < 32) *SGIREG(0x180) = 1U << id; else GICD(0)[(0x180 / 4) + id / 32] = 1U << (id % 32);
    __asm__ volatile("dsb sy" ::: "memory");
}

UINT64 caldera_irq_count(UINT32 id) { return id < CALDERA_IRQ_MAX ? table[id].count : 0; }
UINT64 caldera_irq_unexpected(void) { return unexpected; }
UINT64 caldera_irq_spurious(void) { return spurious; }

void caldera_irq_dispatch(void) {
    UINT32 ack, id; int group1 = 0;
    if (v3) { ack = (UINT32)icc_read(1); id = ack & 0xffffff; }                    /* ICC_IAR1_EL1: the interrupt id in the low 24 bits */
    else {
        ack = *GICC(0x0c); id = ack & 0x3ff;
        if (id == 1022) { /* a group 1 interrupt seen through the group 0 register: use the aliased registers */
            ack = *GICC(0x20); id = ack & 0x3ff; group1 = 1;
        }
    }
    if (id >= 1020) { ++spurious; return; } /* spurious: no end-of-interrupt */
    entry *e = id < CALDERA_IRQ_MAX ? &table[id] : 0;
    if (e && (e->pre || e->post)) {
        ++e->count;
        if (e->pre) e->pre(e->ctx);
    } else if (++unexpected >= UNEXPECTED_LIMIT) {
        if (v3) { icc_write(5, 0); *GICD(0) = 0; } else { *GICC(0) = 0; *GICD(0) = 0; } /* a stuck source must not starve the kernel: shut the controller */
    }
    __asm__ volatile("dsb sy" ::: "memory");
    if (v3) icc_write(1, ack); else *GICC((group1 ? 0x24 : 0x10)) = ack;
    __asm__ volatile("dsb sy; isb" ::: "memory");
    if (e && e->post) e->post(e->ctx); /* last: may switch to another task */
}
