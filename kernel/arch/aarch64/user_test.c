#include "user_test.h"
#include "process_kernel.h"
#include "task.h"
#include "mmu.h"

#define BLOB(name) extern const UINT8 caldera_blob_##name[], caldera_blob_##name##_end[]
BLOB(ping); BLOB(ipcecho); BLOB(evil); BLOB(isolate); BLOB(spin);
#define IMAGE(name) caldera_blob_##name, (UINT64)(caldera_blob_##name##_end - caldera_blob_##name)

static caldera_process procs[6];
static caldera_pmm *pmm_in_use;

static int make(caldera_process *p, const void *image, UINT64 size, UINT64 arg, UINT32 flags) {
    const caldera_pt *kpt = caldera_mmu_kernel_pt();
    const caldera_mair_index *mair = caldera_mmu_mair();
    return kpt && mair && caldera_process_create_elf(p, pmm_in_use, kpt, mair, image, size, arg, flags) && caldera_process_spawn(p);
}

static int run_all(UINT64 *ticks, UINT64 *switches) {
    if (!caldera_sched_start(1000, 1)) return -1;
    caldera_sched_set_watchdog(3000);
    int finished = caldera_tasks_run(1000000);
    if (caldera_sched_watchdog_fired()) finished = -2;
    if (ticks) *ticks += caldera_sched_ticks();
    if (switches) *switches += caldera_sched_preemptions();
    caldera_sched_stop();
    return finished;
}

/* A client and a server in separate address spaces, connected only by the handles they were granted. */
static int scenario_ipc(void) {
    static caldera_channel req, rsp;
    caldera_channel_init(&req); caldera_channel_init(&rsp);
    caldera_process *server = &procs[0], *client = &procs[1];
    if (!caldera_tasks_init() || !make(server, IMAGE(ipcecho), 0, CALDERA_CAP_DEBUG) || !make(client, IMAGE(ping), 0, CALDERA_CAP_DEBUG)) return 0;
    int ok = caldera_process_grant(server, 0, &req, CALDERA_RIGHT_RECV) && caldera_process_grant(server, 1, &rsp, CALDERA_RIGHT_SEND) &&
             caldera_process_grant(client, 0, &req, CALDERA_RIGHT_SEND) && caldera_process_grant(client, 1, &rsp, CALDERA_RIGHT_RECV);
    UINT64 ticks = 0, sw = 0;
    ok = ok && run_all(&ticks, &sw) == 1;
    ok = ok && server->state == PROC_EXITED && server->exit_code == 0 && client->state == PROC_EXITED && client->exit_code == 0;
    ok = ok && req.count == 0 && rsp.count == 0;
    caldera_process_destroy(server); caldera_process_destroy(client);
    caldera_tasks_init();
    return ok;
}

/* Each misbehaviour must end that process, with the right kind of fault, and nothing else. */
typedef struct { UINT32 arg; caldera_proc_state state; UINT64 ec; caldera_fault_class cls; } evil_case;
static const evil_case EVIL[] = {
    { 0, PROC_FAULTED, 0x24, CALDERA_FAULT_PERMISSION },   /* store to kernel RAM */
    { 1, PROC_FAULTED, 0x24, CALDERA_FAULT_PERMISSION },   /* read kernel text */
    { 2, PROC_FAULTED, 0x20, CALDERA_FAULT_PERMISSION },   /* execute kernel code */
    { 3, PROC_FAULTED, 0x24, CALDERA_FAULT_PERMISSION },   /* write own code */
    { 4, PROC_FAULTED, 0x24, CALDERA_FAULT_TRANSLATION },  /* stack guard page */
    { 5, PROC_FAULTED, 0x07, CALDERA_FAULT_OTHER },        /* floating point */
    { 6, PROC_FAULTED, 0x00, CALDERA_FAULT_OTHER },        /* mrs ttbr0_el1: EL1 registers are UNDEFINED at EL0 */
    { 7, PROC_FAULTED, 0x00, CALDERA_FAULT_OTHER },        /* msr vbar_el1 */
    { 8, PROC_EXITED, 0, CALDERA_FAULT_OTHER },            /* syscall abuse: refused politely, exit code 0 */
    { 9, PROC_FAULTED, 0x3C, CALDERA_FAULT_OTHER },        /* brk */
    { 10, PROC_FAULTED, 0x00, CALDERA_FAULT_OTHER },       /* undefined instruction */
};

