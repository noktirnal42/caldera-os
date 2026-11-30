#ifndef CALDERA_ARM64_SCHED_POLICY_H
#define CALDERA_ARM64_SCHED_POLICY_H
#include "../../../bootloader/uefi.h"

/* Pure run-queue decisions, separate from context switching so they can be tested on the host. */
typedef enum { TASK_UNUSED, TASK_RUNNABLE, TASK_RUNNING, TASK_FINISHED, TASK_SLEEPING, TASK_BLOCKED } task_state;
typedef struct { task_state state; UINT64 wake_tick; const void *wait_key; int timed; int timed_out; } caldera_sched_slot; /* timed: a BLOCKED slot that also wakes at wake_tick */

/* Round robin: first RUNNABLE slot at or after cursor, wrapping. Returns its index or -1. */
int caldera_sched_pick(const caldera_sched_slot *slots, UINT32 count, UINT32 cursor);
/* Move SLEEPING slots, and BLOCKED slots with a deadline, whose wake_tick has been reached to RUNNABLE
 * (wrap-safe comparison); a timed-out blocked slot has timed_out set. Returns how many. */
UINT32 caldera_sched_wake_due(caldera_sched_slot *slots, UINT32 count, UINT64 now);
/* RUNNABLE slots other than `except` (pass count to exclude none). */
UINT32 caldera_sched_runnable_others(const caldera_sched_slot *slots, UINT32 count, UINT32 except);
/* Tasks waiting for the clock: sleepers and BLOCKED tasks with a deadline. */
UINT32 caldera_sched_sleeping(const caldera_sched_slot *slots, UINT32 count);
/* Tasks waiting on something (a channel) that only another task can provide, with no deadline. */
UINT32 caldera_sched_blocked(const caldera_sched_slot *slots, UINT32 count);
/* Make every task blocked on `key` runnable. Returns how many. */
UINT32 caldera_sched_wake_waiters(caldera_sched_slot *slots, UINT32 count, const void *key);
/* A running task is preempted once it has used its slice, but only if another task could run. */
int caldera_sched_should_preempt(UINT32 slice_used, UINT32 slice_ticks, UINT32 other_runnable);
#endif
