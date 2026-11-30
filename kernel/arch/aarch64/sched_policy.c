#include "sched_policy.h"

int caldera_sched_pick(const caldera_sched_slot *slots, UINT32 count, UINT32 cursor) {
    if (!slots || count == 0) return -1;
    for (UINT32 i = 0; i < count; ++i) {
        UINT32 slot = (cursor % count + i) % count;
        if (slots[slot].state == TASK_RUNNABLE) return (int)slot;
    }
    return -1;
}

UINT32 caldera_sched_wake_due(caldera_sched_slot *slots, UINT32 count, UINT64 now) {
    UINT32 woken = 0;
    if (!slots) return 0;
    for (UINT32 i = 0; i < count; ++i) {
        int waits_for_clock = slots[i].state == TASK_SLEEPING || (slots[i].state == TASK_BLOCKED && slots[i].timed);
        if (waits_for_clock && (INT64)(now - slots[i].wake_tick) >= 0) {
            if (slots[i].state == TASK_BLOCKED) { slots[i].timed_out = 1; slots[i].timed = 0; slots[i].wait_key = 0; }
            slots[i].state = TASK_RUNNABLE;
            ++woken;
        }
    }
    return woken;
}

UINT32 caldera_sched_runnable_others(const caldera_sched_slot *slots, UINT32 count, UINT32 except) {
    UINT32 n = 0;
    if (!slots) return 0;
    for (UINT32 i = 0; i < count; ++i) if (i != except && slots[i].state == TASK_RUNNABLE) ++n;
    return n;
}

UINT32 caldera_sched_sleeping(const caldera_sched_slot *slots, UINT32 count) {
    UINT32 n = 0;
    if (!slots) return 0;
    for (UINT32 i = 0; i < count; ++i) if (slots[i].state == TASK_SLEEPING || (slots[i].state == TASK_BLOCKED && slots[i].timed)) ++n;
    return n;
}

UINT32 caldera_sched_blocked(const caldera_sched_slot *slots, UINT32 count) {
    UINT32 n = 0;
    if (!slots) return 0;
    for (UINT32 i = 0; i < count; ++i) if (slots[i].state == TASK_BLOCKED && !slots[i].timed) ++n;
    return n;
}

UINT32 caldera_sched_wake_waiters(caldera_sched_slot *slots, UINT32 count, const void *key) {
    UINT32 n = 0;
    if (!slots || !key) return 0;
    for (UINT32 i = 0; i < count; ++i)
        if (slots[i].state == TASK_BLOCKED && slots[i].wait_key == key) { slots[i].state = TASK_RUNNABLE; slots[i].wait_key = 0; slots[i].timed = 0; ++n; }
    return n;
}

int caldera_sched_should_preempt(UINT32 slice_used, UINT32 slice_ticks, UINT32 other_runnable) {
    return slice_ticks != 0 && slice_used >= slice_ticks && other_runnable != 0;
}
