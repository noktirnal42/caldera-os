#include <assert.h>
#include <stdio.h>
#include "../kernel/arch/aarch64/sched_policy.h"

int main(void) {
    caldera_sched_slot s[4] = {{TASK_UNUSED, 0, 0, 0, 0}, {TASK_RUNNABLE, 0, 0, 0, 0}, {TASK_FINISHED, 0, 0, 0, 0}, {TASK_RUNNABLE, 0, 0, 0, 0}};
    assert(caldera_sched_pick(0, 4, 0) == -1 && caldera_sched_pick(s, 0, 0) == -1);
    assert(caldera_sched_pick(s, 4, 0) == 1 && caldera_sched_pick(s, 4, 1) == 1);
    assert(caldera_sched_pick(s, 4, 2) == 3 && caldera_sched_pick(s, 4, 3) == 3);
    assert(caldera_sched_pick(s, 4, 4) == 1 && caldera_sched_pick(s, 4, 99) == 3);  /* cursor wraps */
    s[1].state = TASK_RUNNING;
    assert(caldera_sched_pick(s, 4, 0) == 3);                                         /* running is not pickable */
    s[3].state = TASK_SLEEPING;
    assert(caldera_sched_pick(s, 4, 0) == -1);

    /* wake: only sleepers whose time has come, and only once */
    s[3].wake_tick = 100;
    s[0].state = TASK_SLEEPING; s[0].wake_tick = 105;
    assert(caldera_sched_sleeping(s, 4) == 2);
    assert(caldera_sched_wake_due(s, 4, 99) == 0 && s[3].state == TASK_SLEEPING);
    assert(caldera_sched_wake_due(s, 4, 100) == 1 && s[3].state == TASK_RUNNABLE && s[0].state == TASK_SLEEPING);
    assert(caldera_sched_wake_due(s, 4, 100) == 0);
    assert(caldera_sched_wake_due(s, 4, 1000) == 1 && s[0].state == TASK_RUNNABLE);
    assert(caldera_sched_wake_due(s, 4, 1000) == 0 && caldera_sched_wake_due(0, 4, 1) == 0);
    s[2].state = TASK_SLEEPING; s[2].wake_tick = ~0ULL - 1;                           /* tick counter wrap */
    assert(caldera_sched_wake_due(s, 4, ~0ULL - 5) == 0);
    assert(caldera_sched_wake_due(s, 4, 3) == 1 && s[2].state == TASK_RUNNABLE);

    s[0].state = TASK_RUNNABLE; s[1].state = TASK_RUNNING; s[2].state = TASK_FINISHED; s[3].state = TASK_RUNNABLE;
    assert(caldera_sched_runnable_others(s, 4, 1) == 2 && caldera_sched_runnable_others(s, 4, 0) == 1);
    assert(caldera_sched_runnable_others(s, 4, 4) == 2 && caldera_sched_runnable_others(0, 4, 0) == 0);

    assert(!caldera_sched_should_preempt(0, 1, 1) && caldera_sched_should_preempt(1, 1, 1));
    assert(caldera_sched_should_preempt(5, 2, 3));
    assert(!caldera_sched_should_preempt(5, 2, 0));                                   /* nobody to switch to */
    assert(!caldera_sched_should_preempt(5, 0, 3));                                   /* slice 0 disables preemption */
    /* blocked tasks: only their key wakes them, and they are never picked or woken by time */
    int k1, k2;
    caldera_sched_slot b[4] = {{TASK_BLOCKED, 0, &k1, 0, 0}, {TASK_BLOCKED, 0, &k2, 0, 0}, {TASK_BLOCKED, 0, &k1, 0, 0}, {TASK_RUNNING, 0, 0, 0, 0}};
    assert(caldera_sched_blocked(b, 4) == 3 && caldera_sched_blocked(0, 4) == 0);
    assert(caldera_sched_pick(b, 4, 0) == -1);
    assert(caldera_sched_wake_due(b, 4, ~0ULL >> 1) == 0 && caldera_sched_blocked(b, 4) == 3);
    assert(caldera_sched_wake_waiters(b, 4, 0) == 0 && caldera_sched_wake_waiters(0, 4, &k1) == 0);
    assert(caldera_sched_wake_waiters(b, 4, &k1) == 2 && b[0].state == TASK_RUNNABLE && b[2].state == TASK_RUNNABLE);
    assert(b[1].state == TASK_BLOCKED && b[1].wait_key == &k2 && b[0].wait_key == 0);
    assert(caldera_sched_wake_waiters(b, 4, &k1) == 0);                               /* nothing left on k1 */
    assert(caldera_sched_wake_waiters(b, 4, &k2) == 1 && caldera_sched_blocked(b, 4) == 0);
    /* blocked with a deadline: woken by its key (no timeout flag) or by the clock (flag set), never both */
    caldera_sched_slot t[3] = {{TASK_BLOCKED, 100, &k1, 1, 0}, {TASK_BLOCKED, 100, &k2, 1, 0}, {TASK_BLOCKED, 0, &k2, 0, 0}};
    assert(caldera_sched_sleeping(t, 3) == 2 && caldera_sched_blocked(t, 3) == 1);       /* timed ones wait for the clock, not forever */
    assert(caldera_sched_wake_due(t, 3, 99) == 0);
    assert(caldera_sched_wake_waiters(t, 3, &k1) == 1 && t[0].state == TASK_RUNNABLE && !t[0].timed_out && !t[0].timed);
    assert(caldera_sched_wake_due(t, 3, 100) == 1 && t[1].state == TASK_RUNNABLE && t[1].timed_out && t[1].wait_key == 0);
    assert(t[2].state == TASK_BLOCKED && caldera_sched_wake_due(t, 3, ~0ULL >> 1) == 0);  /* an untimed block never times out */
    assert(caldera_sched_wake_waiters(t, 3, &k2) == 1 && t[2].state == TASK_RUNNABLE);
    puts("ARM64 scheduler policy tests passed");
    return 0;
}
