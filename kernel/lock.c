#include "lock.h"

#ifdef CALDERA_KERNEL
#ifndef __aarch64__
#error "kernel locks are implemented for AArch64 only"
#endif
caldera_irq_flags caldera_irq_save(void) {
    UINT64 daif;
    __asm__ volatile("mrs %0, daif\n\tmsr daifset, #2" : "=r"(daif) :: "memory");
    return daif;
}
void caldera_irq_restore(caldera_irq_flags flags) { __asm__ volatile("msr daif, %0" :: "r"(flags) : "memory"); }
int caldera_irqs_masked(void) {
    UINT64 daif;
    __asm__ volatile("mrs %0, daif" : "=r"(daif));
    return (int)((daif >> 7) & 1);
}
static void halt_forever(void) { for (;;) __asm__ volatile("wfi"); }
#else
/* Hosted tests: a simulated mask so the same code paths run. */
static UINT64 sim_daif;
caldera_irq_flags caldera_irq_save(void) { UINT64 old = sim_daif; sim_daif |= 0x80; return old; }
void caldera_irq_restore(caldera_irq_flags flags) { sim_daif = flags; }
int caldera_irqs_masked(void) { return (int)((sim_daif >> 7) & 1); }
void caldera_irq_sim_set(int masked) { sim_daif = masked ? 0x80 : 0; }
static void halt_forever(void) { __builtin_trap(); }
#endif

static caldera_lock_fault_fn fault_handler;
static volatile UINT64 faults;
static volatile UINT32 held_count;

void caldera_lock_set_fault_handler(caldera_lock_fault_fn handler) { fault_handler = handler; }
caldera_lock_fault_fn caldera_lock_get_fault_handler(void) { return fault_handler; }
UINT64 caldera_lock_faults(void) { return faults; }
UINT32 caldera_locks_held(void) { return held_count; }

void caldera_lock_fault(const char *what) {
    ++faults;
    if (fault_handler) fault_handler(what);
    else halt_forever();
}

void caldera_lock_init(caldera_lock *lock) { if (lock) lock->held = 0; }

/* CALDERA_UNSAFE_NO_LOCKS turns every lock into a no-op. It exists only so the preemption stress test can
 * be shown to fail without locking; never define it in a real build. */
caldera_irq_flags caldera_lock_acquire(caldera_lock *lock) {
#ifdef CALDERA_UNSAFE_NO_LOCKS
    (void)lock;
    return 0;
#else
    caldera_irq_flags flags = caldera_irq_save();
    if (!lock) { caldera_lock_fault("acquire of a null lock"); return flags; }
    if (lock->held) { caldera_lock_fault("recursive acquire or acquire of a held lock"); return flags; }
    lock->held = 1;
    ++held_count;
    return flags;
#endif
}

void caldera_lock_release(caldera_lock *lock, caldera_irq_flags flags) {
#ifdef CALDERA_UNSAFE_NO_LOCKS
    (void)lock; (void)flags;
#else
    if (!lock) { caldera_lock_fault("release of a null lock"); return; }
    if (!lock->held) { caldera_lock_fault("release of a lock that is not held"); caldera_irq_restore(flags); return; }
    if (!caldera_irqs_masked()) caldera_lock_fault("interrupts were enabled inside a critical section");
    lock->held = 0;
    --held_count;
    caldera_irq_restore(flags);
#endif
}
