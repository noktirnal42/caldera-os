#include "irq.h"
#include "../../lock.h"

#define GICD ((volatile UINT32 *)0x08000000ULL)
#define GICC ((volatile UINT32 *)0x08010000ULL)
#define UNEXPECTED_LIMIT 10000

typedef struct { caldera_irq_fn pre, post; void *ctx; volatile UINT64 count; } entry;
static entry table[CALDERA_IRQ_MAX];
static volatile UINT64 unexpected, spurious;
static int initialised;

static volatile UINT8 *gicd8(UINT32 off) { return (volatile UINT8 *)(UINTN)(0x08000000ULL + off); }

void caldera_irq_init(void) {
    if (initialised) return;
    caldera_irq_flags f = caldera_irq_save();
    GICC[0] = 0;
    GICD[0] = 0;
    UINT32 lines = ((GICD[0x004 / 4] & 31U) + 1) * 32;            /* ITLinesNumber */
    if (lines > CALDERA_IRQ_MAX) lines = CALDERA_IRQ_MAX;
    for (UINT32 i = 0; i < lines / 32; ++i) {
        GICD[(0x180 / 4) + i] = 0xffffffffU;                      /* disable everything firmware left enabled */
        GICD[(0x280 / 4) + i] = 0xffffffffU;                      /* and drop anything pending */
        GICD[(0x080 / 4) + i] = 0xffffffffU;                      /* group 1: the group that the acknowledge path below handles */
    }
    for (UINT32 i = 32; i < lines; ++i) { *gicd8(0x400 + i) = 0x80; *gicd8(0x800 + i) = 0x01; } /* priority, target CPU 0 */
    GICD[0x41c / 4] = 0x80808080U;                                /* PPIs 28-31 */
    GICC[0x004 / 4] = 0xff;                                       /* priority mask: allow everything */
    GICC[0x000 / 4] = 7;                                          /* both groups, acknowledge through IAR */
    GICD[0x000 / 4] = 3;
    __asm__ volatile("dsb sy; isb" ::: "memory");
    initialised = 1;
    caldera_irq_restore(f);
}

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
    caldera_irq_flags f = caldera_irq_save();
    if (id >= 32) {
        UINT32 reg = (0xC00 / 4) + id / 16, shift = (id % 16) * 2;     /* ICFGR: bit 1 of the pair = edge */
        UINT32 v = GICD[reg] & ~(3U << shift);
        GICD[reg] = v | ((edge ? 2U : 0U) << shift);
        *gicd8(0x400 + id) = 0x80;
        *gicd8(0x800 + id) = 0x01;
    }
    GICD[(0x280 / 4) + id / 32] = 1U << (id % 32);                      /* clear a stale pending bit */
    GICD[(0x100 / 4) + id / 32] = 1U << (id % 32);
    __asm__ volatile("dsb sy; isb" ::: "memory");
    caldera_irq_restore(f);
    return 1;
}

void caldera_irq_disable(UINT32 id) {
    if (id < 16 || id >= CALDERA_IRQ_MAX) return;
    GICD[(0x180 / 4) + id / 32] = 1U << (id % 32);
    __asm__ volatile("dsb sy" ::: "memory");
}

UINT64 caldera_irq_count(UINT32 id) { return id < CALDERA_IRQ_MAX ? table[id].count : 0; }
UINT64 caldera_irq_unexpected(void) { return unexpected; }
UINT64 caldera_irq_spurious(void) { return spurious; }

void caldera_irq_dispatch(void) {
    UINT32 ack = GICC[0x0c / 4];
    UINT32 id = ack & 0x3ff;
    int group1 = 0;
    if (id == 1022) { /* a group 1 interrupt seen through the group 0 register: use the aliased registers */
        ack = GICC[0x20 / 4];
        id = ack & 0x3ff;
        group1 = 1;
    }
    if (id >= 1020) { ++spurious; return; } /* spurious: no end-of-interrupt */
    entry *e = id < CALDERA_IRQ_MAX ? &table[id] : 0;
    if (e && (e->pre || e->post)) {
        ++e->count;
        if (e->pre) e->pre(e->ctx);
    } else if (++unexpected >= UNEXPECTED_LIMIT) {
        GICC[0] = 0; GICD[0] = 0; /* a stuck source must not starve the kernel: shut the controller */
    }
    __asm__ volatile("dsb sy" ::: "memory");
    GICC[(group1 ? 0x24 : 0x10) / 4] = ack;
    __asm__ volatile("dsb sy" ::: "memory");
    if (e && e->post) e->post(e->ctx); /* last: may switch to another task */
}
