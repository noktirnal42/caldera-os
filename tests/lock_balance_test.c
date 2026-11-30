#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/heap.h"
#include "../kernel/ipc.h"

/* After every call, successful or not, no lock may be held and the caller's interrupt mask must be back
 * exactly as it was: an early return that skips a release would hang or corrupt the kernel. */
static int faults;
static void on_fault(const char *what) { (void)what; ++faults; }
static void balanced(int masked_before) {
    assert(caldera_locks_held() == 0);
    assert(caldera_irqs_masked() == masked_before);
    assert(faults == 0);
}

static void run(int masked) {
    enum { PAGES = 128 };
    char *mem = aligned_alloc(4096, PAGES * 4096);
    assert(mem);
    UINT64 base = (UINT64)(UINTN)mem;
    caldera_pmm pmm;
    caldera_heap heap;
    caldera_channel ch;
    caldera_message m = {1, 2, 3}, r;
    caldera_irq_sim_set(masked);
    faults = 0;

    /* page allocator: success, exhaustion, every kind of bad free */
    assert(caldera_pmm_init(&pmm, base, base + PAGES * 4096)); balanced(masked);
    UINT64 a = caldera_pmm_alloc(&pmm); balanced(masked);
    UINT64 run3 = caldera_pmm_alloc_contiguous(&pmm, 3); balanced(masked);
    assert(a && run3);
    assert(caldera_pmm_alloc_contiguous(&pmm, 0) == 0); balanced(masked);
    assert(caldera_pmm_alloc_contiguous(&pmm, 100000) == 0); balanced(masked);   /* too big: fails under the lock */
    assert(caldera_pmm_alloc_contiguous(0, 1) == 0); balanced(masked);
    assert(!caldera_pmm_free(&pmm, a + 1)); balanced(masked);                    /* unaligned */
    assert(!caldera_pmm_free(&pmm, base)); balanced(masked);                     /* metadata */
    assert(!caldera_pmm_free(&pmm, base + 4096 * 1000)); balanced(masked);       /* out of range */
    assert(!caldera_pmm_free_range(&pmm, a, 0)); balanced(masked);
    assert(!caldera_pmm_free_range(&pmm, a, ~0ULL)); balanced(masked);
    assert(caldera_pmm_free_range(&pmm, run3, 3)); balanced(masked);
    assert(!caldera_pmm_free_range(&pmm, run3, 3)); balanced(masked);            /* double free */
    assert(caldera_pmm_free_count(&pmm) > 0); balanced(masked);
    assert(caldera_pmm_free(&pmm, a)); balanced(masked);

    /* heap: every success and failure path */
    assert(caldera_heap_init(&heap, &pmm, 2, 20)); balanced(masked);
    void *p = caldera_heap_alloc(&heap, 100); balanced(masked);
    assert(p);
    assert(caldera_heap_alloc(&heap, 0) == 0); balanced(masked);
    assert(caldera_heap_alloc(&heap, CALDERA_HEAP_MAX_ALLOC + 1) == 0); balanced(masked);
    assert(caldera_heap_alloc_aligned(&heap, 8, 24) == 0); balanced(masked);
    assert(caldera_heap_alloc_aligned(&heap, 8, 256)); balanced(masked);
    assert(caldera_heap_alloc(&heap, 100000) == 0); balanced(masked);             /* over the page cap: growth fails under both locks */
    assert(caldera_heap_alloc(&heap, 20000)); balanced(masked);                  /* growth succeeds, nested pmm lock */
    void *z = caldera_heap_calloc(&heap, 4, 8); balanced(masked);
    assert(z && caldera_heap_calloc(&heap, ~0ULL, 8) == 0); balanced(masked);
    assert(!caldera_heap_free(&heap, 0) && !caldera_heap_free(&heap, (char *)p + 1)); balanced(masked);
    assert(!caldera_heap_free(&heap, (char *)p + 16)); balanced(masked);         /* looks valid, fails header checks under lock */
    assert(caldera_heap_free(&heap, p)); balanced(masked);
    assert(!caldera_heap_free(&heap, p)); balanced(masked);                      /* double free */
    assert(caldera_heap_verify(&heap)); balanced(masked);
    assert(caldera_heap_largest_free(&heap) > 0); balanced(masked);
    assert(!caldera_heap_verify(0) && caldera_heap_largest_free(0) == 0); balanced(masked);

    /* channels */
    caldera_channel_init(&ch); balanced(masked);
    assert(caldera_channel_receive(&ch, &r) == 0); balanced(masked);
    assert(caldera_channel_send(0, &m) == -1 && caldera_channel_send(&ch, 0) == -1 && caldera_channel_receive(0, &r) == -1); balanced(masked);
    for (int i = 0; i < 8; ++i) { assert(caldera_channel_send(&ch, &m) == 1); balanced(masked); }
    assert(caldera_channel_send(&ch, &m) == 0); balanced(masked);                /* full */
    for (int i = 0; i < 8; ++i) { assert(caldera_channel_receive(&ch, &r) == 1 && r.request == 3); balanced(masked); }
    ch.head = 99;                                                                /* corrupt state is reported, lock still released */
    assert(caldera_channel_send(&ch, &m) == -1 && caldera_channel_receive(&ch, &r) == -1); balanced(masked);

    /* re-entry while a lock is held (an interrupt handler, or a bug) stops instead of corrupting */
    caldera_irq_flags f = caldera_lock_acquire(&heap.lock);
    (void)caldera_heap_alloc(&heap, 16);                                         /* a returning handler lets it proceed unprotected */
    assert(faults == 1);
    caldera_lock_release(&heap.lock, f);
    faults = 0;
    f = caldera_lock_acquire(&pmm.lock);
    (void)caldera_pmm_alloc(&pmm);
    assert(faults == 1);
    caldera_lock_release(&pmm.lock, f);
    faults = 0;
    assert(caldera_heap_verify(&heap)); balanced(masked);
    free(mem);
}

int main(void) {
    caldera_lock_set_fault_handler(on_fault);
    run(0);   /* task context: IRQs enabled before and after */
    run(1);   /* IRQ or scheduler context: IRQs stay masked */
    puts("Kernel lock balance tests passed");
    return 0;
}
