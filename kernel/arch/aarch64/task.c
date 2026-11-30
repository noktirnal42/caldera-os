#include "task.h"
#include "../../../bootloader/uefi.h"
#include "../../ipc.h"
#include "sched_policy.h"
#include "timer.h"
#include "mmu.h"
#include "../../lock.h"

#define MAX_TASKS 12
typedef struct { UINT64 x19_to_x30[12]; UINT64 sp; } context;
_Static_assert(__builtin_offsetof(context, sp) == 96, "context assembly layout");
typedef struct { context registers; caldera_task_entry entry; void *argument; void *process; UINT64 ttbr0; } task;
extern void caldera_context_switch(context *from, const context *to);
static context scheduler_context;
static task tasks[MAX_TASKS];
static caldera_sched_slot slots[MAX_TASKS];
static UINT8 stacks[MAX_TASKS][16384] __attribute__((aligned(16)));   /* system calls can run the filesystem driver on this stack */
static UINT32 current = MAX_TASKS, cursor;
static volatile int sched_active;
static UINT32 slice_ticks, slice_used;
static volatile UINT64 sched_ticks, preemptions, watchdog_limit;
static volatile int watchdog_fired;

#define irq_mask caldera_irq_save
#define irq_restore caldera_irq_restore

int caldera_task_yield(void) {
    if (current >= MAX_TASKS || slots[current].state != TASK_RUNNING) return 0;
    if (caldera_locks_held()) { caldera_lock_fault("yield while holding a lock"); return 0; }
    UINT64 d = irq_mask(); /* the tick must not preempt us halfway through handing over */
    slots[current].state = TASK_RUNNABLE;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
    irq_restore(d);
    return 1;
}

UINT32 caldera_task_current(void) { return current; }
void *caldera_task_current_process(void) { return current < MAX_TASKS ? tasks[current].process : 0; }
UINT64 caldera_task_stack_top(UINT32 slot) { return slot < MAX_TASKS ? (UINT64)(UINTN)(stacks[slot] + sizeof(stacks[slot])) : 0; }

int caldera_task_block(const void *key) {
    if (!key || current >= MAX_TASKS || slots[current].state != TASK_RUNNING) return 0;
    if (caldera_locks_held()) { caldera_lock_fault("block while holding a lock"); return 0; }
    UINT64 d = irq_mask();
    slots[current].wait_key = key;
    slots[current].state = TASK_BLOCKED;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
    irq_restore(d);
    return 1;
}

int caldera_task_block_timeout(const void *key, UINT64 ticks) {
    if (!sched_active || !key || ticks == 0 || current >= MAX_TASKS || slots[current].state != TASK_RUNNING) return -1;
    if (caldera_locks_held()) { caldera_lock_fault("block while holding a lock"); return -1; }
    UINT64 d = irq_mask();
    slots[current].wait_key = key;
    slots[current].wake_tick = sched_ticks + ticks;
    slots[current].timed = 1;
    slots[current].timed_out = 0;
    slots[current].state = TASK_BLOCKED;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
    int timed_out = slots[current].timed_out;
    slots[current].timed_out = 0;
    irq_restore(d);
    return timed_out ? 0 : 1;
}

void caldera_task_wake(const void *key) {
    UINT64 d = irq_mask();
    caldera_sched_wake_waiters(slots, MAX_TASKS, key);
    irq_restore(d);
}

void caldera_task_exit_current(void) {
    if (current >= MAX_TASKS) for (;;) __asm__ volatile("wfi");
    irq_mask();
    slots[current].state = TASK_FINISHED;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
    for (;;) __asm__ volatile("wfi");
}

int caldera_task_kill(UINT32 slot) {
    if (slot >= MAX_TASKS || slots[slot].state == TASK_UNUSED || slots[slot].state == TASK_FINISHED) return 0;
    if (slot == current) caldera_task_exit_current();
    UINT64 d = irq_mask();
    slots[slot].state = TASK_FINISHED;               /* never dispatched again; its stack is simply abandoned */
    slots[slot].wait_key = 0;
    irq_restore(d);
    return 1;
}

