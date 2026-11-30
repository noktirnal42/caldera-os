#include "lock_stress.h"
#include "task.h"
#include "../../ipc.h"
#include "../../lock.h"

#define WORKERS 3
#define SLOTS 6

typedef struct { UINT64 ops, sent, received, errors; } worker_stats;
static caldera_heap heap;
static caldera_channel chan;
static caldera_pmm *pmm_under_test;
static worker_stats stats[WORKERS];
static volatile UINT64 stop;

static UINT64 next_random(UINT64 *s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }
static UINT64 checksum(UINT32 type, UINT32 value) { return ((UINT64)type * 0x9E3779B1ULL) ^ ((UINT64)value * 0x85EBCA6BULL) ^ 0xC0FFEEULL; }

static void fill(UINT8 *p, UINT64 n, UINT8 tag) { for (UINT64 i = 0; i < n; ++i) ((volatile UINT8 *)p)[i] = (UINT8)(tag + i * 13); }
static int intact(const UINT8 *p, UINT64 n, UINT8 tag) {
    for (UINT64 i = 0; i < n; ++i) if (((const volatile UINT8 *)p)[i] != (UINT8)(tag + i * 13)) return 0;
    return 1;
}

static void worker(void *argument) {
    UINT32 id = (UINT32)(UINTN)argument, seq = 0;
    worker_stats *st = &stats[id];
    UINT64 rng = 0x9E3779B97F4A7C15ULL * (id + 1);
    UINT8 *live[SLOTS] = {0};
    UINT64 len[SLOTS] = {0};
    UINT8 tag[SLOTS] = {0};
    while (!stop) {
        UINT32 slot = (UINT32)(next_random(&rng) % SLOTS);
        if (live[slot]) {
            if (!intact(live[slot], len[slot], tag[slot])) ++st->errors;   /* someone else wrote to our block */
            if (!caldera_heap_free(&heap, live[slot])) ++st->errors;
            live[slot] = 0;
        } else {
            UINT64 size = 1 + next_random(&rng) % 1500;
            UINT64 align = (next_random(&rng) % 8 == 0) ? 64 : 16;
            UINT8 *p = caldera_heap_alloc_aligned(&heap, size, align);
            if (!p || ((UINT64)(UINTN)p & (align - 1))) { ++st->errors; }
            else { live[slot] = p; len[slot] = size; tag[slot] = (UINT8)next_random(&rng); fill(p, size, tag[slot]); }
        }
        if (next_random(&rng) & 1) {
            caldera_message m = { id, seq, checksum(id, seq) };
            if (caldera_channel_send(&chan, &m) == 1) { ++st->sent; ++seq; }
        } else {
            caldera_message m;
            if (caldera_channel_receive(&chan, &m) == 1) {
                if (m.type >= WORKERS || m.request != checksum(m.type, m.value)) ++st->errors; /* torn or duplicated message */
                ++st->received;
            }
        }
        if (next_random(&rng) % 16 == 0) {                              /* the page allocator, directly */
            UINT8 *page = (UINT8 *)(UINTN)caldera_pmm_alloc(pmm_under_test);
            if (page) {
                for (UINT32 i = 0; i < 64; ++i) if (((volatile UINT8 *)page)[i]) ++st->errors; /* must arrive zeroed */
                UINT8 t = (UINT8)next_random(&rng);
                fill(page, 256, t);
                if (!intact(page, 256, t)) ++st->errors;                 /* two tasks handed the same page */
                if (!caldera_pmm_free(pmm_under_test, (UINT64)(UINTN)page)) ++st->errors;
            }
        }
        ++st->ops;
    }
    for (UINT32 i = 0; i < SLOTS; ++i) if (live[i]) {
        if (!intact(live[i], len[i], tag[i])) ++st->errors;
        if (!caldera_heap_free(&heap, live[i])) ++st->errors;
    }
}

