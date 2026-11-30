#ifndef CALDERA_ARM64_LOCK_STRESS_H
#define CALDERA_ARM64_LOCK_STRESS_H
#include "heap.h"
typedef struct { UINT64 ops, preemptions, ticks, heap_pages, sent, received, errors; } caldera_stress_report;
/* Three tasks that never yield hammer the heap, the page allocator and one shared channel while the 1 kHz
 * tick preempts them, then a fourth stops them. Verifies data integrity, accounting and lock balance.
 * Returns 1 on success. */
int caldera_lock_stress_test(caldera_pmm *pmm, caldera_stress_report *report);
/* A task that yields or sleeps while holding a lock must be caught (the fault handler is swapped for a recorder). */
int caldera_lock_yield_test(void);
#endif
