#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/lock.h"

static int fault_count;
static const char *last_fault;
static void record(const char *what) { ++fault_count; last_fault = what; }

int main(void) {
    caldera_lock a, b;
    caldera_lock_init(&a); caldera_lock_init(&b);
    caldera_lock_set_fault_handler(record);

    /* IRQs on before: masked inside, on again after */
    caldera_irq_sim_set(0);
    caldera_irq_flags f = caldera_lock_acquire(&a);
    assert(caldera_irqs_masked() && caldera_locks_held() == 1);
    caldera_lock_release(&a, f);
    assert(!caldera_irqs_masked() && caldera_locks_held() == 0 && fault_count == 0);

    /* already masked (an IRQ handler or the scheduler): must stay masked afterwards */
    caldera_irq_sim_set(1);
    f = caldera_lock_acquire(&a);
    caldera_lock_release(&a, f);
    assert(caldera_irqs_masked() && fault_count == 0);

    /* nesting two different locks restores in order */
    caldera_irq_sim_set(0);
    caldera_irq_flags fa = caldera_lock_acquire(&a), fb = caldera_lock_acquire(&b);
    assert(caldera_locks_held() == 2 && caldera_irqs_masked());
    caldera_lock_release(&b, fb);
    assert(caldera_irqs_masked() && caldera_locks_held() == 1);   /* still inside the outer section */
    caldera_lock_release(&a, fa);
    assert(!caldera_irqs_masked() && caldera_locks_held() == 0 && fault_count == 0);

    /* recursion is a fault, and the abandoned acquire changes nothing */
    fa = caldera_lock_acquire(&a);
    (void)caldera_lock_acquire(&a);
    assert(fault_count == 1 && strstr(last_fault, "recursive") && caldera_locks_held() == 1 && caldera_lock_faults() == 1);
    caldera_lock_release(&a, fa);
    assert(caldera_locks_held() == 0);

    /* releasing an unheld lock, a null lock, or unmasking inside the section are faults */
    caldera_lock_release(&a, 0);
    assert(fault_count == 2 && strstr(last_fault, "not held"));
    caldera_lock_release(0, 0);
    assert(fault_count == 3);
    (void)caldera_lock_acquire(0);
    assert(fault_count == 4);
    caldera_irq_sim_set(0);
    fa = caldera_lock_acquire(&a);
    caldera_irq_sim_set(0);                                       /* buggy code re-enables IRQs mid-section */
    caldera_lock_release(&a, fa);
    assert(fault_count == 5 && strstr(last_fault, "enabled") && caldera_locks_held() == 0);

    caldera_lock_fault("scheduler check");                        /* faults raised from elsewhere count too */
    assert(fault_count == 6 && caldera_lock_faults() == 6);
    caldera_lock_init(0);
    puts("Kernel lock tests passed");
    return 0;
}
