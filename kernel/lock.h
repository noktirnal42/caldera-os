#ifndef CALDERA_KERNEL_LOCK_H
#define CALDERA_KERNEL_LOCK_H
#include "../bootloader/uefi.h"

/* Critical sections for a single CPU with a preemptive scheduler.
 *
 * A task can only be switched out by an interrupt, so masking IRQs makes a section atomic against other
 * tasks and against interrupt handlers. acquire() masks IRQs and returns the caller's previous mask;
 * release() restores it, so sections nest and callers that already run masked (IRQ handlers, the
 * scheduler) stay masked. The lock word exists to catch bugs, not to wait: on one CPU a lock that is
 * already held can only mean recursion, so misuse stops the kernel (or calls the installed fault
 * handler) instead of spinning or corrupting memory:
 *   - recursive acquire, or acquire of a lock that is held (for example from an IRQ handler);
 *   - release of a lock that is not held, or with IRQs unmasked inside the section;
 *   - yielding or sleeping while any lock is held (checked by the scheduler through locks_held()).
 * Keep sections short: interrupt latency grows with them. Lock order: heap, then physical page
 * allocator. Nothing may call upward (the page allocator never calls the heap).
 *
 * SMP would need a real spinlock behind the same API (ticket or test-and-set with acquire/release
 * ordering) while keeping the IRQ masking. Not implemented. */
typedef struct { volatile UINT32 held; } caldera_lock;
typedef UINT64 caldera_irq_flags;

caldera_irq_flags caldera_irq_save(void);          /* mask IRQs, return the previous mask */
void caldera_irq_restore(caldera_irq_flags flags);
int caldera_irqs_masked(void);

void caldera_lock_init(caldera_lock *lock);
caldera_irq_flags caldera_lock_acquire(caldera_lock *lock);
void caldera_lock_release(caldera_lock *lock, caldera_irq_flags flags);
UINT32 caldera_locks_held(void);                   /* locks held right now (0 when it is safe to yield) */

typedef void (*caldera_lock_fault_fn)(const char *what);
/* Install a handler for lock misuse; it should not return. If it does (tests only) the faulting acquire
 * does not take the lock and the caller carries on WITHOUT mutual exclusion, so a returning handler is
 * for observing a violation, never for recovering from one. The default handler halts the kernel (a trap
 * on the host). Pass 0 to restore the default. */
void caldera_lock_set_fault_handler(caldera_lock_fault_fn handler);
caldera_lock_fault_fn caldera_lock_get_fault_handler(void);
void caldera_lock_fault(const char *what);         /* report a violation detected elsewhere (the scheduler) */
UINT64 caldera_lock_faults(void);

#ifndef CALDERA_KERNEL
void caldera_irq_sim_set(int masked);              /* host tests only: simulated IRQ mask */
#endif
#endif