int caldera_task_sleep(UINT64 ticks) {
    if (!sched_active || ticks == 0 || current >= MAX_TASKS || slots[current].state != TASK_RUNNING) return 0;
    if (caldera_locks_held()) { caldera_lock_fault("sleep while holding a lock"); return 0; }
    UINT64 d = irq_mask();
    slots[current].wake_tick = sched_ticks + ticks;
    slots[current].state = TASK_SLEEPING;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
    irq_restore(d);
    return 1;
}

static void task_trampoline(void) {
    if (sched_active) __asm__ volatile("msr daifclr, #2" ::: "memory"); /* the scheduler dispatches with IRQs masked */
    tasks[current].entry(tasks[current].argument);
    irq_mask();
    slots[current].state = TASK_FINISHED;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
    for (;;) __asm__ volatile("wfi");
}

/* Runs in IRQ context on the interrupted task's stack, after the interrupt was completed. Preempting is a
 * forced yield: the exception frame already holds every register, and this call stack is saved by the
 * context switch; when the task is dispatched again it returns through here and erets with its own mask. */
static void sched_tick(void) {
    ++sched_ticks;
    caldera_sched_wake_due(slots, MAX_TASKS, sched_ticks);
    if (current >= MAX_TASKS || slots[current].state != TASK_RUNNING) return;
    if (watchdog_limit && sched_ticks >= watchdog_limit) { /* overdue: terminate instead of resuming */
        watchdog_fired = 1;
        slots[current].state = TASK_FINISHED;
        caldera_context_switch(&tasks[current].registers, &scheduler_context);
    }
    ++slice_used;
    if (!caldera_sched_should_preempt(slice_used, slice_ticks, caldera_sched_runnable_others(slots, MAX_TASKS, current))) return;
    slots[current].state = TASK_RUNNABLE;
    ++preemptions;
    caldera_context_switch(&tasks[current].registers, &scheduler_context);
}

static UINT32 sched_hz_value = 1000;
UINT32 caldera_sched_hz(void) { return sched_hz_value; }
int caldera_sched_start(UINT32 hz, UINT32 ticks_per_slice) {
    if (sched_active || ticks_per_slice == 0 || current < MAX_TASKS || hz == 0) return 0;
    sched_hz_value = hz;
    slice_ticks = ticks_per_slice;
    slice_used = 0;
    sched_ticks = preemptions = watchdog_limit = 0;
    watchdog_fired = 0;
    if (!caldera_timer_start(hz, sched_tick)) return 0;
    sched_active = 1;
    return 1;
}

void caldera_sched_stop(void) {
    UINT64 d = irq_mask();
    caldera_timer_stop();
    sched_active = 0;
    irq_restore(d);
}

void caldera_sched_set_watchdog(UINT64 ticks) { watchdog_limit = ticks; }
int caldera_sched_watchdog_fired(void) { return watchdog_fired; }
int caldera_sched_active(void) { return sched_active; }
UINT64 caldera_sched_ticks(void) { return sched_ticks; }
UINT64 caldera_sched_preemptions(void) { return preemptions; }

int caldera_tasks_init(void) {
    if (current < MAX_TASKS || sched_active) return 0;
    for (UINT32 i = 0; i < MAX_TASKS; ++i) { slots[i].state = TASK_UNUSED; slots[i].wait_key = 0; slots[i].timed = slots[i].timed_out = 0; tasks[i].process = 0; tasks[i].ttbr0 = 0; }
    current = MAX_TASKS;
    cursor = 0;
    return 1;
}

/* Tasks may be created from inside a running task (a program starting another). A slot whose task has finished is free for
 * reuse: its stack is no longer in use, because a task only marks itself finished with IRQs masked, immediately before it
 * switches away for good, and a killed task is never resumed. */
static int create_common(caldera_task_entry entry, void *argument, void *process, UINT64 ttbr0) {
    if (!entry) return -1;
    UINT64 d = irq_mask();
    for (UINT32 i = 0; i < MAX_TASKS; ++i) {
        if (slots[i].state != TASK_UNUSED && slots[i].state != TASK_FINISHED) continue;
        if (i == current) continue;                              /* never the stack we are standing on */
        for (UINT32 r = 0; r < 12; ++r) tasks[i].registers.x19_to_x30[r] = 0;
        tasks[i].registers.sp = (UINT64)(UINTN)(stacks[i] + sizeof(stacks[i]));
        tasks[i].registers.x19_to_x30[11] = (UINT64)(UINTN)task_trampoline;
        tasks[i].entry = entry;
        tasks[i].argument = argument;
        tasks[i].process = process;
        tasks[i].ttbr0 = ttbr0;
        slots[i].wait_key = 0;
        slots[i].state = TASK_RUNNABLE;
        irq_restore(d);
        return (int)i;
    }
    irq_restore(d);
    return -1;
}

