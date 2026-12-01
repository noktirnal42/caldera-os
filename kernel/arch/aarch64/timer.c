#include "timer.h"

UINT64 caldera_counter_frequency(void) {
    UINT64 frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    return frequency;
}

UINT64 caldera_counter_read(void) {
    UINT64 count;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(count) :: "memory");
    return count;
}

/* Bounded polling only: no timer IRQ or scheduler is installed yet. */
int caldera_counter_test(void) {
    UINT64 frequency = caldera_counter_frequency();
    if (frequency < 100) return 0;
    UINT64 start = caldera_counter_read();
    UINT64 ticks = frequency / 100; /* 10 ms */
    for (UINT64 i = 0; i < 10000000; ++i) {
        if ((caldera_counter_read() - start) >= ticks) return 1;
    }
    return 0;
}

#include "irq.h"
#include "../../lock.h"
#include "platform_kernel.h"
#define TIMER_PPI (caldera_plat()->timer_intid)

static volatile UINT64 irq_ticks;
static volatile int running;
static UINT64 timer_interval;
static caldera_tick_hook tick_hook;
static UINT64 debug_state[8];

UINT64 caldera_timer_debug(unsigned index) { return index < 8 ? debug_state[index] : 0; }
UINT64 caldera_timer_ticks(void) { return irq_ticks; }
UINT64 caldera_timer_unexpected(void) { return caldera_irq_unexpected(); }

/* Before the interrupt is completed: advance the compare value so the level-triggered line drops. */
static void timer_pre(void *ctx) {
    (void)ctx;
    if (!running) return;
    ++irq_ticks;
    UINT64 cval, now = caldera_counter_read();                 /* absolute compare value: no drift from handler latency */
    __asm__ volatile("mrs %0, cntp_cval_el0" : "=r"(cval));
    cval += timer_interval;
    if ((INT64)(now - cval) >= 0) cval = now + timer_interval; /* fell behind: skip, don't burst */
    __asm__ volatile("msr cntp_cval_el0, %0; isb" :: "r"(cval) : "memory");
}

/* After completion: the hook may context switch away. */
static void timer_post(void *ctx) {
    (void)ctx;
    if (running && tick_hook) tick_hook();
}

int caldera_timer_start(UINT32 hz, caldera_tick_hook hook) {
    UINT64 frequency = caldera_counter_frequency();
    if (running || hz < 10 || hz > 1000 || frequency < 1000 || !hook) return 0;
    caldera_irq_flags f = caldera_irq_save();
    timer_interval = frequency / hz;
    irq_ticks = 0;
    tick_hook = hook;
    caldera_irq_init();
    caldera_irq_unregister(TIMER_PPI);
    if (!caldera_irq_register(TIMER_PPI, timer_pre, timer_post, 0)) { caldera_irq_restore(f); return 0; }
    caldera_irq_enable(TIMER_PPI, 0);
    running = 1;
    UINT64 first = caldera_counter_read() + timer_interval;
    __asm__ volatile("msr cntp_cval_el0, %0; msr cntp_ctl_el0, %1; isb" :: "r"(first), "r"(1ULL) : "memory");
    caldera_irq_restore(f);                                    /* the caller decides when IRQs flow */
    return 1;
}

void caldera_timer_stop(void) {
    caldera_irq_flags f = caldera_irq_save();
    __asm__ volatile("mrs %0, cntp_ctl_el0" : "=r"(debug_state[0]));
    debug_state[5] = irq_ticks;
    debug_state[6] = caldera_irq_unexpected();
    debug_state[7] = caldera_irq_spurious();
    __asm__ volatile("msr cntp_ctl_el0, xzr; isb" ::: "memory");
    caldera_irq_disable(TIMER_PPI);
    caldera_irq_unregister(TIMER_PPI);
    running = 0;
    tick_hook = 0;
    caldera_irq_restore(f);
}

static volatile UINT64 diagnostic_ticks;
static void diagnostic_hook(void) { ++diagnostic_ticks; }

int caldera_timer_irq_test(void) {
    UINT64 frequency = caldera_counter_frequency(), start;
    diagnostic_ticks = 0;
    if (!caldera_timer_start(100, diagnostic_hook)) return 0;
    start = caldera_counter_read();
    __asm__ volatile("msr daifclr, #2" ::: "memory");
    while (diagnostic_ticks < 10 && caldera_counter_read() - start < frequency) { }
    __asm__ volatile("msr daifset, #2" ::: "memory");
    int ok = diagnostic_ticks >= 10;
    caldera_timer_stop();
    return ok;
}
