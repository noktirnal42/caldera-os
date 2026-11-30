#ifndef CALDERA_ARM64_TASK_H
#define CALDERA_ARM64_TASK_H
#include "../../../bootloader/uefi.h"
typedef void (*caldera_task_entry)(void *argument);
int caldera_tasks_init(void);
int caldera_task_create(caldera_task_entry entry, void *argument);
/* Cooperative yield back to the scheduler. Returns 0 when not called from a running task. */
int caldera_task_yield(void);
/* Dispatch tasks from the calling (boot) context. Returns 1 when every task has finished, 0 when the
 * dispatch budget ran out or the idle wait gave up, -1 on misuse. Runs with IRQs masked, restoring the
 * caller's mask on return; with preemption active, tasks themselves run with IRQs enabled. */
int caldera_tasks_run(UINT32 max_dispatches);

/* Preemption: start the periodic tick (hz 10..1000) and switch away from a task that has used
 * slice_ticks ticks whenever another task is runnable. Call after caldera_tasks_init and before
 * caldera_tasks_run; stop() disarms it. Single CPU, kernel tasks only. */
int caldera_sched_start(UINT32 hz, UINT32 slice_ticks);
void caldera_sched_stop(void);
int caldera_sched_active(void);
UINT64 caldera_sched_ticks(void);
UINT32 caldera_sched_hz(void);                                    /* tick rate given to the last caldera_sched_start (1000 before any) */
UINT64 caldera_sched_preemptions(void);
/* Watchdog: once the tick count reaches `ticks`, the task running at that moment (and any later one still
 * running at a tick) is terminated, so a hung or non-yielding task cannot wedge the boot context. 0 disables.
 * Cleared by each caldera_sched_start. */
void caldera_sched_set_watchdog(UINT64 ticks);
int caldera_sched_watchdog_fired(void);
/* Sleep the calling task for `ticks` scheduler ticks (needs preemption active). Returns 0 if it cannot. */
int caldera_task_sleep(UINT64 ticks);

/* User tasks run a process's code at EL0 on their own address space. `ttbr0` is the process's root table,
 * loaded whenever the task is dispatched. The scheduler (tick) must be running when the task is first
 * dispatched: user code runs with IRQs enabled, so the interrupt controller has to be configured.
 * The task's 8 KiB stack is the kernel stack taken on every exception from EL0. */
int caldera_task_create_user(caldera_task_entry entry, void *argument, void *process, UINT64 ttbr0);
UINT32 caldera_task_current(void);                 /* slot of the running task, or a value >= the slot count */
void *caldera_task_current_process(void);
UINT64 caldera_task_stack_top(UINT32 slot);
/* Sleep until caldera_task_wake(key); returns 1 once woken. The caller must have checked its condition with
 * IRQs masked (system call context does) so a wake cannot be lost. Refused while holding a lock. */
int caldera_task_block(const void *key);
/* Like block, but gives up after `ticks` scheduler ticks. Returns 1 if woken by caldera_task_wake, 0 on timeout,
 * -1 if it cannot block (no running task, no tick, or a lock is held). */
int caldera_task_block_timeout(const void *key, UINT64 ticks);
void caldera_task_wake(const void *key);
void caldera_task_exit_current(void);              /* does not return */
int caldera_task_kill(UINT32 slot);                /* terminate another task (or this one); 1 if it existed */

int caldera_task_switch_test(void);
int caldera_task_ipc_test(void);
int caldera_preempt_test(void);
int caldera_sleep_test(void);
/* Fills x0-x28 and x30 with patterns derived from seed and re-checks them until *stop becomes nonzero;
 * returns the iteration count, or 0 on any mismatch. Implemented in sched_test.S. */
UINT64 caldera_register_torture(UINT64 seed, volatile UINT64 *stop);
#endif