int caldera_task_create(caldera_task_entry entry, void *argument) { return create_common(entry, argument, 0, 0); }

int caldera_task_create_user(caldera_task_entry entry, void *argument, void *process, UINT64 ttbr0) {
    if (!process || !ttbr0) return -1;
    return create_common(entry, argument, process, ttbr0);
}

#define IDLE_WAIT_LIMIT 1000000U

int caldera_tasks_run(UINT32 max_dispatches) {
    if (current < MAX_TASKS) return -1;
    UINT64 saved = irq_mask();
    int result = 0;
    UINT32 idle = 0;
    for (UINT32 count = 0; count < max_dispatches;) {
        int slot = caldera_sched_pick(slots, MAX_TASKS, cursor);
        if (slot < 0) {
            if (!caldera_sched_sleeping(slots, MAX_TASKS)) { result = caldera_sched_blocked(slots, MAX_TASKS) ? 0 : 1; goto done; } /* blocked forever = deadlock, not done */
            if (!sched_active || ++idle > IDLE_WAIT_LIMIT) goto done; /* sleepers but no clock to wake them */
            __asm__ volatile("msr daifclr, #2; wfi; msr daifset, #2" ::: "memory"); /* idle until a tick */
            continue;
        }
        ++count;
        current = (UINT32)slot;
        cursor = ((UINT32)slot + 1) % MAX_TASKS;
        slots[slot].state = TASK_RUNNING;
        slice_used = 0;
        caldera_mmu_activate(tasks[slot].ttbr0);      /* the task's own address space, or the kernel's for kernel tasks */
        caldera_context_switch(&scheduler_context, &tasks[slot].registers);
        if (slots[slot].state == TASK_RUNNING) { current = MAX_TASKS; result = -1; goto done; }
        current = MAX_TASKS;
    }
    for (UINT32 i = 0; i < MAX_TASKS; ++i)
        if (slots[i].state == TASK_RUNNABLE || slots[i].state == TASK_SLEEPING || slots[i].state == TASK_BLOCKED) { result = 0; goto done; }
    result = 1;
done:
    caldera_mmu_activate(0);                          /* no process tree stays loaded once we are back */
    irq_restore(saved);
    return result;
}

static volatile UINT32 sequence[8], sequence_length;
static void worker(void *argument) {
    UINT32 id = (UINT32)(UINTN)argument;
    UINT32 iterations = id == 0 ? 2 : 3;
    for (UINT32 i = 0; i < iterations; ++i) {
        sequence[sequence_length++] = id + 1;
        if (!caldera_task_yield()) return;
    }
}

int caldera_task_switch_test(void) {
    static const UINT32 expected[] = {1, 2, 1, 2, 2};
    if (!caldera_tasks_init() || caldera_task_yield() != 0 || caldera_task_create(0, 0) != -1) return 0;
    sequence_length = 0;
    if (caldera_task_create(worker, (void *)(UINTN)0) != 0 ||
        caldera_task_create(worker, (void *)(UINTN)1) != 1) return 0;
    if (caldera_tasks_run(2) != 0 || caldera_tasks_run(16) != 1) return 0;
    if (slots[0].state != TASK_FINISHED || slots[1].state != TASK_FINISHED || sequence_length != 5) return 0;
    for (UINT32 i = 0; i < 5; ++i) if (sequence[i] != expected[i]) return 0;
    if (!caldera_tasks_init()) return 0;
    for (UINT32 i = 0; i < MAX_TASKS; ++i) if (caldera_task_create(worker, 0) != (int)i) return 0;
    if (caldera_task_create(worker, 0) != -1) return 0;
    if (!caldera_tasks_init()) return 0;
    return 1;
}