static void stopper(void *unused) {
    (void)unused;
    caldera_task_sleep(300); /* 0.3 s at 1 kHz */
    stop = 1;
}

int caldera_lock_stress_test(caldera_pmm *pmm, caldera_stress_report *report) {
    pmm_under_test = pmm;
    caldera_irq_flags entry_flags = caldera_irq_save();
    int masked_at_entry = caldera_irqs_masked();
    caldera_irq_restore(entry_flags);
    UINT64 pmm_before = caldera_pmm_free_count(pmm), faults_before = caldera_lock_faults();
    if (!caldera_heap_init(&heap, pmm, 2, 64)) return 0;
    caldera_channel_init(&chan);
    for (UINT32 i = 0; i < WORKERS; ++i) stats[i].ops = stats[i].sent = stats[i].received = stats[i].errors = 0;
    stop = 0;
    if (!caldera_tasks_init()) return 0;
    for (UINT32 i = 0; i < WORKERS; ++i) if (caldera_task_create(worker, (void *)(UINTN)i) != (int)i) return 0;
    if (caldera_task_create(stopper, 0) != WORKERS) return 0;
    if (!caldera_sched_start(1000, 1)) return 0;
    caldera_sched_set_watchdog(3000);
    int finished = caldera_tasks_run(10000000);
    int hung = caldera_sched_watchdog_fired();
    UINT64 ticks = caldera_sched_ticks(), switches = caldera_sched_preemptions();
    caldera_sched_stop();
    caldera_tasks_init();

    UINT64 ops = 0, sent = 0, received = 0, errors = 0;
    for (UINT32 i = 0; i < WORKERS; ++i) { ops += stats[i].ops; sent += stats[i].sent; received += stats[i].received; errors += stats[i].errors; }
    if (report) { report->ops = ops; report->preemptions = switches; report->ticks = ticks; report->heap_pages = heap.pages;
                  report->sent = sent; report->received = received; report->errors = errors; }
    int ok = finished == 1 && !hung && errors == 0 && ops > 1000 && switches >= 100 && ticks >= 300 &&
             caldera_heap_verify(&heap) && heap.used_blocks == 0 && heap.used_bytes == 0 &&
             sent == received + chan.count && sent > 100 &&
             caldera_pmm_free_count(pmm) == pmm_before - heap.pages &&
             caldera_locks_held() == 0 && caldera_irqs_masked() == masked_at_entry &&
             caldera_lock_faults() == faults_before;
    return ok;
}

static volatile UINT32 yield_result = 99, sleep_result = 99;
static volatile UINT64 recorded;
static void record_fault(const char *what) { (void)what; ++recorded; }
static caldera_lock test_lock;

static void greedy(void *unused) {
    (void)unused;
    caldera_irq_flags f = caldera_lock_acquire(&test_lock);
    yield_result = (UINT32)caldera_task_yield();   /* must be refused */
    sleep_result = (UINT32)caldera_task_sleep(1);  /* must be refused */
    caldera_lock_release(&test_lock, f);
    if (caldera_task_yield() != 1) yield_result = 98; /* fine once the lock is released */
}

int caldera_lock_yield_test(void) {
    caldera_lock_fault_fn saved = caldera_lock_get_fault_handler();
    caldera_lock_init(&test_lock);
    recorded = 0; yield_result = sleep_result = 99;
    UINT64 faults_before = caldera_lock_faults();
    if (!caldera_tasks_init() || caldera_task_create(greedy, 0) != 0 || !caldera_sched_start(100, 1)) return 0;
    caldera_lock_set_fault_handler(record_fault);
    int finished = caldera_tasks_run(100);
    caldera_lock_set_fault_handler(saved);
    caldera_sched_stop();
    caldera_tasks_init();
    return finished == 1 && yield_result == 0 && sleep_result == 0 && recorded == 2 &&
           caldera_lock_faults() == faults_before + 2 && caldera_locks_held() == 0;
}