static int scenario_evil(UINT64 *contained) {
    int ok = 1;
    for (UINT32 i = 0; i < sizeof EVIL / sizeof EVIL[0]; ++i) {
        const evil_case *c = &EVIL[i];
        UINT64 free_before = caldera_pmm_free_count(pmm_in_use);
        caldera_process *p = &procs[2];
        if (!caldera_tasks_init() || !make(p, IMAGE(evil), c->arg, 0) || run_all(0, 0) != 1) { ok = 0; caldera_tasks_init(); caldera_process_destroy(p); continue; }
        int good = p->state == c->state;
        if (c->state == PROC_FAULTED) {
            good = good && ((p->fault_esr >> 26) & 0x3F) == c->ec;
            if (c->ec == 0x24 || c->ec == 0x20) good = good && caldera_fault_classify(p->fault_esr) == c->cls;
            if (c->arg == 0) good = good && p->fault_far == 0x48000000ULL;
            if (c->arg == 4) good = good && p->fault_far == CALDERA_USER_GUARD + 8;
            if (good) ++*contained;
        } else {
            good = good && p->exit_code == 0;
        }
        ok = ok && good;
        caldera_process_destroy(p);
        caldera_tasks_init();
        ok = ok && caldera_pmm_free_count(pmm_in_use) == free_before;   /* a killed process leaks nothing */
    }
    return ok;
}

/* Two instances of one program run side by side at identical virtual addresses over different memory. */
static int scenario_isolation(void) {
    caldera_process *a = &procs[3], *b = &procs[4];
    UINT64 free_before = caldera_pmm_free_count(pmm_in_use);
    if (!caldera_tasks_init() || !make(a, IMAGE(isolate), 0x42, 0) || !make(b, IMAGE(isolate), 0x77, 0)) return 0;
    UINT64 pa_a, pa_b, attrs;
    int ok = caldera_pt_translate(&a->pt, CALDERA_USER_BASE + 4096, &pa_a, &attrs) &&
             caldera_pt_translate(&b->pt, CALDERA_USER_BASE + 4096, &pa_b, &attrs) && pa_a != pa_b && a->pt.root != b->pt.root;
    UINT64 ticks = 0, sw = 0;
    ok = ok && run_all(&ticks, &sw) == 1;
    ok = ok && a->state == PROC_EXITED && a->exit_code == 0 && b->state == PROC_EXITED && b->exit_code == 0 && sw > 0;
    caldera_process_destroy(a); caldera_process_destroy(b);
    caldera_tasks_init();
    return ok && caldera_pmm_free_count(pmm_in_use) == free_before;
}

/* A user program that never enters the kernel must still lose the CPU: a kernel task has to get its turn. */
static volatile int killer_ran;
static void killer(void *argument) {
    caldera_process *victim = argument;
    if (caldera_task_sleep(20)) { killer_ran = 1; caldera_process_kill(victim); }
}

static int scenario_preemption(UINT64 *ticks, UINT64 *switches) {
    caldera_process *hog = &procs[5];
    killer_ran = 0;
    if (!caldera_tasks_init() || !make(hog, IMAGE(spin), 0, 0)) return 0;
    if (!caldera_sched_start(1000, 1)) { caldera_tasks_init(); caldera_process_destroy(hog); return 0; }
    int ok = caldera_task_create(killer, hog) >= 0;
    caldera_sched_set_watchdog(3000);
    int finished = ok ? caldera_tasks_run(1000000) : -1;
    UINT64 sw = caldera_sched_preemptions();
    int hung = caldera_sched_watchdog_fired();
    *ticks += caldera_sched_ticks(); *switches += sw;
    caldera_sched_stop();
    ok = ok && finished == 1 && !hung && killer_ran && hog->state == PROC_KILLED && sw >= 1 && *ticks >= 20; /* the only way the killer can run is by preempting EL0 code */
    caldera_process_destroy(hog);
    caldera_tasks_init();
    return ok;
}

int caldera_user_test(caldera_pmm *pmm, caldera_user_report *report) {
    pmm_in_use = pmm;
    caldera_user_report r = {0};
    UINT64 free0 = caldera_pmm_free_count(pmm);
    caldera_user_init();
    int a = scenario_ipc();                       ++r.scenarios_run; r.scenarios_ok += a;
    int b = scenario_evil(&r.faults_contained);   ++r.scenarios_run; r.scenarios_ok += b;
    int c = scenario_isolation();                 ++r.scenarios_run; r.scenarios_ok += c;
    int d = scenario_preemption(&r.ticks, &r.preemptions); ++r.scenarios_run; r.scenarios_ok += d;
    r.mask = (UINT64)a | (UINT64)b << 1 | (UINT64)c << 2 | (UINT64)d << 3;
    if (report) *report = r;
    return a && b && c && d && caldera_pmm_free_count(pmm) == free0 && caldera_locks_held() == 0;
}