static caldera_channel test_channel;
static UINT32 ipc_failure, ipc_received;
static void producer(void *unused) {
    (void)unused;
    for (UINT32 i = 0; i < 3; ++i) {
        caldera_message msg = { 42, i, 100 + i };
        if (caldera_channel_send(&test_channel, &msg) != 1 || !caldera_task_yield()) { ipc_failure = 1; return; }
    }
}
static void consumer(void *unused) {
    (void)unused;
    for (UINT32 i = 0; i < 3; ++i) {
        caldera_message msg;
        if (caldera_channel_receive(&test_channel, &msg) != 1 || msg.type != 42 || msg.value != i || msg.request != 100 + i) { ipc_failure = 1; return; }
        ++ipc_received;
        if (!caldera_task_yield()) { ipc_failure = 1; return; }
    }
}
int caldera_task_ipc_test(void) {
    if (!caldera_tasks_init()) return 0;
    caldera_channel_init(&test_channel);
    ipc_failure = ipc_received = 0;
    if (caldera_task_create(producer, 0) < 0 || caldera_task_create(consumer, 0) < 0) return 0;
    return caldera_tasks_run(16) == 1 && !ipc_failure && ipc_received == 3 && test_channel.count == 0;
}

/* Preemption proof. Two tasks never yield: they just verify all registers (and the condition flags,
 * which the checking loop depends on) while the timer takes the CPU away at arbitrary instructions.
 * A third sleeps, then stops them. */
static volatile UINT64 spin_stop, spin_iterations[2], sleeper_waited;
static void spinner(void *argument) {
    UINT32 id = (UINT32)(UINTN)argument;
    spin_iterations[id] = caldera_register_torture(0x1111000011110000ULL * (id + 1) + 0x77, &spin_stop);
}
static void stopper(void *unused) {
    (void)unused;
    UINT64 start = caldera_sched_ticks();
    if (caldera_task_sleep(30)) sleeper_waited = caldera_sched_ticks() - start;
    spin_stop = 1;
}

int caldera_preempt_test(void) {
    spin_stop = 0; spin_iterations[0] = spin_iterations[1] = 0; sleeper_waited = 0;
    if (!caldera_tasks_init()) return 0;
    if (caldera_task_create(spinner, (void *)(UINTN)0) != 0 || caldera_task_create(spinner, (void *)(UINTN)1) != 1 ||
        caldera_task_create(stopper, 0) != 2) return 0;
    if (!caldera_sched_start(100, 1)) return 0;
    caldera_sched_set_watchdog(300); /* 3 s: a healthy run needs about 0.35 s */
    int finished = caldera_tasks_run(100000);
    UINT64 ticks = caldera_sched_ticks(), switches = caldera_sched_preemptions();
    int hung = caldera_sched_watchdog_fired();
    caldera_sched_stop();
    int ok = !hung && finished == 1 && spin_iterations[0] > 0 && spin_iterations[1] > 0 &&
             sleeper_waited >= 30 && sleeper_waited <= 40 && ticks >= 30 && switches >= 20;
    caldera_tasks_init();
    return ok;
}

/* Sleepers wake in deadline order and the scheduler idles (wfi) in between. */
static volatile UINT32 wake_order[3], woken;
static void sleep_task(void *argument) {
    UINT32 id = (UINT32)(UINTN)argument;
    static const UINT64 delay[3] = {5, 15, 10};
    if (caldera_task_sleep(delay[id])) wake_order[woken++] = id;
}

int caldera_sleep_test(void) {
    woken = 0;
    if (!caldera_tasks_init() || caldera_task_sleep(1) != 0) return 0; /* not a task, no clock */
    for (UINT32 i = 0; i < 3; ++i) if (caldera_task_create(sleep_task, (void *)(UINTN)i) != (int)i) return 0;
    if (!caldera_sched_start(100, 1)) return 0;
    caldera_sched_set_watchdog(300);
    UINT64 start = caldera_sched_ticks();
    int finished = caldera_tasks_run(1000);
    UINT64 elapsed = caldera_sched_ticks() - start;
    int hung = caldera_sched_watchdog_fired();
    caldera_sched_stop();
    int ok = !hung && finished == 1 && woken == 3 && wake_order[0] == 0 && wake_order[1] == 2 && wake_order[2] == 1 &&
             elapsed >= 15 && elapsed <= 25;
    caldera_tasks_init();
    return ok;
}
