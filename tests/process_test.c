#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/process.h"

#define REGION_PAGES 600ULL
static char *mem;
static caldera_pmm pmm;
static caldera_pt kernel_pt;
static const caldera_mair_index M = {5, 1, 3};

static UINT64 kalloc(void *ctx) { (void)ctx; return caldera_pmm_alloc(&pmm); }
static UINT64 addr(const void *p) { return (UINT64)(UINTN)p; }

/* Fake kernel services. */
static char console_buf[256]; static UINT64 console_len;
static int exits, yields, blocks, wakes, block_result;
static caldera_channel *inject_into; static caldera_message inject_msg;
static void f_console(const char *t, UINT64 n) { memcpy(console_buf, t, n); console_len = n; }
static int f_block(const void *key) {
    (void)key; ++blocks;
    if (inject_into) { caldera_channel_send(inject_into, &inject_msg); inject_into = 0; } /* "another task" sends */
    return block_result;
}
static void f_wake(const void *key) { (void)key; ++wakes; }
static void f_yield(void) { ++yields; }
static void f_exit(caldera_process *p) { (void)p; ++exits; }
/* Fake process table for spawn and wait. */
static char spawned_path[CALDERA_PATH_MAX]; static UINT64 spawned_arg; static UINT32 spawned_caps; static int spawn_calls, wait_state, wait_blocks;
static UINT32 spawned_argc; static char spawned_args[CALDERA_ARGS_BYTES]; static UINT32 spawned_args_len;
static INT64 f_spawn(caldera_process *parent, const char *path, UINT32 argc, const char *args, UINT32 args_len, UINT32 caps) {
    (void)parent; ++spawn_calls;
    strcpy(spawned_path, path); spawned_argc = argc; spawned_args_len = args_len; memcpy(spawned_args, args, args_len); spawned_arg = argc; spawned_caps = caps;
    return strcmp(path, "/MISSING") == 0 ? CALDERA_E_NOENT : 42;
}
static int token;
static int f_wait(caldera_process *parent, UINT64 pid, INT64 *status, int *faulted, const void **key) {
    (void)parent;
    if (pid != 42) return CALDERA_E_NOCHILD;
    if (wait_state == 0) { *key = &token; return 1; }                                   /* still running */
    *status = wait_state == 2 ? 0x92000045 : 7; *faulted = wait_state == 2;
    return 0;
}
static int f_wait_block(const void *key) { ++wait_blocks; assert(key == &token); if (wait_blocks == 2) wait_state = 1; return 1; }
static caldera_vfs test_vfs;
static UINT64 fake_now = 12345, last_sleep; static int sleep_ok = 1;
static UINT64 f_now(void) { return fake_now; }
static int f_sleep(UINT64 ms) { last_sleep = ms; return sleep_ok; }
static INT64 f_kill(caldera_process *parent, UINT64 pid) { (void)parent; return (INT64)pid + 1000; }
static UINT64 pclock; static int psleeps, pbreak_after = -1;
static UINT64 p_now(void) { return pclock; }
static int p_sleep(UINT64 ms) { pclock += ms; ++psleeps; if (pbreak_after >= 0 && psleeps >= pbreak_after) return 0; return 1; }
static UINT64 win_args[4]; static int win_calls;
static int win_ret_after;
static INT64 f_window(caldera_process *p, UINT64 op, UINT64 a1, UINT64 a2, UINT64 a3) { (void)p; ++win_calls; win_args[0] = op; win_args[1] = a1; win_args[2] = a2; win_args[3] = a3; if (op == CALDERA_WIN_EVENT && win_ret_after > 0) { --win_ret_after; return win_ret_after == 0 ? 7 : 0; } return 7; }
static UINT64 ck_set_arg; static UINT32 ck_set_src; static int ck_calls, ck_reject, ck_leap = -1; static INT64 ck_adjust_arg, ck_adjust_ret; static UINT64 ck_zone_len; static UINT8 ck_zone_head[8], ck_zone_tail[8];
static INT64 f_clock(UINT32 op, UINT64 arg, void *buf) {
    ++ck_calls;
    if (op == CALDERA_CLOCK_GET) { caldera_clock_info *c = buf; c->seconds = 1796049432ull; c->micros = 250000; c->source = 1; return 0; }
    if (op == CALDERA_CLOCK_INFO) { caldera_time_info *t = buf; t->seconds = 77; t->micros = 5; t->source = 2; t->tai_us = 114000000LL; t->tai_minus_utc = 37; t->utoff = -18000; t->flags = 9; t->isdst = 0; t->slew_us = -123; memcpy(t->abbr, "EST", 4); return 0; }
    if (op == CALDERA_CLOCK_SETZONE) { ck_zone_len = arg; memcpy(ck_zone_head, buf, arg < 8 ? arg : 8); memcpy(ck_zone_tail, (const UINT8 *)buf + arg - 8, 8); return ck_reject ? CALDERA_E_INVAL : 0; }
    if (op == CALDERA_CLOCK_LEAPNOTE) { ck_leap = (int)arg; return 0; }
    if (op == CALDERA_CLOCK_ZONEAT) { caldera_zone_query *q = buf; q->utoff = (int32_t)(q->unix_seconds % 1000); q->isdst = 1; memcpy(q->abbr, "TST", 4); return 0; }
    if (op == CALDERA_CLOCK_ADJUST) { ck_adjust_arg = (INT64)arg; ck_set_src = *(UINT32 *)buf; return ck_adjust_ret; }
    ck_set_arg = arg; ck_set_src = *(UINT32 *)buf; return ck_reject ? CALDERA_E_INVAL : 0;
}
static int bs_calls; static UINT32 bs_op; static char bs_path[CALDERA_PATH_MAX]; static UINT64 bs_arg; static INT64 bs_ret;
static INT64 f_bootslot(caldera_process *p, UINT32 op, void *buf, UINT64 arg) {
    (void)p; ++bs_calls; bs_op = op; bs_arg = arg;
    if (op == CALDERA_BOOT_STATUS) { caldera_bootslot_status *s = buf; s->esp_available = 1; s->running = 'B'; s->active = 'A'; s->trial = 'B'; s->tries = 2; }
    else if (op == CALDERA_BOOT_STAGE) { const char *q = buf; unsigned i = 0; while (q[i] && i < sizeof bs_path - 1) { bs_path[i] = q[i]; ++i; } bs_path[i] = 0; }
    return bs_ret;
}
static int in_calls; static UINT32 in_op; static UINT64 in_arg; static INT64 in_ret;
static INT64 f_install(caldera_process *p, UINT32 op, void *buf, UINT64 arg) {
    (void)p; ++in_calls; in_op = op; in_arg = arg;
    if (op == CALDERA_INSTALL_LIST) { caldera_install_disks *d = buf; d->count = 1; d->disk[0].index = 7; d->disk[0].mib = 128; d->disk[0].sectors = 262144; }
    else if (op == CALDERA_INSTALL_STATUS) { caldera_install_status *st = buf; st->state = 1; st->stage = 6; st->files = 12; st->dirs = 3; st->bytes = 4096; st->error = -6; st->failed[0] = '/'; }
    return in_ret;
}
static UINT32 rnd_flags_seen; static int rnd_ret, rnd_calls;
static int f_getrandom(void *buf, UINT64 len, UINT32 flags) { ++rnd_calls; rnd_flags_seen = flags; if (rnd_ret) return rnd_ret; for (UINT64 i = 0; i < len; ++i) ((UINT8 *)buf)[i] = (UINT8)(0xA0 + i); return 0; }
static int si_calls, pi_calls;
static void f_sysinfo(caldera_sysinfo *si) { ++si_calls; si->uptime_ms = 123456; si->mem_total = 1000; si->mem_free = 400; si->procs_max = 8; si->procs_used = 2; si->cpus = 1; si->abi_version = 99; si->syscall_max = 99; }   /* the syscall layer overrides the version fields */
static int f_procinfo(UINT32 i, caldera_procinfo *pi) { ++pi_calls; if (i > 1) return 0; pi->pid = 50 + i; pi->ppid = 1; strcpy(pi->name, i ? "second" : "first"); return 1; }
static const caldera_sys_ops OPS = { f_console, f_block, f_wake, f_yield, f_exit, f_spawn, &test_vfs, f_wait, f_now, f_sleep, f_kill, 0, f_getrandom, 0, 0, 0, 0, 0, 0 };

static UINT8 image[4096 * 5];
static UINT64 make_image(UINT32 text_pages, UINT32 data_pages, UINT32 entry) {
    caldera_user_header h = { CALDERA_USER_MAGIC, entry, text_pages * 4096u, data_pages * 4096u, {0} };
    memset(image, 0, sizeof image);
    memcpy(image, &h, sizeof h);
    for (UINT32 i = sizeof h; i < text_pages * 4096u; ++i) image[i] = (UINT8)(i * 3);          /* text pattern */
    for (UINT32 i = 0; i < 100; ++i) image[text_pages * 4096u + i] = (UINT8)(0xA0 + i);         /* initial data */
    return (UINT64)(text_pages + (data_pages ? 1 : 0)) * 4096;                                   /* file ends after the initial data page */
}

static caldera_process *make_proc(UINT32 flags) {
    static caldera_process p;
    UINT64 size = make_image(2, 2, 64);
    assert(caldera_process_create(&p, &pmm, &kernel_pt, &M, image, size, 0x1234, flags));
    return &p;
}

static void test_create(void) {
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    UINT64 pa, at;
    caldera_process *p = make_proc(CALDERA_CAP_DEBUG);
    assert(p->state == PROC_READY && p->pid >= 1 && p->entry == CALDERA_USER_BASE + 64 && p->user_sp == CALDERA_USER_TOP && p->arg == 0x1234);
    UINT64 urx = caldera_pt_attrs(CALDERA_PT_USER_RX, &M), urw = caldera_pt_attrs(CALDERA_PT_USER_RW, &M);
    /* text: user read/execute, holds the image bytes */
    assert(caldera_pt_translate(&p->pt, CALDERA_USER_BASE, &pa, &at) && at == urx);
    assert(memcmp((void *)(UINTN)pa, image, 64) == 0);
    assert(caldera_pt_translate(&p->pt, CALDERA_USER_BASE + 4096 + 500, &pa, &at) && at == urx && *(UINT8 *)(UINTN)pa == (UINT8)((4096 + 500) * 3));
    /* data: user read/write, initial bytes copied, the rest (bss) zero */
    assert(caldera_pt_translate(&p->pt, CALDERA_USER_BASE + 8192, &pa, &at) && at == urw);
    assert(((UINT8 *)(UINTN)pa)[0] == 0xA0 && ((UINT8 *)(UINTN)pa)[99] == (UINT8)(0xA0 + 99) && ((UINT8 *)(UINTN)pa)[100] == 0);
    assert(caldera_pt_translate(&p->pt, CALDERA_USER_BASE + 8192 + 4096 + 7, &pa, &at) && at == urw && *(UINT8 *)(UINTN)pa == 0);
    /* stack: read/write, zeroed; the guard page and everything above are unmapped */
    assert(caldera_pt_translate(&p->pt, CALDERA_USER_TOP - 8, &pa, &at) && at == urw && *(UINT64 *)(UINTN)pa == 0);
    assert(caldera_pt_translate(&p->pt, CALDERA_USER_STACK_BASE, &pa, &at));
    assert(!caldera_pt_translate(&p->pt, CALDERA_USER_GUARD, &pa, &at) && !caldera_pt_translate(&p->pt, CALDERA_USER_TOP, &pa, &at));
    assert(!caldera_pt_translate(&p->pt, CALDERA_USER_BASE + 4 * 4096 + 4096 * 3, &pa, &at));
    /* kernel mappings exist in the fork but are not reachable from EL0 */
    assert(caldera_pt_translate(&p->pt, 0x08000000, &pa, &at) && !(at & CALDERA_PT_AP_EL0));
    assert(!caldera_pt_translate(&kernel_pt, CALDERA_USER_BASE, &pa, &at));      /* kernel tree untouched */
    assert(caldera_pmm_free_count(&pmm) < free0);
    caldera_process_destroy(p);
    assert(caldera_pmm_free_count(&pmm) == free0);                                /* every page came back */
    caldera_process_destroy(p);                                                   /* idempotent */
    assert(caldera_pmm_free_count(&pmm) == free0);
}

static void test_bad_images(void) {
    static caldera_process p;
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    UINT64 size = make_image(2, 1, 64);
    caldera_user_header good, h;
    memcpy(&good, image, sizeof good);
    UINT8 saved[32]; memcpy(saved, image, 32);
#define TRY(mod) do { h = good; mod; memcpy(image, &h, sizeof h); \
        assert(!caldera_process_create(&p, &pmm, &kernel_pt, &M, image, size, 0, 0) && p.state == PROC_FREE); \
        assert(caldera_pmm_free_count(&pmm) == free0); } while (0)
    TRY(h.magic = 0);
    TRY(h.entry_offset = 3);                                  /* unaligned */
    TRY(h.entry_offset = 16);                                 /* inside the header */
    TRY(h.entry_offset = h.text_size);                        /* outside text */
    TRY(h.text_size = 0);
    TRY(h.text_size = 4097);
    TRY(h.data_size = 100);
    TRY(h.text_size = 33 * 4096u);                            /* too many pages */
    TRY(h.data_size = 33 * 4096u);
    memcpy(image, saved, 32);
    assert(!caldera_process_create(&p, &pmm, &kernel_pt, &M, image, 16, 0, 0));                /* truncated header */
    assert(!caldera_process_create(0, &pmm, &kernel_pt, &M, image, size, 0, 0));
    assert(!caldera_process_create(&p, 0, &kernel_pt, &M, image, size, 0, 0));
    assert(!caldera_process_create(&p, &pmm, 0, &M, image, size, 0, 0));
    assert(!caldera_process_create(&p, &pmm, &kernel_pt, 0, image, size, 0, 0));
    assert(!caldera_process_create(&p, &pmm, &kernel_pt, &M, 0, size, 0, 0));
    assert(caldera_pmm_free_count(&pmm) == free0);
    /* a short file (image smaller than the declared text) still loads, with the missing bytes zero */
    assert(caldera_process_create(&p, &pmm, &kernel_pt, &M, image, 200, 0, 0));
    caldera_process_destroy(&p);
}

static void test_oom_cleanup(void) {
    static caldera_process p;
    UINT64 size = make_image(2, 2, 64);
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    /* Fail the creation at every possible allocation count: nothing may leak at any point. */
    for (UINT64 keep = 0; keep < 12; ++keep) {
        UINT64 hog[600], n = 0;
        UINT64 target = keep;                                   /* leave exactly `keep` pages free */
        while (caldera_pmm_free_count(&pmm) > target) hog[n++] = caldera_pmm_alloc(&pmm);
        int ok = caldera_process_create(&p, &pmm, &kernel_pt, &M, image, size, 0, 0);
        if (ok) caldera_process_destroy(&p);
        assert(caldera_pmm_free_count(&pmm) == target);
        if (keep < 10) assert(!ok);                            /* 4 table + 2 text + 2 data + 2 stack pages are needed */
        else assert(ok);
        for (UINT64 i = 0; i < n; ++i) assert(caldera_pmm_free(&pmm, hog[i]));
        assert(caldera_pmm_free_count(&pmm) == free0);
    }
}

static void test_copy(void) {
    caldera_process *p = make_proc(0);
    UINT8 buf[8192];
    UINT64 pa, at;
    /* copy_out into the writable stack, spanning its two pages; copy_in reads it back */
    for (int i = 0; i < 6000; ++i) buf[i] = (UINT8)(i * 7);
    UINT64 start = CALDERA_USER_TOP - 6000;
    assert(caldera_process_copy_out(p, start, buf, 6000));
    UINT8 back[6000];
    assert(caldera_process_copy_in(p, back, start, 6000) && memcmp(buf, back, 6000) == 0);
    assert(caldera_pt_translate(&p->pt, start, &pa, &at) && memcmp((void *)(UINTN)pa, buf, 100) == 0);   /* really landed in that page */
    /* refusals: nothing may be transferred */
    memset(back, 0x55, sizeof back);
    assert(!caldera_process_copy_in(p, back, CALDERA_USER_TOP - 8, 16) && back[0] == 0x55);             /* runs off the top */
    assert(!caldera_process_copy_in(p, back, CALDERA_USER_GUARD, 8));                                    /* guard page */
    assert(!caldera_process_copy_in(p, back, 0x08000000, 8));                                            /* kernel device mapping */
    assert(!caldera_process_copy_in(p, back, addr(mem), 8));                                             /* kernel RAM */
    assert(!caldera_process_copy_in(p, back, 0, 8));
    assert(!caldera_process_copy_in(p, back, ~0ULL - 3, 8) && !caldera_process_copy_out(p, ~0ULL, back, 2)); /* wraps */
    assert(!caldera_process_copy_out(p, CALDERA_USER_BASE, back, 8));                                    /* read-only text */
    assert(caldera_process_copy_in(p, back, CALDERA_USER_BASE, 8));                                      /* ...but readable */
    assert(!caldera_process_copy_out(p, CALDERA_USER_TOP - 8, back, 9));                                 /* partly outside: none of it */
    UINT8 chk[8]; assert(caldera_process_copy_in(p, chk, CALDERA_USER_TOP - 8, 8) && memcmp(chk, buf + 6000 - 8, 8) == 0);
    assert(caldera_process_copy_in(p, back, CALDERA_USER_BASE, 0) && caldera_process_copy_out(p, 0xdead0000, back, 0)); /* empty is fine */
    assert(!caldera_process_copy_in(0, back, CALDERA_USER_BASE, 8));
    caldera_process_destroy(p);
}

static void test_shared(void) {
    caldera_process *p = make_proc(CALDERA_CAP_DEBUG); UINT64 pa, at; static UINT8 shared[3 * 4096] __attribute__((aligned(4096)));
    UINT64 spa = (UINT64)(UINTN)shared;
    assert(!caldera_process_map_shared(p, 0x400000, spa, 2) && !caldera_process_map_shared(p, 0x0FFF000, spa, 2) && !caldera_process_map_shared(p, 0x1000800, spa, 2) && !caldera_process_map_shared(p, 0x1000000, spa + 8, 2) &&
           !caldera_process_map_shared(p, 0x1000000, spa, 0) && !caldera_process_map_shared(p, 0x1000000, spa, 4097) && !caldera_process_map_shared(p, 0x3FFFF000, spa, 2) && !caldera_process_map_shared(0, 0x1000000, spa, 1));      /* the image window, unaligned, empty, too big, past 1 GiB */
    assert(caldera_process_map_shared(p, 0x1000000, spa, 3) && caldera_pt_translate(&p->pt, 0x1001234, &pa, &at) && pa == spa + 0x1234 && (at & CALDERA_PT_AP_EL0) && !(at & CALDERA_PT_AP_RO) && (at & CALDERA_PT_UXN));
    UINT8 v[16]; for (int i = 0; i < 16; ++i) v[i] = (UINT8)(0x30 + i);
    assert(caldera_process_copy_out(p, 0x1000ff8, v, 16) && !memcmp(shared + 0xff8, v, 16));                                             /* the process writes, the kernel's buffer changes */
    shared[0x2000] = 0x5A; UINT8 b = 0; assert(caldera_process_copy_in(p, &b, 0x1002000, 1) && b == 0x5A);                                /* and the other way round */
    assert(!caldera_process_copy_in(p, &b, 0x1003000, 1));                                                                             /* one page past the mapping */
    caldera_process_unmap_shared(p, 0x1000000, 3);
    assert(!caldera_process_copy_in(p, &b, 0x1000000, 1) && !caldera_process_copy_out(p, 0x1002000, &b, 1) && !caldera_pt_translate(&p->pt, 0x1001000, &pa, &at));                 /* revoked */
    assert(shared[0x2000] == 0x5A);                                                                                                    /* the memory itself is not touched or freed */
    assert(caldera_process_map_shared(p, 0x1200000, spa, 1) && caldera_process_copy_in(p, &b, 0x1200000, 1));                            /* another window: another 2 MiB block */
    caldera_process_unmap_shared(p, 0x1200000, 1); caldera_process_unmap_shared(0, 0, 1);
    caldera_process_destroy(p);
}

static void test_syscalls(void) {
    caldera_process *p = make_proc(CALDERA_CAP_DEBUG);
    caldera_channel req, rsp;
    caldera_channel_init(&req); caldera_channel_init(&rsp);
    UINT64 a[6] = {0};
    caldera_message m = {7, 8, 9}, r;
    exits = yields = blocks = wakes = 0; block_result = 1;

    assert(caldera_syscall(p, CALDERA_SYS_GETPID, a, &OPS) == (INT64)p->pid);
    assert(caldera_syscall(p, CALDERA_SYS_YIELD, a, &OPS) == 0 && yields == 1);
    assert(caldera_syscall(p, 999, a, &OPS) == CALDERA_E_NOSYS && caldera_syscall(p, 0, a, &OPS) == CALDERA_E_NOSYS);
    {   /* time and sleep */
        UINT64 t[6] = {0};
        assert(caldera_syscall(p, CALDERA_SYS_TIME, t, &OPS) == 12345);
        t[0] = 250; assert(caldera_syscall(p, CALDERA_SYS_SLEEP, t, &OPS) == 0 && last_sleep == 250);
        t[0] = CALDERA_SLEEP_MAX_MS; assert(caldera_syscall(p, CALDERA_SYS_SLEEP, t, &OPS) == 0 && last_sleep == CALDERA_SLEEP_MAX_MS);
        last_sleep = 0; t[0] = CALDERA_SLEEP_MAX_MS + 1; assert(caldera_syscall(p, CALDERA_SYS_SLEEP, t, &OPS) == CALDERA_E_INVAL && last_sleep == 0);
        t[0] = ~0ull; assert(caldera_syscall(p, CALDERA_SYS_SLEEP, t, &OPS) == CALDERA_E_INVAL);
        sleep_ok = 0; t[0] = 5; assert(caldera_syscall(p, CALDERA_SYS_SLEEP, t, &OPS) == CALDERA_E_AGAIN); sleep_ok = 1;      /* a kernel that cannot sleep says so */
        {   /* kill: delegated to the kernel, never on oneself, absent kernel support is reported */
            caldera_sys_ops ko = OPS; ko.kill = 0;
            UINT64 k[6] = { 5 };
            assert(caldera_syscall(p, CALDERA_SYS_KILL, k, &ko) == CALDERA_E_NOSYS);
            assert(caldera_syscall(p, CALDERA_SYS_KILL, k, &OPS) == 1005);
            k[0] = p->pid; assert(caldera_syscall(p, CALDERA_SYS_KILL, k, &OPS) == CALDERA_E_INVAL);
        }
        caldera_sys_ops none = OPS; none.now_ms = 0; none.sleep_ms = 0;
        assert(caldera_syscall(p, CALDERA_SYS_TIME, t, &none) == CALDERA_E_NOSYS && caldera_syscall(p, CALDERA_SYS_SLEEP, t, &none) == CALDERA_E_NOSYS);
    }
    {   /* getrandom: arguments are validated before any randomness is consumed; the kernel's answer reaches user memory only on success */
        UINT64 g[6] = { CALDERA_USER_TOP - 128, 32, 0 }, mem[1]; UINT8 back[40]; (void)mem;
        assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == 32 && rnd_calls == 1 && rnd_flags_seen == 0);
        assert(caldera_process_copy_in(p, back, g[0], 32)); for (int i = 0; i < 32; ++i) assert(back[i] == (UINT8)(0xA0 + i));
        g[2] = CALDERA_GRND_WEAK; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == 32 && rnd_flags_seen == CALDERA_GRND_WEAK);
        g[2] = 2; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == CALDERA_E_INVAL);                   /* unknown flag */
        g[2] = 0; g[1] = CALDERA_GETRANDOM_MAX + 1; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == CALDERA_E_INVAL);
        int calls = rnd_calls;
        g[1] = 8; g[0] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == CALDERA_E_FAULT && rnd_calls == calls);   /* checked first */
        g[0] = CALDERA_USER_TOP - 4; g[1] = 8; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == CALDERA_E_FAULT && rnd_calls == calls);   /* runs off the end */
        g[0] = CALDERA_USER_TOP - 128; g[1] = 0; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == 0);
        UINT8 zero[8] = {0}; assert(caldera_process_copy_out(p, CALDERA_USER_TOP - 64, zero, 8));
        g[0] = CALDERA_USER_TOP - 64; g[1] = 8; rnd_ret = CALDERA_E_NORANDOM;
        assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &OPS) == CALDERA_E_NORANDOM);                           /* the refusal is passed through */
        assert(caldera_process_copy_in(p, back, g[0], 8)); for (int i = 0; i < 8; ++i) assert(back[i] == 0);        /* and nothing was written */
        rnd_ret = 0;
        caldera_sys_ops nr = OPS; nr.getrandom = 0; assert(caldera_syscall(p, CALDERA_SYS_GETRANDOM, g, &nr) == CALDERA_E_NOSYS);
    }
    {   /* CLOCK: anyone may read it; setting needs the TIME right and a source a program is allowed to claim */
        caldera_sys_ops co = OPS; co.clock = f_clock; UINT64 ua = CALDERA_USER_TOP - 768; UINT64 g[6] = { CALDERA_CLOCK_GET, ua, 0 }; UINT32 saved = p->flags;
        p->flags = saved & ~CALDERA_CAP_TIME;
        assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0); caldera_clock_info ci; assert(caldera_process_copy_in(p, &ci, ua, sizeof ci) && ci.seconds == 1796049432ull && ci.micros == 250000 && ci.source == 1);
        g[1] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_FAULT);
        g[0] = CALDERA_CLOCK_SET; g[1] = 1796049432000000ull; g[2] = 3; int calls = ck_calls;
        assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_PERM && ck_calls == calls);                         /* no TIME right: the kernel is not even asked */
        p->flags = saved | CALDERA_CAP_TIME;
        assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0 && ck_set_arg == 1796049432000000ull && ck_set_src == 3);
        g[2] = 2; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0 && ck_set_src == 2);
        g[2] = 1; calls = ck_calls; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);   /* a program may not call its time "RTC" */
        g[2] = 0; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL);
        g[2] = 3; ck_reject = 1; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL); ck_reject = 0;           /* the kernel's plausibility check */
        g[0] = 9; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL);
        /* ADJUST: slew or step; needs the TIME right and a program-claimable source, and refuses absurd corrections before the kernel is asked */
        p->flags = saved & ~CALDERA_CAP_TIME; g[0] = CALDERA_CLOCK_ADJUST; g[1] = (UINT64)(INT64)-5000; g[2] = 2; calls = ck_calls;
        assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_PERM && ck_calls == calls);
        p->flags = saved | CALDERA_CAP_TIME; ck_adjust_ret = 1;
        assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 1 && ck_adjust_arg == -5000 && ck_set_src == 2);                 /* the sign survives; the kernel's answer (1: slewing) is passed back */
        ck_adjust_ret = 0; g[2] = 3; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0 && ck_set_src == 3);               /* 0: stepped */
        ck_adjust_ret = CALDERA_E_INVAL; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL);                /* refused by the kernel */
        calls = ck_calls; g[2] = 1; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);   /* not "RTC" */
        g[2] = 2; g[1] = (UINT64)(86400LL * 1000000 * 365 * 101); assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);   /* a century and a year */
        g[1] = (UINT64)(-(86400LL * 1000000 * 365 * 101)); assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);
        /* INFO: anyone may read it */
        p->flags = saved & ~CALDERA_CAP_TIME; g[0] = CALDERA_CLOCK_INFO; g[1] = ua;
        assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0); caldera_time_info ti; assert(caldera_process_copy_in(p, &ti, ua, sizeof ti) && ti.seconds == 77 && ti.micros == 5 && ti.source == 2 && ti.tai_us == 114000000LL && ti.tai_minus_utc == 37 && ti.utoff == -18000 && ti.flags == 9 && ti.slew_us == -123 && !strcmp(ti.abbr, "EST"));
        g[1] = 0x48000000ULL; calls = ck_calls; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_FAULT && ck_calls == calls);
        /* SETZONE: needs the right, 1..16384 bytes, readable memory; the kernel sees an exact copy */
        { UINT8 blob[300]; for (unsigned i = 0; i < sizeof blob; ++i) blob[i] = (UINT8)(i * 7 + 1); assert(caldera_process_copy_out(p, ua, blob, sizeof blob));
          g[0] = CALDERA_CLOCK_SETZONE; g[1] = ua; g[2] = sizeof blob; calls = ck_calls;
          assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_PERM && ck_calls == calls);
          p->flags = saved | CALDERA_CAP_TIME;
          assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0 && ck_zone_len == sizeof blob && !memcmp(ck_zone_head, blob, 8) && !memcmp(ck_zone_tail, blob + sizeof blob - 8, 8));
          g[2] = 0; calls = ck_calls; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);
          g[2] = CALDERA_ZONE_MAX + 1; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);
          g[2] = 64; g[1] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_FAULT && ck_calls == calls);                  /* the file must be fully readable */
          g[1] = CALDERA_USER_TOP - 32; g[2] = 64; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_FAULT && ck_calls == calls);           /* ...also at its far end */
          g[1] = ua; g[2] = sizeof blob; ck_reject = 1; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL); ck_reject = 0; }          /* the kernel refused the file */
        /* LEAPNOTE */
        g[0] = CALDERA_CLOCK_LEAPNOTE; g[1] = 1; p->flags = saved & ~CALDERA_CAP_TIME; calls = ck_calls; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_PERM && ck_calls == calls);
        p->flags = saved | CALDERA_CAP_TIME; for (UINT64 li = 0; li <= 3; ++li) { g[1] = li; ck_leap = -1; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0 && ck_leap == (int)li); }
        g[1] = 4; calls = ck_calls; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_INVAL && ck_calls == calls);
        /* ZONEAT: anyone; the query is read and the answer written back */
        p->flags = saved & ~CALDERA_CAP_TIME; { caldera_zone_query q = { 123456789, 0, 0, "" }; assert(caldera_process_copy_out(p, ua, &q, sizeof q)); g[0] = CALDERA_CLOCK_ZONEAT; g[1] = ua;
          assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == 0 && caldera_process_copy_in(p, &q, ua, sizeof q) && q.utoff == 789 && q.isdst == 1 && !strcmp(q.abbr, "TST"));
          g[1] = 0x48000000ULL; calls = ck_calls; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &co) == CALDERA_E_FAULT && ck_calls == calls); }
        p->flags = saved | CALDERA_CAP_TIME;
        caldera_sys_ops nc = OPS; nc.clock = 0; g[0] = CALDERA_CLOCK_GET; g[1] = ua; assert(caldera_syscall(p, CALDERA_SYS_CLOCK, g, &nc) == CALDERA_E_NOSYS);
        p->flags = saved;
    }
    {   /* SYSINFO: the version fields come from the syscall layer, the rest from the kernel; PROCINFO enumerates and reports the end as 0 */
        caldera_sys_ops so = OPS; so.sysinfo = f_sysinfo; so.procinfo = f_procinfo; UINT64 ua = CALDERA_USER_TOP - 512; caldera_sysinfo si; caldera_procinfo pi;
        UINT64 g[6] = { CALDERA_SYSINFO_INFO, 0, ua };
        assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == 0 && caldera_process_copy_in(p, &si, ua, sizeof si) && si.abi_version == CALDERA_ABI_VERSION && si.syscall_max == CALDERA_SYSCALL_MAX && si.uptime_ms == 123456 && si.mem_total == 1000 && si.procs_used == 2 && si.cpus == 1);
        { int c0 = si_calls; g[2] = 0x48000000; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == CALDERA_E_FAULT && si_calls == c0); }          /* a bad buffer is refused before the kernel does any work */
        g[2] = CALDERA_USER_TOP - 8; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == CALDERA_E_FAULT);                                  /* the whole struct must fit */
        g[2] = ua; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, (caldera_sys_ops *)&OPS) == CALDERA_E_NOSYS);
        g[0] = CALDERA_SYSINFO_PROC; g[1] = 1; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == 1 && caldera_process_copy_in(p, &pi, ua, sizeof pi) && pi.pid == 51 && !strcmp(pi.name, "second"));
        g[1] = 2; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == 0);                                                                    /* past the end */
        g[1] = 0x100000001ull; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == 0);                                                      /* an index that does not fit 32 bits is past the end, not index 1 */
        { int c0 = pi_calls; g[1] = 0; g[2] = 0x48000000; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == CALDERA_E_FAULT && pi_calls == c0); }
        g[2] = ua; so.procinfo = 0; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == CALDERA_E_NOSYS);
        g[0] = 9; assert(caldera_syscall(p, CALDERA_SYS_SYSINFO, g, &so) == CALDERA_E_INVAL);
    }
    {   /* WINDOW: needs the GUI right; the arguments reach the window service untouched; no service: E_NOSYS */
        caldera_sys_ops wo = OPS; wo.window = f_window; UINT64 g[6] = { CALDERA_WIN_PRESENT, 11, 22, 33 }; UINT32 saved = p->flags; int calls = win_calls;
        p->flags = saved & ~CALDERA_CAP_GUI; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, g, &wo) == CALDERA_E_PERM && win_calls == calls);
        p->flags = saved | CALDERA_CAP_GUI; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, g, &wo) == 7 && win_args[0] == CALDERA_WIN_PRESENT && win_args[1] == 11 && win_args[2] == 22 && win_args[3] == 33);
        assert(caldera_syscall(p, CALDERA_SYS_WINDOW, g, (caldera_sys_ops *)&OPS) == CALDERA_E_NOSYS);
        /* reading the screen has its own right: the window right is neither needed nor enough */
        { UINT64 sn[6] = { CALDERA_WIN_SNAPSHOT, 0, 0, 0 }, rd[6] = { CALDERA_WIN_READ, 3, 4, 0x500000 - 64 }; int c0 = win_calls;
          p->flags = (saved | CALDERA_CAP_GUI) & ~CALDERA_CAP_SCREEN; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, sn, &wo) == CALDERA_E_PERM && caldera_syscall(p, CALDERA_SYS_WINDOW, rd, &wo) == CALDERA_E_PERM && win_calls == c0);
          p->flags = (saved & ~CALDERA_CAP_GUI) | CALDERA_CAP_SCREEN; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, sn, &wo) == 7 && win_args[0] == CALDERA_WIN_SNAPSHOT && caldera_syscall(p, CALDERA_SYS_WINDOW, rd, &wo) == 7 && win_args[0] == CALDERA_WIN_READ && win_args[1] == 3 && win_args[2] == 4 && win_args[3] == 0x500000 - 64);
          p->flags = (saved & ~(CALDERA_CAP_GUI | CALDERA_CAP_SCREEN)); assert(caldera_syscall(p, CALDERA_SYS_WINDOW, sn, &wo) == CALDERA_E_PERM);
          p->flags = (saved & ~CALDERA_CAP_SCREEN) | CALDERA_CAP_GUI; UINT64 other[6] = { CALDERA_WIN_PRESENT, 11, 22, 33 }; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, other, &wo) == 7);       /* the other operations still need only the window right */
          p->flags = saved | CALDERA_CAP_GUI; }
        /* EVENT with a wait: polled until something arrives or the time is up; a kill (sleep refused) ends the wait */
        { UINT64 e[6] = { CALDERA_WIN_EVENT, 5, 6, 250 }; wo.now_ms = p_now; wo.sleep_ms = p_sleep; win_ret_after = 3; pclock = 1000; psleeps = 0; pbreak_after = -1; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, e, &wo) == 7 && psleeps == 2 && win_args[3] == 0);   /* the service is asked without a wait, three times */
          win_ret_after = 1000000; pclock = 1000; psleeps = 0; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, e, &wo) == 0 && pclock >= 1250 && pclock <= 1260);
          e[3] = 10000000; pclock = 0; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, e, &wo) == 0 && pclock >= 60000 && pclock <= 60010);                                                                    /* capped at a minute */
          win_ret_after = 1000000; e[3] = 250; psleeps = 0; pbreak_after = 2; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, e, &wo) == CALDERA_E_AGAIN); pbreak_after = -1;
          e[3] = 0; win_ret_after = 1000000; int c0 = win_calls; assert(caldera_syscall(p, CALDERA_SYS_WINDOW, e, &wo) == 0 && win_calls == c0 + 1); }
        p->flags = saved;
    }
    {   /* BOOTSLOT: only a process with the boot right may touch the kernel slots; arguments are validated before the kernel acts */
        caldera_sys_ops bo = OPS; bo.bootslot = f_bootslot;
        UINT64 ua = CALDERA_USER_TOP - 512; UINT64 g[6] = { CALDERA_BOOT_STATUS, ua, 0 };
        UINT32 saved = p->flags;
        p->flags = saved & ~CALDERA_CAP_BOOT; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == CALDERA_E_PERM && bs_calls == 0);           /* no right: refused before anything runs */
        p->flags = saved | CALDERA_CAP_BOOT; bs_ret = 0;
        assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == 0 && bs_calls == 1 && bs_op == CALDERA_BOOT_STATUS);
        caldera_bootslot_status st; assert(caldera_process_copy_in(p, &st, ua, sizeof st) && st.esp_available == 1 && st.running == 'B' && st.trial == 'B' && st.tries == 2);
        g[1] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == CALDERA_E_FAULT);                                           /* a kernel pointer for the result */
        const char *path = "/UPDATE/KERNEL.NEW"; assert(caldera_process_copy_out(p, ua + 64, path, strlen(path) + 1));
        g[0] = CALDERA_BOOT_STAGE; g[1] = ua + 64; g[2] = 3; bs_ret = 'B'; int calls = bs_calls;
        assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == 'B' && bs_calls == calls + 1 && bs_op == CALDERA_BOOT_STAGE && bs_arg == 3 && !strcmp(bs_path, path));
        g[2] = 0; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == CALDERA_E_INVAL); g[2] = 10; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == CALDERA_E_INVAL);   /* 1..9 trial boots */
        g[2] = 3; g[1] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == CALDERA_E_FAULT);
        g[0] = CALDERA_BOOT_CONFIRM; bs_ret = 1; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == 1 && bs_op == CALDERA_BOOT_CONFIRM);
        g[0] = 9; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &bo) == CALDERA_E_INVAL);
        caldera_sys_ops nb = OPS; nb.bootslot = 0; g[0] = CALDERA_BOOT_STATUS; assert(caldera_syscall(p, CALDERA_SYS_BOOTSLOT, g, &nb) == CALDERA_E_NOSYS);
        p->flags = saved;
    }
    {   /* INSTALL: erasing a disk needs its own right; arguments are validated before the kernel acts */
        caldera_sys_ops io = OPS; io.install = f_install; UINT64 ua = CALDERA_USER_TOP - 512; UINT64 g[6] = { CALDERA_INSTALL_LIST, 0, ua }; UINT32 saved = p->flags;
        p->flags = saved & ~CALDERA_CAP_INSTALL; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_PERM && in_calls == 0);
        g[0] = CALDERA_INSTALL_START; g[1] = 0; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_PERM && in_calls == 0);      /* START is refused without the right too */
        p->flags = saved | CALDERA_CAP_INSTALL; in_ret = 0; g[0] = CALDERA_INSTALL_LIST;
        assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == 0 && in_calls == 1 && in_op == CALDERA_INSTALL_LIST);
        { caldera_install_disks d; assert(caldera_process_copy_in(p, &d, ua, sizeof d) && d.count == 1 && d.disk[0].index == 7 && d.disk[0].mib == 128 && d.disk[0].sectors == 262144); }
        g[2] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_FAULT && in_calls == 1);                    /* a kernel pointer for the answer */
        g[2] = CALDERA_USER_TOP - 8; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_FAULT);                              /* the whole structure must fit */
        g[0] = CALDERA_INSTALL_START; g[1] = 2; in_ret = 0; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == 0 && in_op == CALDERA_INSTALL_START && in_arg == 2);
        g[1] = CALDERA_INSTALL_MAX_DISKS; { int c = in_calls; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_INVAL && in_calls == c); }       /* an index outside the list */
        g[1] = 1; in_ret = CALDERA_E_AGAIN; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_AGAIN);                       /* the kernel's refusal is passed on */
        g[0] = CALDERA_INSTALL_STATUS; g[2] = ua + 128; in_ret = 0; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == 0 && in_op == CALDERA_INSTALL_STATUS);
        { caldera_install_status st; assert(caldera_process_copy_in(p, &st, ua + 128, sizeof st) && st.state == 1 && st.stage == 6 && st.files == 12 && st.dirs == 3 && st.bytes == 4096 && st.error == -6 && st.failed[0] == '/'); }
        { int c = in_calls; g[2] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_FAULT && in_calls == c); }       /* refused before the kernel acts */
        g[2] = ua + 128; in_ret = CALDERA_E_IO; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_IO);                          /* a kernel error is returned as it is, and nothing is copied out */
        g[0] = CALDERA_INSTALL_LIST; g[2] = ua; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_IO); in_ret = 0;
        g[0] = 9; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &io) == CALDERA_E_INVAL);
        caldera_sys_ops no = OPS; no.install = 0; g[0] = CALDERA_INSTALL_LIST; g[2] = ua; assert(caldera_syscall(p, CALDERA_SYS_INSTALL, g, &no) == CALDERA_E_NOSYS);
        p->flags = saved;
    }
    {   /* poll: validation, immediate answers, timeouts and waiting for a pipe */
        caldera_sys_ops po = OPS; po.now_ms = p_now; po.sleep_ms = p_sleep;
        int pp[2]; assert(caldera_vfs_make_pipe(&test_vfs, &p->fds, pp) == 0);
        UINT64 ua = CALDERA_USER_TOP - 256;
        caldera_pollfd f[3] = { { pp[0], CALDERA_POLLIN, 77 }, { pp[1], CALDERA_POLLOUT, 77 }, { -1, CALDERA_POLLIN, 77 } };
        UINT64 g[6] = { ua, 3, 0 };
        assert(caldera_process_copy_out(p, ua, f, sizeof f));
        assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == 1);                                        /* only the write end is ready */
        caldera_pollfd r[3]; assert(caldera_process_copy_in(p, r, ua, sizeof r));
        assert(r[0].revents == 0 && r[1].revents == CALDERA_POLLOUT && r[2].revents == 0 && r[0].fd == pp[0]);
        pclock = 1000; psleeps = 0; g[2] = 50; f[1].fd = -1; assert(caldera_process_copy_out(p, ua, f, sizeof f));
        assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == 0 && pclock >= 1050 && pclock < 1060 && psleeps >= 49);   /* times out after about 50 ms */
        const void *k; assert(caldera_vfs_write(&test_vfs, &p->fds, pp[1], "x", 1, &k) == 1);
        pclock = 0; g[2] = (UINT64)-1; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == 1 && pclock == 0);   /* ready at once, no waiting */
        caldera_vfs_read(&test_vfs, &p->fds, pp[0], r, 1, &k);
        pbreak_after = 3; psleeps = 0; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == CALDERA_E_AGAIN); pbreak_after = -1;   /* an infinite wait the kernel abandons */
        g[2] = CALDERA_SLEEP_MAX_MS + 1; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == CALDERA_E_INVAL);
        g[2] = 0; g[1] = CALDERA_MAX_FDS + 1; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == CALDERA_E_INVAL);
        g[1] = 3; g[0] = 0x48000000ULL; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == CALDERA_E_FAULT);
        g[0] = CALDERA_USER_TOP - 8; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == CALDERA_E_FAULT);     /* runs off the end */
        g[0] = ua; g[1] = 0; g[2] = 0; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == 0);                  /* nothing to watch */
        caldera_pollfd bad = { 14, CALDERA_POLLIN, 0 }; g[1] = 1; assert(caldera_process_copy_out(p, ua, &bad, sizeof bad));
        assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &po) == 1 && (caldera_process_copy_in(p, &bad, ua, sizeof bad), bad.revents == CALDERA_POLLNVAL));
        caldera_sys_ops nsl = po; nsl.sleep_ms = 0; g[2] = 5; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &nsl) == CALDERA_E_NOSYS);
        caldera_sys_ops nov = po; nov.vfs = 0; assert(caldera_syscall(p, CALDERA_SYS_POLL, g, &nov) == CALDERA_E_NOSYS);
        caldera_vfs_close(&test_vfs, &p->fds, pp[0]); caldera_vfs_close(&test_vfs, &p->fds, pp[1]);
    }
    assert(caldera_syscall(0, 1, a, &OPS) == CALDERA_E_INVAL && caldera_syscall(p, 1, 0, &OPS) == CALDERA_E_INVAL && caldera_syscall(p, 1, a, 0) == CALDERA_E_INVAL);

    /* capabilities: grant validation, then rights are enforced per handle */
    assert(!caldera_process_grant(p, 8, &req, CALDERA_RIGHT_SEND) && !caldera_process_grant(p, 0, 0, CALDERA_RIGHT_SEND));
    assert(!caldera_process_grant(p, 0, &req, 0) && !caldera_process_grant(p, 0, &req, 4) && !caldera_process_grant(0, 0, &req, 1));
    assert(caldera_process_grant(p, 0, &req, CALDERA_RIGHT_SEND) && caldera_process_grant(p, 1, &rsp, CALDERA_RIGHT_RECV));
    UINT64 buf = CALDERA_USER_TOP - 64;                       /* a writable user buffer */
    assert(caldera_process_copy_out(p, buf, &m, sizeof m));
    a[0] = 5; a[1] = buf;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_BADHANDLE);   /* empty slot */
    a[0] = 99;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_BADHANDLE);   /* out of range */
    a[0] = 1;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_PERM);        /* recv-only handle */
    a[0] = 0;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == CALDERA_E_PERM);        /* send-only handle */

    /* send: bad pointers are refused, nothing is queued; a good one wakes waiters */
    a[1] = 0x48000000;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_FAULT && req.count == 0 && wakes == 0);
    a[1] = CALDERA_USER_GUARD;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_FAULT);
    a[1] = CALDERA_USER_TOP - 8;                              /* message would run off the end */
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_FAULT);
    a[1] = buf;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == 0 && req.count == 1 && wakes == 1);
    assert(caldera_channel_receive(&req, &r) == 1 && r.type == 7 && r.value == 8 && r.request == 9);
    for (int i = 0; i < 8; ++i) assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == 0);
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_SEND, a, &OPS) == CALDERA_E_AGAIN && req.count == 8);  /* full */

    /* recv: buffer is checked before a message is consumed; empty vs wait vs flags */
    a[0] = 1; a[2] = 0;
    a[1] = CALDERA_USER_BASE;                                 /* read-only memory is not a valid receive buffer */
    caldera_channel_send(&rsp, &m);
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == CALDERA_E_FAULT && rsp.count == 1);  /* message kept */
    a[1] = 0x40000000;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == CALDERA_E_FAULT && rsp.count == 1);
    a[1] = buf; a[2] = 2;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == CALDERA_E_INVAL && rsp.count == 1);  /* unknown flag */
    a[2] = 0;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == 0 && rsp.count == 0);
    caldera_message got; assert(caldera_process_copy_in(p, &got, buf, sizeof got) && got.value == 8 && got.request == 9);
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == CALDERA_E_AGAIN && blocks == 0);     /* empty, no wait */
    a[2] = CALDERA_RECV_WAIT; block_result = 0;
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == CALDERA_E_AGAIN && blocks == 1);     /* cannot block: no spin */
    block_result = 1; inject_into = &rsp; inject_msg = (caldera_message){4, 5, 6};
    assert(caldera_syscall(p, CALDERA_SYS_CHAN_RECV, a, &OPS) == 0 && blocks == 2);                   /* slept, woken, got it */
    assert(caldera_process_copy_in(p, &got, buf, sizeof got) && got.type == 4 && got.value == 5 && got.request == 6);

    /* debug print: capability, length, pointer, and sanitising */
    const char text[] = "hi\x1b[31m\n";
    assert(caldera_process_copy_out(p, buf, text, sizeof text - 1));
    a[0] = buf; a[1] = sizeof text - 1;
    assert(caldera_syscall(p, CALDERA_SYS_DEBUG_PRINT, a, &OPS) == 0 && console_len == 8 && memcmp(console_buf, "hi?[31m\n", 8) == 0);   /* ESC became ? */
    a[1] = CALDERA_DEBUG_MAX + 1;
    assert(caldera_syscall(p, CALDERA_SYS_DEBUG_PRINT, a, &OPS) == CALDERA_E_INVAL);
    a[0] = 0x40000000; a[1] = 4;
    assert(caldera_syscall(p, CALDERA_SYS_DEBUG_PRINT, a, &OPS) == CALDERA_E_FAULT);
    p->flags = 0; a[0] = buf; a[1] = 2;
    assert(caldera_syscall(p, CALDERA_SYS_DEBUG_PRINT, a, &OPS) == CALDERA_E_PERM);                   /* no capability */

    /* exit records the code and state */
    a[0] = (UINT64)-7;
    assert(caldera_syscall(p, CALDERA_SYS_EXIT, a, &OPS) == 0 && p->state == PROC_EXITED && p->exit_code == -7 && exits == 1);
    caldera_process_destroy(p);
}

/* ---- processes from ELF files ---- */
static void e16(UINT8 *p, UINT32 v) { p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); }
static void e32(UINT8 *p, UINT32 v) { for (int i = 0; i < 4; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static void e64(UINT8 *p, UINT64 v) { for (int i = 0; i < 8; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static UINT8 elf_file[4096 * 8];
/* text (RX, 5000 bytes = 2 pages) at the base, rodata (R, 16 bytes) next, data (RW, 100 bytes + bss to 9000 = 3 pages) after. */
static UINT64 make_elf(void) {
    memset(elf_file, 0, sizeof elf_file);
    memcpy(elf_file, "\x7f" "ELF", 4); elf_file[4] = 2; elf_file[5] = 1; elf_file[6] = 1;
    e16(elf_file + 16, 2); e16(elf_file + 18, 183); e32(elf_file + 20, 1);
    e64(elf_file + 24, CALDERA_USER_BASE + 0x10); e64(elf_file + 32, 64); e16(elf_file + 52, 64); e16(elf_file + 54, 56); e16(elf_file + 56, 3);
    struct { UINT32 flags; UINT64 off, va, filesz, memsz; } seg[3] = {
        { ELF_PF_R | ELF_PF_X, 4096, CALDERA_USER_BASE, 5000, 5000 },
        { ELF_PF_R, 4096 * 3, CALDERA_USER_BASE + 0x2000, 16, 16 },
        { ELF_PF_R | ELF_PF_W, 4096 * 4, CALDERA_USER_BASE + 0x3000, 100, 9000 } };
    for (int i = 0; i < 3; ++i) {
        UINT8 *ph = elf_file + 64 + 56 * i;
        e32(ph, 1); e32(ph + 4, seg[i].flags); e64(ph + 8, seg[i].off); e64(ph + 16, seg[i].va); e64(ph + 24, seg[i].va);
        e64(ph + 32, seg[i].filesz); e64(ph + 40, seg[i].memsz); e64(ph + 48, 4096);
    }
    for (int i = 0; i < 5000; ++i) elf_file[4096 + i] = (UINT8)(i * 3 + 1);
    for (int i = 0; i < 16; ++i) elf_file[4096 * 3 + i] = (UINT8)(0xC0 + i);
    for (int i = 0; i < 100; ++i) elf_file[4096 * 4 + i] = (UINT8)(0x50 + i);
    return 4096 * 5;
}

static void test_spawn_wait(void) {
    static caldera_process p;
    UINT64 size = make_elf(), a[6] = {0};
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, CALDERA_CAP_SPAWN | CALDERA_CAP_DEBUG));
    UINT64 str = CALDERA_USER_TOP - 256;
    assert(caldera_process_copy_out(&p, str, "/BIN/HELLO\0", 11));
    /* spawn: capability, path, and the rule that a child cannot gain rights */
    a[0] = str; a[1] = 0; a[2] = CALDERA_CAP_SPAWN | CALDERA_CAP_DEBUG;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == 42 && !strcmp(spawned_path, "/BIN/HELLO") && spawned_argc == 0 && spawned_args_len == 0 && spawned_caps == (CALDERA_CAP_SPAWN | CALDERA_CAP_DEBUG));
    /* argv: a NULL-terminated array of pointers to strings in the caller's memory */
    UINT64 sa = CALDERA_USER_TOP - 512, ap = CALDERA_USER_TOP - 128;
    assert(caldera_process_copy_out(&p, sa, "prog\0hello world\0", 17));
    UINT64 ptrs[3] = { sa, sa + 5, 0 };
    assert(caldera_process_copy_out(&p, ap, ptrs, sizeof ptrs));
    a[1] = ap;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == 42 && spawned_argc == 2 && spawned_args_len == 17 && !memcmp(spawned_args, "prog\0hello world\0", 17));
    ptrs[0] = 0x48000000; assert(caldera_process_copy_out(&p, ap, ptrs, sizeof ptrs));              /* an argument pointer into the kernel */
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_FAULT);
    ptrs[0] = sa; assert(caldera_process_copy_out(&p, ap, ptrs, sizeof ptrs));
    a[1] = 0x48000000; assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_FAULT);  /* the array itself in the kernel */
    a[1] = CALDERA_USER_TOP - 8; assert(caldera_process_copy_out(&p, CALDERA_USER_TOP - 8, (UINT64[]){ sa }, 8));
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_FAULT);                      /* the array runs off the end: no terminator */
    a[1] = ap; UINT64 many[20]; for (int i = 0; i < 20; ++i) many[i] = sa; many[19] = 0;
    assert(caldera_process_copy_out(&p, CALDERA_USER_TOP - 900, many, 160)); a[1] = CALDERA_USER_TOP - 900;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_INVAL);                      /* more than 16 arguments */
    a[1] = 0;
    p.flags = CALDERA_CAP_SPAWN; a[2] = 0xFFFFFFFFu;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == 42 && spawned_caps == CALDERA_CAP_SPAWN);   /* asked for everything, got only what the parent has */
    p.flags = 0; int calls = spawn_calls;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_PERM && spawn_calls == calls);     /* no spawn capability */
    p.flags = CALDERA_CAP_SPAWN;
    a[0] = 0x48000000; assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_FAULT);        /* kernel memory as the path */
    a[0] = 0; assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_FAULT);
    assert(caldera_process_copy_out(&p, str, "relative\0", 9)); a[0] = str;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == 42 && !strcmp(spawned_path, "/relative"));    /* relative to the working directory */
    assert(caldera_process_copy_out(&p, str, "\0", 1)); assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_INVAL);   /* an empty path is invalid */
    UINT8 longpath[200]; memset(longpath, 'a', sizeof longpath); longpath[0] = '/';
    assert(caldera_process_copy_out(&p, str, longpath, 150)); assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_NAMETOOLONG);   /* no NUL within the limit */
    assert(caldera_process_copy_out(&p, CALDERA_USER_TOP - 4, "/ab\0", 4)); a[0] = CALDERA_USER_TOP - 4;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == 42);                                         /* a string ending exactly at the end of memory */
    a[0] = CALDERA_USER_TOP - 3; assert(caldera_process_copy_out(&p, CALDERA_USER_TOP - 3, "/ab", 3));
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_FAULT);                            /* unterminated: runs off the end */
    assert(caldera_process_copy_out(&p, str, "/MISSING\0", 9)); a[0] = str;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &OPS) == CALDERA_E_NOENT);                            /* the kernel's error passes through */

    /* wait: output checked first, unknown pid, sleeping until the child finishes, exited vs faulted */
    UINT64 out = CALDERA_USER_TOP - 64;
    caldera_sys_ops W = OPS; W.block = f_wait_block;              /* a block callback that checks the wait key and lets the child finish on the 2nd sleep */
    a[0] = 42; a[1] = 0x48000000; assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &OPS) == CALDERA_E_FAULT);
    a[1] = CALDERA_USER_BASE; assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &OPS) == CALDERA_E_FAULT);   /* read-only memory */
    a[1] = out; a[0] = 99; assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &W) == CALDERA_E_NOCHILD);
    a[0] = 42; wait_state = 0; wait_blocks = 0;
    assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &W) == 0 && wait_blocks == 2);                       /* slept twice, then the child was done */
    INT64 st = 0; assert(caldera_process_copy_in(&p, &st, out, sizeof st) && st == 7);
    wait_state = 2; assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &W) == 1);                           /* killed by a fault */
    assert(caldera_process_copy_in(&p, &st, out, sizeof st) && st == 0x92000045);
    caldera_sys_ops no_block = OPS; no_block.block = 0; wait_state = 0;
    assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &no_block) == CALDERA_E_AGAIN);                        /* cannot sleep: report, don't spin */
    caldera_sys_ops none = OPS; none.spawn = 0; none.wait = 0;
    assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, a, &none) == CALDERA_E_NOSYS);                          /* a kernel without a process table */
    assert(caldera_syscall(&p, CALDERA_SYS_WAIT, a, &none) == CALDERA_E_NOSYS);
    caldera_process_destroy(&p);
}

/* ---- file, directory and pipe system calls ---- */
typedef struct { char path[64]; int used, is_dir; UINT8 data[9000]; UINT32 size; } fnode;
static fnode fnodes[8];
static fnode *ff(const char *p) { for (int i = 0; i < 8; ++i) if (fnodes[i].used && !strcmp(fnodes[i].path, p)) return &fnodes[i]; return 0; }
static int fk_stat(void *c, const char *p, caldera_vfs_stat *st) { (void)c; if (!strcmp(p, "/")) { st->size = 0; st->is_dir = 1; return 0; } fnode *n = ff(p); if (!n) return CALDERA_E_NOENT; st->size = n->size; st->is_dir = n->is_dir; st->mtime = 1700000000; st->ctime = 1600000000; return 0; }
static int fk_read(void *c, const char *p, UINT64 o, void *b, UINT32 l, UINT32 *d) { (void)c; fnode *n = ff(p); *d = 0; if (!n) return CALDERA_E_NOENT; if (o >= n->size) return 0; UINT32 k = n->size - (UINT32)o < l ? n->size - (UINT32)o : l; memcpy(b, n->data + o, k); *d = k; return 0; }
static int fk_write(void *c, const char *p, UINT64 o, const void *b, UINT32 l, UINT32 *d) { (void)c; fnode *n = ff(p); if (!n) return CALDERA_E_NOENT; if (o + l > sizeof n->data) return CALDERA_E_NOSPC; if (o > n->size) memset(n->data + n->size, 0, o - n->size); memcpy(n->data + o, b, l); if (o + l > n->size) n->size = (UINT32)(o + l); *d = l; return 0; }
static int fk_create(void *c, const char *p) { (void)c; fnode *n = ff(p); if (n) { n->size = 0; return 0; } for (int i = 0; i < 8; ++i) if (!fnodes[i].used) { fnodes[i].used = 1; fnodes[i].is_dir = 0; fnodes[i].size = 0; strcpy(fnodes[i].path, p); return 0; } return CALDERA_E_NOSPC; }
static int fk_mkdir(void *c, const char *p) { int r = fk_create(c, p); if (!r) ff(p)->is_dir = 1; return r; }
static int fk_remove(void *c, const char *p) { (void)c; fnode *n = ff(p); if (!n) return CALDERA_E_NOENT; n->used = 0; return 0; }
static int fk_readdir(void *c, const char *d, UINT32 i, caldera_vfs_dirent *o) { (void)c; (void)d; UINT32 k = 0; for (int j = 0; j < 8; ++j) if (fnodes[j].used && strchr(fnodes[j].path + 1, '/') == 0) { if (k++ == i) { strcpy(o->name, fnodes[j].path + 1); o->size = fnodes[j].size; o->is_dir = fnodes[j].is_dir; o->mtime = 1700000002; return 1; } } return 0; }
static int fk_rename(void *c, const char *a, const char *b) { (void)c; fnode *n = ff(a); if (!n) return CALDERA_E_NOENT; if (ff(b)) return CALDERA_E_EXIST; if (strlen(b) >= sizeof n->path) return CALDERA_E_NAMETOOLONG; strcpy(n->path, b); return 0; }
static int fk_console_len; static char fk_console[512];
static void fk_console_write(void *c, const char *t, UINT32 n) { (void)c; memcpy(fk_console + fk_console_len, t, n); fk_console_len += (int)n; }
static void fk_wake(void *c, const void *k) { (void)c; (void)k; }

/* "Another task" for the blocking tests: when the process goes to sleep, this runs and does what the sleeper is waiting for. */
static caldera_process *io_proc; static int io_pipe_r, io_pipe_w, io_blocks; static int io_mode;   /* 1: supply data, 2: drain the pipe, 3: close the writer */
static int io_block(const void *key) {
    (void)key; ++io_blocks;
    if (io_mode == 1) { const void *k = 0; char c = 'Z'; (void)k; caldera_vfs_write(&test_vfs, &io_proc->fds, io_pipe_w, &c, 1, &k); }
    else if (io_mode == 2) { static char sink[5000]; const void *k = 0; caldera_vfs_read(&test_vfs, &io_proc->fds, io_pipe_r, sink, sizeof sink, &k); }
    else if (io_mode == 3) caldera_vfs_close(&test_vfs, &io_proc->fds, io_pipe_w);
    return 1;
}

static void test_file_syscalls(void) {
    static caldera_process p;
    UINT64 size = make_elf();
    memset(fnodes, 0, sizeof fnodes);
    caldera_vfs_ops fops = { 0, fk_stat, fk_read, fk_write, fk_create, fk_mkdir, fk_remove, fk_readdir, fk_rename };
    caldera_vfs_init(&test_vfs, &fops, fk_console_write, fk_wake, 0);
    fk_console_len = 0;
    strcpy(fnodes[0].path, "/f"); fnodes[0].used = 1; fnodes[0].size = 7000; for (int i = 0; i < 7000; ++i) fnodes[0].data[i] = (UINT8)(i * 13 + 5);
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, 0));
    assert(caldera_fdtable_std(&test_vfs, &p.fds) == 0);
    io_proc = &p;
    caldera_sys_ops W = OPS; W.block = io_block;
    UINT64 pathva = CALDERA_USER_TOP - 128, buf = CALDERA_USER_STACK_BASE;            /* a 6000-byte buffer spanning both stack pages; paths and results live in the top 2 KiB */
    #define PUTPATH(s) assert(caldera_process_copy_out(&p, pathva, s, (UINT32)strlen(s) + 1))
    #define SC(nr, ...) ({ UINT64 _a[6] = { __VA_ARGS__ }; caldera_syscall(&p, nr, _a, &W); })

    /* standard descriptors: stdout reaches the console, a bad buffer is a fault, nothing is written */
    assert(caldera_process_copy_out(&p, buf, "hello\n", 6));
    assert(SC(CALDERA_SYS_WRITE, 1, buf, 6) == 6 && fk_console_len == 6 && !memcmp(fk_console, "hello\n", 6));
    assert(SC(CALDERA_SYS_WRITE, 1, 0x48000000, 6) == CALDERA_E_FAULT && SC(CALDERA_SYS_WRITE, 1, CALDERA_USER_GUARD, 8) == CALDERA_E_FAULT && fk_console_len == 6);
    assert(SC(CALDERA_SYS_WRITE, 1, CALDERA_USER_TOP - 4, 8) == CALDERA_E_FAULT && fk_console_len == 6);   /* partly outside user memory: refused up front */
    assert(SC(CALDERA_SYS_READ, 0, buf, 10) == 0);                                    /* stdin: end of file */
    assert(SC(CALDERA_SYS_WRITE, 77, buf, 1) == CALDERA_E_BADHANDLE && SC(CALDERA_SYS_CLOSE, 77) == CALDERA_E_BADHANDLE);

    /* read a file larger than the 512-byte bounce chunk into a buffer that spans two pages */
    PUTPATH("/f");
    int fd = (int)SC(CALDERA_SYS_OPEN, pathva, CALDERA_O_RDONLY);
    assert(fd == 3);
    assert(SC(CALDERA_SYS_READ, fd, 0x48000000, 100) == CALDERA_E_FAULT && SC(CALDERA_SYS_LSEEK, fd, 0, CALDERA_SEEK_CUR) == 0);   /* a bad buffer consumes nothing */
    assert(SC(CALDERA_SYS_READ, fd, CALDERA_USER_BASE, 100) == CALDERA_E_FAULT && SC(CALDERA_SYS_LSEEK, fd, 0, CALDERA_SEEK_CUR) == 0);   /* read-only memory too */
    UINT8 got[6000];
    assert(SC(CALDERA_SYS_READ, fd, buf, 6000) == 6000 && caldera_process_copy_in(&p, got, buf, 6000));
    for (int i = 0; i < 6000; ++i) assert(got[i] == (UINT8)(i * 13 + 5));
    assert(SC(CALDERA_SYS_READ, fd, buf, 6000) == 1000 && caldera_process_copy_in(&p, got, buf, 1000));   /* a short read at the end of the file */
    for (int i = 0; i < 1000; ++i) assert(got[i] == (UINT8)((6000 + i) * 13 + 5));
    assert(SC(CALDERA_SYS_READ, fd, buf, 100) == 0);                                  /* and then end of file */
    assert(SC(CALDERA_SYS_LSEEK, fd, 6990, CALDERA_SEEK_SET) == 6990 && SC(CALDERA_SYS_READ, fd, buf, 100) == 10);
    caldera_user_stat st; UINT64 stva = CALDERA_USER_TOP - 64;
    assert(SC(CALDERA_SYS_FSTAT, fd, stva) == 0 && caldera_process_copy_in(&p, &st, stva, sizeof st) && st.size == 7000 && !st.is_dir);
    assert(SC(CALDERA_SYS_STAT, pathva, 0x48000000) == CALDERA_E_FAULT);              /* output checked before anything is looked up */
    assert(SC(CALDERA_SYS_STAT, pathva, stva) == 0 && SC(CALDERA_SYS_CLOSE, fd) == 0 && SC(CALDERA_SYS_READ, fd, buf, 1) == CALDERA_E_BADHANDLE);
    PUTPATH("/missing"); assert(SC(CALDERA_SYS_OPEN, pathva, CALDERA_O_RDONLY) == CALDERA_E_NOENT && SC(CALDERA_SYS_STAT, pathva, stva) == CALDERA_E_NOENT);
    assert(SC(CALDERA_SYS_OPEN, 0x48000000, 0) == CALDERA_E_FAULT);                   /* a path in kernel memory */
    UINT8 junk[128]; memset(junk, 'a', sizeof junk); junk[0] = '/'; assert(caldera_process_copy_out(&p, pathva - 0, junk, 128));
    assert(SC(CALDERA_SYS_OPEN, pathva, 0) == CALDERA_E_NAMETOOLONG);                 /* unterminated within the limit */

    /* write: create, write across chunk and page boundaries, append, read back */
    for (int i = 0; i < 6000; ++i) got[i] = (UINT8)(i * 3 + 1);
    assert(caldera_process_copy_out(&p, buf, got, 6000));
    PUTPATH("/g");
    fd = (int)SC(CALDERA_SYS_OPEN, pathva, CALDERA_O_CREAT | CALDERA_O_RDWR);
    assert(fd >= 0 && SC(CALDERA_SYS_WRITE, fd, buf, 6000) == 6000 && ff("/g")->size == 6000 && !memcmp(ff("/g")->data, got, 6000));
    assert(SC(CALDERA_SYS_LSEEK, fd, 0, CALDERA_SEEK_SET) == 0 && SC(CALDERA_SYS_READ, fd, buf, 6000) == 6000);
    assert(SC(CALDERA_SYS_WRITE, fd, buf, 6000) == CALDERA_E_NOSPC || SC(CALDERA_SYS_LSEEK, fd, 0, CALDERA_SEEK_CUR) >= 0);   /* a full filesystem is an error, not a crash */
    assert(SC(CALDERA_SYS_CLOSE, fd) == 0);
    /* directories and unlink */
    PUTPATH("/sub"); assert(SC(CALDERA_SYS_MKDIR, pathva) == 0);
    int dfd = (int)SC(CALDERA_SYS_OPEN, pathva, CALDERA_O_RDONLY | CALDERA_O_DIRECTORY);
    assert(dfd >= 0);
    PUTPATH("/"); int rfd = (int)SC(CALDERA_SYS_OPEN, pathva, CALDERA_O_RDONLY);
    caldera_user_dirent de; UINT64 deva = CALDERA_USER_TOP - 400; int count = 0;
    PUTPATH("/f"); int ffd = (int)SC(CALDERA_SYS_OPEN, pathva, CALDERA_O_RDONLY); PUTPATH("/");
    assert(SC(CALDERA_SYS_READDIR, rfd, 0x48000000) == CALDERA_E_FAULT && SC(CALDERA_SYS_READDIR, ffd, deva) == CALDERA_E_NOTDIR && SC(CALDERA_SYS_READDIR, 99, deva) == CALDERA_E_BADHANDLE);
    SC(CALDERA_SYS_CLOSE, ffd);
    while (SC(CALDERA_SYS_READDIR, rfd, deva) == 1) { assert(caldera_process_copy_in(&p, &de, deva, sizeof de)); ++count; assert(de.name[0] && strlen(de.name) < 256 && de.mtime == 1700000002); }
    assert(count == 3);                                                                 /* f, g, sub */
    PUTPATH("/g"); assert(SC(CALDERA_SYS_UNLINK, pathva) == 0 && !ff("/g") && SC(CALDERA_SYS_UNLINK, pathva) == CALDERA_E_NOENT);
    PUTPATH("/"); assert(SC(CALDERA_SYS_UNLINK, pathva) == CALDERA_E_INVAL);          /* never the root */
    SC(CALDERA_SYS_CLOSE, dfd); SC(CALDERA_SYS_CLOSE, rfd);

    /* pipes: the descriptors are copied out; a read on an empty pipe sleeps until the "other task" supplies data */
    UINT64 pfds = CALDERA_USER_TOP - 32;
    assert(SC(CALDERA_SYS_PIPE, 0x48000000) == CALDERA_E_FAULT && SC(CALDERA_SYS_PIPE, CALDERA_USER_BASE) == CALDERA_E_FAULT);
    UINT32 open_before = caldera_vfs_objects_in_use(&test_vfs);
    assert(SC(CALDERA_SYS_PIPE, pfds) == 0 && caldera_vfs_objects_in_use(&test_vfs) == open_before + 2);
    int pf[2]; assert(caldera_process_copy_in(&p, pf, pfds, 8)); io_pipe_r = pf[0]; io_pipe_w = pf[1];
    io_blocks = 0; io_mode = 1;
    assert(SC(CALDERA_SYS_READ, io_pipe_r, buf, 10) == 1 && io_blocks == 1);           /* slept once, got the byte supplied */
    caldera_process_copy_in(&p, got, buf, 1); assert(got[0] == 'Z');
    /* a write bigger than the pipe sleeps until the other side drains it, then completes in full */
    io_mode = 2; io_blocks = 0;
    for (int i = 0; i < 6000; ++i) got[i] = (UINT8)(i + 9);
    assert(caldera_process_copy_out(&p, buf, got, 6000));
    assert(SC(CALDERA_SYS_WRITE, io_pipe_w, buf, 6000) == 6000 && io_blocks >= 1);
    /* end of file once every writer has closed; a sleeper whose pipe closes underneath it sees it */
    io_mode = 3; io_blocks = 0;
    const void *drainkey = 0; static char sink[9000]; while (caldera_vfs_read(&test_vfs, &p.fds, io_pipe_r, sink, sizeof sink, &drainkey) > 0) { }
    assert(SC(CALDERA_SYS_READ, io_pipe_r, buf, 10) == 0 && io_blocks == 1);
    SC(CALDERA_SYS_CLOSE, io_pipe_r);
    caldera_sys_ops no_sleep = OPS; no_sleep.block = 0;                                /* a kernel that cannot block reports it */
    assert(SC(CALDERA_SYS_PIPE, pfds) == 0); caldera_process_copy_in(&p, pf, pfds, 8);
    UINT64 q[6] = { (UINT64)pf[0], buf, 5, 0, 0, 0 };
    assert(caldera_syscall(&p, CALDERA_SYS_READ, q, &no_sleep) == CALDERA_E_AGAIN);
    assert(SC(CALDERA_SYS_DUP2, pf[1], 9) == 9 && SC(CALDERA_SYS_DUP2, 50, 1) == CALDERA_E_BADHANDLE);
    caldera_sys_ops nov = OPS; nov.vfs = 0;
    UINT64 q2[6] = { 1, buf, 1, 0, 0, 0 };
    assert(caldera_syscall(&p, CALDERA_SYS_WRITE, q2, &nov) == CALDERA_E_NOSYS);        /* a kernel without a VFS */
    caldera_fdtable_close_all(&test_vfs, &p.fds);
    assert(caldera_vfs_objects_in_use(&test_vfs) == 0);
    caldera_process_destroy(&p);
}

static void test_cwd(void) {
    static caldera_process p;
    UINT64 size = make_elf();
    memset(fnodes, 0, sizeof fnodes);
    caldera_vfs_ops fops = { 0, fk_stat, fk_read, fk_write, fk_create, fk_mkdir, fk_remove, fk_readdir, fk_rename };
    caldera_vfs_init(&test_vfs, &fops, fk_console_write, fk_wake, 0);
    strcpy(fnodes[0].path, "/d"); fnodes[0].used = 1; fnodes[0].is_dir = 1;
    strcpy(fnodes[1].path, "/d/e"); fnodes[1].used = 1; fnodes[1].is_dir = 1;
    strcpy(fnodes[2].path, "/d/f.txt"); fnodes[2].used = 1; fnodes[2].size = 3; memcpy(fnodes[2].data, "hey", 3);
    strcpy(fnodes[3].path, "/top.txt"); fnodes[3].used = 1; fnodes[3].size = 2; memcpy(fnodes[3].data, "ab", 2);
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, 0));
    assert(!strcmp(p.cwd, "/"));
    caldera_sys_ops W = OPS;
    UINT64 pv = CALDERA_USER_TOP - 128, bv = CALDERA_USER_TOP - 400;
    #define CP(s) assert(caldera_process_copy_out(&p, pv, s, (UINT32)strlen(s) + 1))
    #define S(nr, ...) ({ UINT64 _a[6] = { __VA_ARGS__ }; caldera_syscall(&p, nr, _a, &W); })
    char buf[64];
    assert(S(CALDERA_SYS_GETCWD, bv, 64) == 1 && caldera_process_copy_in(&p, buf, bv, 2) && !strcmp(buf, "/"));
    CP("d"); assert(S(CALDERA_SYS_CHDIR, pv) == 0 && !strcmp(p.cwd, "/d"));                       /* relative */
    assert(S(CALDERA_SYS_GETCWD, bv, 64) == 2 && caldera_process_copy_in(&p, buf, bv, 3) && !strcmp(buf, "/d"));
    assert(S(CALDERA_SYS_GETCWD, bv, 2) == CALDERA_E_INVAL && S(CALDERA_SYS_GETCWD, bv, 3) == 2 && S(CALDERA_SYS_GETCWD, 0x48000000, 64) == CALDERA_E_FAULT);   /* it must fit with its terminator */
    CP("f.txt"); int fd = (int)S(CALDERA_SYS_OPEN, pv, CALDERA_O_RDONLY);                          /* resolved against /d */
    assert(fd >= 0 && S(CALDERA_SYS_READ, fd, bv, 8) == 3 && S(CALDERA_SYS_CLOSE, fd) == 0);
    CP("../top.txt"); fd = (int)S(CALDERA_SYS_OPEN, pv, CALDERA_O_RDONLY); assert(fd >= 0 && S(CALDERA_SYS_READ, fd, bv, 8) == 2); S(CALDERA_SYS_CLOSE, fd);
    CP("e"); assert(S(CALDERA_SYS_CHDIR, pv) == 0 && !strcmp(p.cwd, "/d/e"));
    CP("../.."); assert(S(CALDERA_SYS_CHDIR, pv) == 0 && !strcmp(p.cwd, "/"));
    CP("../../.."); assert(S(CALDERA_SYS_CHDIR, pv) == 0 && !strcmp(p.cwd, "/"));                   /* ".." stops at the root */
    /* a failed chdir changes nothing */
    CP("d"); assert(S(CALDERA_SYS_CHDIR, pv) == 0);
    CP("missing"); assert(S(CALDERA_SYS_CHDIR, pv) == CALDERA_E_NOENT && !strcmp(p.cwd, "/d"));
    CP("f.txt"); assert(S(CALDERA_SYS_CHDIR, pv) == CALDERA_E_NOTDIR && !strcmp(p.cwd, "/d"));       /* a file is not a directory */
    assert(S(CALDERA_SYS_CHDIR, 0x48000000) == CALDERA_E_FAULT && !strcmp(p.cwd, "/d"));
    CP(""); assert(S(CALDERA_SYS_CHDIR, pv) == CALDERA_E_INVAL);
    /* every path-taking call is relative to it: stat, mkdir, unlink */
    CP("f.txt"); assert(S(CALDERA_SYS_STAT, pv, bv) == 0);
    CP("made"); assert(S(CALDERA_SYS_MKDIR, pv) == 0 && fk_stat(0, "/d/made", &(caldera_vfs_stat){0}) == 0);
    assert(S(CALDERA_SYS_UNLINK, pv) == 0 && fk_stat(0, "/d/made", &(caldera_vfs_stat){0}) == CALDERA_E_NOENT);
    /* stat reports the stamps; RENAME resolves both names against the working directory and passes the flags through */
    { caldera_user_stat us; CP("f.txt"); assert(S(CALDERA_SYS_STAT, pv, bv) == 0 && caldera_process_copy_in(&p, &us, bv, sizeof us) && us.size == 3 && us.mtime == 1700000000 && us.ctime == 1600000000); }
    CP("f.txt"); assert(caldera_process_copy_out(&p, bv, "g.txt", 6));
    assert(S(CALDERA_SYS_RENAME, pv, bv, 0) == 0 && fk_stat(0, "/d/f.txt", &(caldera_vfs_stat){0}) == CALDERA_E_NOENT && fk_stat(0, "/d/g.txt", &(caldera_vfs_stat){0}) == 0);
    assert(S(CALDERA_SYS_RENAME, pv, bv, 0) == CALDERA_E_NOENT);                                         /* the source is gone */
    CP("g.txt"); assert(caldera_process_copy_out(&p, bv, "../top.txt", 11));
    assert(S(CALDERA_SYS_RENAME, pv, bv, 0) == CALDERA_E_EXIST && fk_stat(0, "/d/g.txt", &(caldera_vfs_stat){0}) == 0);
    assert(S(CALDERA_SYS_RENAME, pv, bv, CALDERA_RENAME_REPLACE) == 0 && fk_stat(0, "/d/g.txt", &(caldera_vfs_stat){0}) == CALDERA_E_NOENT);    /* the replace flag reaches the VFS */
    { caldera_vfs_stat vs; assert(fk_stat(0, "/top.txt", &vs) == 0 && vs.size == 3); }                    /* /top.txt is now the old g.txt */
    assert(S(CALDERA_SYS_RENAME, 0x48000000, bv, 0) == CALDERA_E_FAULT && S(CALDERA_SYS_RENAME, bv, 0x48000000, 0) == CALDERA_E_FAULT);
    assert(S(CALDERA_SYS_RENAME, bv, pv, 2) == CALDERA_E_INVAL);
    { caldera_sys_ops nov = W; nov.vfs = 0; UINT64 ra[6] = { pv, bv, 0, 0, 0, 0 }; assert(caldera_syscall(&p, CALDERA_SYS_RENAME, ra, &nov) == CALDERA_E_NOSYS); }
    CP("e"); assert(caldera_process_copy_out(&p, bv, "e/x", 4)); assert(S(CALDERA_SYS_RENAME, pv, bv, 0) == CALDERA_E_INVAL);          /* a directory below itself (checked by the VFS) */
    UINT64 spawn_a[6] = { pv, 0, 0, 0, 0, 0 }; CP("tool.elf");
    p.flags = CALDERA_CAP_SPAWN; assert(caldera_syscall(&p, CALDERA_SYS_SPAWN, spawn_a, &OPS) == 42 && !strcmp(spawned_path, "/d/tool.elf"));   /* programs are found relative to it too */
    /* a path that is short as written but too long once resolved is refused, not truncated */
    char longname[130]; memset(longname, 'x', 125); longname[125] = 0; CP(longname);                  /* 125 characters; "/d/" + 125 does not fit 128 */
    UINT64 q[6] = { pv, 0, 0, 0, 0, 0 };
    assert(caldera_syscall(&p, CALDERA_SYS_OPEN, q, &W) == CALDERA_E_NAMETOOLONG);
    memset(longname, 'x', 99); longname[99] = 0; CP(longname);                                        /* 99 + "/d/" fits and simply does not exist */
    assert(caldera_syscall(&p, CALDERA_SYS_OPEN, q, &W) == CALDERA_E_NOENT);
    caldera_fdtable_close_all(&test_vfs, &p.fds);
    caldera_process_destroy(&p);
}

static void test_args(void) {
    static caldera_process p;
    UINT64 size = make_elf(), free0 = caldera_pmm_free_count(&pmm);
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, 0));
    const char blob[] = "prog\0-n\0hello world\0";                                   /* 3 arguments, 20 bytes (the literal adds one more NUL) */
    assert(!caldera_process_set_args(&p, 3, blob, sizeof blob));                                       /* trailing garbage after the last argument is refused */
    assert(caldera_process_set_args(&p, 3, blob, sizeof blob - 1));
    assert(p.arg == 3 && p.arg1 == p.user_sp && (p.user_sp & 15) == 0 && p.user_sp < CALDERA_USER_TOP && p.user_sp > CALDERA_USER_STACK_BASE);
    UINT64 argv[4]; assert(caldera_process_copy_in(&p, argv, p.arg1, sizeof argv));
    assert(argv[3] == 0 && argv[0] < CALDERA_USER_TOP && argv[1] == argv[0] + 5 && argv[2] == argv[1] + 3);
    char s[32]; assert(caldera_process_copy_in(&p, s, argv[0], 5) && !strcmp(s, "prog"));
    assert(caldera_process_copy_in(&p, s, argv[2], 12) && !strcmp(s, "hello world"));
    assert(!caldera_process_copy_in(&p, s, argv[0] + 100000, 4));                                      /* nothing leaks beyond the stack */
    /* argc 0: no array pointer */
    assert(caldera_process_set_args(&p, 0, "", 0) && p.arg == 0 && p.arg1 == 0 && (p.user_sp & 15) == 0);
    /* malformed input is refused and leaves the process unchanged */
    UINT64 sp0 = p.user_sp;
    assert(!caldera_process_set_args(&p, 2, "a\0b", 3) && p.user_sp == sp0);                           /* last argument unterminated */
    assert(!caldera_process_set_args(&p, 1, "a\0b\0", 4) && !caldera_process_set_args(&p, 3, "a\0b\0", 4));   /* count does not match the strings */
    assert(!caldera_process_set_args(&p, CALDERA_MAX_ARGS + 1, "a\0", 2) && !caldera_process_set_args(&p, 1, 0, 5));
    static char huge[CALDERA_ARGS_BYTES + 8]; memset(huge, 'a', sizeof huge - 1);
    assert(!caldera_process_set_args(&p, 1, huge, CALDERA_ARGS_BYTES + 1));
    char full[CALDERA_ARGS_BYTES]; memset(full, 'a', sizeof full); full[sizeof full - 1] = 0;
    assert(caldera_process_set_args(&p, 1, full, sizeof full) && p.user_sp > CALDERA_USER_STACK_BASE + 256);   /* the maximum still fits and leaves stack */
    caldera_process_destroy(&p);
    assert(!caldera_process_set_args(&p, 0, "", 0));                                                    /* not a live process */
    assert(caldera_pmm_free_count(&pmm) == free0);
}

static void test_elf_process(void) {
    static caldera_process p;
    UINT64 size = make_elf(), free0 = caldera_pmm_free_count(&pmm), pa, at;
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0x77, CALDERA_CAP_DEBUG));
    assert(p.state == PROC_READY && p.entry == CALDERA_USER_BASE + 0x10 && p.arg == 0x77 && p.user_sp == CALDERA_USER_TOP);
    UINT64 urx = caldera_pt_attrs(CALDERA_PT_USER_RX, &M), uro = caldera_pt_attrs(CALDERA_PT_USER_RO, &M), urw = caldera_pt_attrs(CALDERA_PT_USER_RW, &M);
    /* each segment is mapped with the permissions its flags ask for, nothing else is mapped */
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE, &pa, &at) && at == urx && *(UINT8 *)(UINTN)pa == 1);
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x1000 + 903, &pa, &at) && at == urx && *(UINT8 *)(UINTN)pa == (UINT8)((4096 + 903) * 3 + 1));
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x1000 + 4000, &pa, &at) && *(UINT8 *)(UINTN)pa == 0);     /* the padding after the file data is zero */
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x2000, &pa, &at) && at == uro && *(UINT8 *)(UINTN)pa == 0xC0);
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x3000 + 99, &pa, &at) && at == urw && *(UINT8 *)(UINTN)pa == 0x50 + 99);
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x3000 + 100, &pa, &at) && *(UINT8 *)(UINTN)pa == 0);       /* bss starts zeroed */
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x5000, &pa, &at) && at == urw);                           /* third data page */
    assert(!caldera_pt_translate(&p.pt, CALDERA_USER_BASE + 0x6000, &pa, &at));                                       /* beyond the last segment */
    assert(caldera_pt_translate(&p.pt, CALDERA_USER_TOP - 8, &pa, &at) && at == urw && !caldera_pt_translate(&p.pt, CALDERA_USER_GUARD, &pa, &at));
    caldera_process_destroy(&p);
    assert(caldera_pmm_free_count(&pmm) == free0);

    /* invalid files are refused before any memory is taken */
    UINT8 save = elf_file[0];
    elf_file[0] = 0; assert(!caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, 0) && p.state == PROC_FREE && caldera_pmm_free_count(&pmm) == free0);
    elf_file[0] = save;
    assert(!caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, 100, 0, 0) && caldera_pmm_free_count(&pmm) == free0);
    assert(!caldera_process_create_elf(0, &pmm, &kernel_pt, &M, elf_file, size, 0, 0) && !caldera_process_create_elf(&p, 0, &kernel_pt, &M, elf_file, size, 0, 0) && !caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, 0, size, 0, 0));
    e32(elf_file + 64 + 4, ELF_PF_R | ELF_PF_W | ELF_PF_X);                                                           /* a writable and executable segment */
    assert(!caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, 0) && caldera_pmm_free_count(&pmm) == free0);
    make_elf();

    /* starve the page allocator at every level: 4 table pages + 2 + 1 + 3 segment pages + 2 stack = 12 are needed */
    for (UINT64 keep = 0; keep < 16; ++keep) {
        UINT64 hog[600], n = 0;
        while (caldera_pmm_free_count(&pmm) > keep) hog[n++] = caldera_pmm_alloc(&pmm);
        int ok = caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, 0);
        if (ok) caldera_process_destroy(&p);
        assert(caldera_pmm_free_count(&pmm) == keep);
        if (keep < 12) assert(!ok); else assert(ok);
        for (UINT64 i = 0; i < n; ++i) assert(caldera_pmm_free(&pmm, hog[i]));
    }
    assert(caldera_pmm_free_count(&pmm) == free0);
    /* the syscall layer works the same on an ELF-built process */
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, CALDERA_CAP_DEBUG));
    UINT64 a[6] = {0}; exits = 0;
    assert(caldera_syscall(&p, CALDERA_SYS_GETPID, a, &OPS) == (INT64)p.pid);
    a[0] = 5; assert(caldera_syscall(&p, CALDERA_SYS_EXIT, a, &OPS) == 0 && p.exit_code == 5 && p.state == PROC_EXITED && exits == 1);
    caldera_process_destroy(&p);
}

/* ---- sockets: permissions, argument validation, blocking, descriptor plumbing (against a fake network) ---- */
static int ns_open, ns_connect_calls, ns_closed, ns_ready, ns_timeout_set; static UINT32 ns_last_ip; static UINT16 ns_last_port; static char ns_key;
static int ns_socket(int type) { (void)type; if (ns_open >= 4) return CALDERA_E_MFILE; return ns_open++; }
static int ns_bind(int id, UINT16 port) { return id == 0 && port == 5555 ? 0 : CALDERA_E_INVAL; }
static int ns_connect(int id, UINT32 ip, UINT16 port, const void **key) { (void)id; ns_last_ip = ip; ns_last_port = port; ++ns_connect_calls; if (!ns_ready) { *key = &ns_key; return CALDERA_E_AGAIN; } return 0; }
static int ns_sendto(int id, const void *d, UINT32 n, UINT32 ip, UINT16 port) { (void)id; (void)d; ns_last_ip = ip; ns_last_port = port; return (int)n; }
static int ns_recvfrom(int id, void *buf, UINT32 cap, UINT32 *ip, UINT16 *port, const void **key) { (void)id; if (!ns_ready) { *key = &ns_key; return CALDERA_E_AGAIN; } if (cap < 5) return CALDERA_E_INVAL; memcpy(buf, "hello", 5); *ip = 0x01020304; *port = 53; return 5; }
static int ns_settimeout(int id, UINT32 ms) { (void)id; ns_timeout_set = (int)ms; return 0; }
static int ns_listen_port, ns_accept_calls;
static int ns_listen(int id, UINT16 port) { (void)id; ns_listen_port = port; return 0; }
static int ns_accept(int id, int *nid, const void **key) { (void)id; ++ns_accept_calls; if (!ns_ready) { *key = &ns_key; return CALDERA_E_AGAIN; } *nid = ns_open++; return 0; }
static UINT8 ns6_last[16]; static UINT16 ns6_port; static int ns6_ping_calls;
static int ns_sendto6(int id, const void *d, UINT32 n, const UINT8 ip[16], UINT16 port) { (void)id; (void)d; memcpy(ns6_last, ip, 16); ns6_port = port; return (int)n; }
static int ns_recvfrom6(int id, void *buf, UINT32 cap, UINT8 ip[16], UINT16 *port, const void **key) { (void)id; if (!ns_ready) { *key = &ns_key; return CALDERA_E_AGAIN; } if (cap < 5) return CALDERA_E_INVAL; memcpy(buf, "hello", 5); for (int i = 0; i < 16; ++i) ip[i] = (UINT8)(0xA0 + i); *port = 5300; return 5; }
static int ns_ping6(const UINT8 dst[16], UINT32 timeout, const void **key) { ++ns6_ping_calls; memcpy(ns6_last, dst, 16); ns6_port = (UINT16)timeout; if (!ns_ready) { *key = &ns_key; return CALDERA_E_AGAIN; } return 3; }
static void ns_info6(caldera_net6_info *i) { memset(i, 0x11, sizeof *i); i->have_global = 1; i->have_router = 0; }
static int ns_connect6(int id, const UINT8 ip[16], UINT16 port, const void **key) { (void)id; memcpy(ns6_last, ip, 16); ns6_port = port; ++ns_connect_calls; if (!ns_ready) { *key = &ns_key; return CALDERA_E_AGAIN; } return 0; }
static const caldera_net_ops NS = { ns_socket, ns_bind, ns_connect, ns_sendto, ns_recvfrom, ns_settimeout, ns_listen, ns_accept, ns_sendto6, ns_recvfrom6, ns_connect6, ns_ping6, ns_info6 };
static caldera_process *ns_proc;
static int ns_block(const void *key) { assert(key == &ns_key); assert(ns_proc->in_syscall == 1 && ns_proc->safe_wait == 1); ns_ready = 1; return 1; }       /* asleep inside a call, at a point where killing is safe */
static int nv_read(void *c, int id, void *b, UINT32 n) { (void)c; (void)id; (void)b; (void)n; return ns_ready ? 3 : CALDERA_E_AGAIN; }
static int nv_write(void *c, int id, const void *b, UINT32 n) { (void)c; (void)id; (void)b; return (int)n; }
static void nv_close(void *c, int id) { (void)c; (void)id; ++ns_closed; }
static void test_sockets(void) {
    static caldera_process p, q;
    UINT64 size = make_elf();
    memset(&p, 0, sizeof p); memset(&q, 0, sizeof q);
    memset(fnodes, 0, sizeof fnodes);
    caldera_vfs_ops fops = { 0, fk_stat, fk_read, fk_write, fk_create, fk_mkdir, fk_remove, fk_readdir, fk_rename };
    caldera_vfs_init(&test_vfs, &fops, fk_console_write, fk_wake, 0);
    caldera_vfs_set_sockets(&test_vfs, nv_read, nv_write, nv_close, &ns_key);
    assert(caldera_process_create_elf(&p, &pmm, &kernel_pt, &M, elf_file, size, 0, CALDERA_CAP_NET));
    assert(caldera_process_create_elf(&q, &pmm, &kernel_pt, &M, elf_file, size, 0, 0));
    assert(caldera_fdtable_std(&test_vfs, &p.fds) == 0 && caldera_fdtable_std(&test_vfs, &q.fds) == 0);
    ns_proc = &p;
    caldera_sys_ops W = OPS; W.net = &NS; W.block = ns_block;
    #define NSC(proc, nr, ...) ({ UINT64 _a[6] = { __VA_ARGS__ }; caldera_syscall(proc, nr, _a, &W); })
    ns_open = ns_closed = ns_connect_calls = 0; ns_ready = 0;
    assert(NSC(&q, CALDERA_SYS_SOCKET, CALDERA_SOCK_UDP) == CALDERA_E_PERM && ns_open == 0);                  /* no network right, no socket */
    assert(NSC(&p, CALDERA_SYS_SOCKET, 7) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_SOCKET, 0) == CALDERA_E_INVAL);
    INT64 u = NSC(&p, CALDERA_SYS_SOCKET, CALDERA_SOCK_UDP), t = NSC(&p, CALDERA_SYS_SOCKET, CALDERA_SOCK_TCP);
    assert(u == 3 && t == 4 && ns_open == 2);                                                                  /* descriptors 3 and 4 (0-2 are the console) */
    caldera_sys_ops none = W; none.net = 0;
    assert(NSC(&p, CALDERA_SYS_SOCKET, CALDERA_SOCK_UDP) >= 0);
    { UINT64 a[6] = { CALDERA_SOCK_UDP }; assert(caldera_syscall(&p, CALDERA_SYS_SOCKET, a, &none) == CALDERA_E_NONET); }
    assert(NSC(&p, CALDERA_SYS_SOCKET, CALDERA_SOCK_UDP) == 6 && NSC(&p, CALDERA_SYS_SOCKET, CALDERA_SOCK_UDP) == CALDERA_E_MFILE);   /* the fake network is full: fd table untouched */
    assert(NSC(&p, CALDERA_SYS_BIND, 3, 5555) == 0 && NSC(&p, CALDERA_SYS_BIND, 3, 0) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_BIND, 3, 65536) == CALDERA_E_INVAL);
    assert(NSC(&p, CALDERA_SYS_BIND, 0, 5555) == CALDERA_E_BADHANDLE && NSC(&p, CALDERA_SYS_BIND, 9, 5555) == CALDERA_E_BADHANDLE && NSC(&p, CALDERA_SYS_BIND, 200, 1) == CALDERA_E_BADHANDLE);
    assert(NSC(&p, CALDERA_SYS_CONNECT, 4, 0x0A000202, 0) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_CONNECT, 4, 0x1FFFFFFFFull, 80) == CALDERA_E_INVAL);
    assert(NSC(&p, CALDERA_SYS_CONNECT, 4, 0x0A000202, 80) == 0 && ns_connect_calls == 2 && ns_last_ip == 0x0A000202 && ns_last_port == 80);   /* slept once, then connected */
    { caldera_sys_ops nb = W; nb.block = 0; ns_ready = 0; ns_connect_calls = 0; assert(caldera_syscall(&p, CALDERA_SYS_CONNECT, (UINT64[6]){ 4, 1, 1 }, &nb) == CALDERA_E_AGAIN); }   /* a kernel that cannot sleep says so */
    UINT64 ubuf = CALDERA_USER_STACK_BASE;
    assert(caldera_process_copy_out(&p, ubuf, "datagram", 8));
    assert(NSC(&p, CALDERA_SYS_SENDTO, 3, ubuf, 8, 0x08080808, 53) == 8 && ns_last_ip == 0x08080808 && ns_last_port == 53);
    assert(NSC(&p, CALDERA_SYS_SENDTO, 3, ubuf, 1473, 1, 1) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_SENDTO, 3, ubuf, 8, 1, 0) == CALDERA_E_INVAL);
    assert(NSC(&p, CALDERA_SYS_SENDTO, 3, 0x10, 8, 1, 1) == CALDERA_E_FAULT);                                  /* unmapped source buffer */
    ns_ready = 0;
    UINT64 from = ubuf + 100;
    assert(NSC(&p, CALDERA_SYS_RECVFROM, 3, ubuf + 8, 64, from) == 5);                                         /* slept, woke, got the datagram */
    char got[6] = {0}; caldera_sockaddr sa;
    assert(caldera_process_copy_in(&p, got, ubuf + 8, 5) && !strcmp(got, "hello") && caldera_process_copy_in(&p, &sa, from, sizeof sa) && sa.ip == 0x01020304 && sa.port == 53);
    assert(NSC(&p, CALDERA_SYS_RECVFROM, 3, ubuf, 64, 0) == 5);                                                /* the source address is optional */
    assert(NSC(&p, CALDERA_SYS_RECVFROM, 3, 0x10, 64, 0) == CALDERA_E_FAULT && NSC(&p, CALDERA_SYS_RECVFROM, 3, ubuf, 64, 0x10) == CALDERA_E_FAULT);
    /* IPv6: the same descriptor, but addresses are 16 bytes in a caldera_sockaddr6 */
    { caldera_sockaddr6 to = { { 0x20, 1, 0xd, 0xb8 }, 5353 }; assert(caldera_process_copy_out(&p, ubuf + 200, &to, sizeof to));
      assert(NSC(&p, CALDERA_SYS_SENDTO6, 3, ubuf, 8, ubuf + 200) == 8 && !memcmp(ns6_last, to.ip, 16) && ns6_port == 5353);
      assert(NSC(&p, CALDERA_SYS_SENDTO6, 3, ubuf, 1233, ubuf + 200) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_SENDTO6, 3, 0x10, 8, ubuf + 200) == CALDERA_E_FAULT && NSC(&p, CALDERA_SYS_SENDTO6, 3, ubuf, 8, 0x10) == CALDERA_E_FAULT);
      to.port = 0; assert(caldera_process_copy_out(&p, ubuf + 200, &to, sizeof to) && NSC(&p, CALDERA_SYS_SENDTO6, 3, ubuf, 8, ubuf + 200) == CALDERA_E_INVAL); to.port = 70000; assert(caldera_process_copy_out(&p, ubuf + 200, &to, sizeof to) && NSC(&p, CALDERA_SYS_SENDTO6, 3, ubuf, 8, ubuf + 200) == CALDERA_E_INVAL);
      ns_ready = 0; assert(NSC(&p, CALDERA_SYS_RECVFROM6, 3, ubuf + 8, 64, ubuf + 300) == 5);                                                  /* slept, woke, got it */
      caldera_sockaddr6 from6; assert(caldera_process_copy_in(&p, &from6, ubuf + 300, sizeof from6) && from6.ip[0] == 0xA0 && from6.ip[15] == 0xAF && from6.port == 5300);
      assert(NSC(&p, CALDERA_SYS_RECVFROM6, 3, ubuf, 64, 0) == 5 && NSC(&p, CALDERA_SYS_RECVFROM6, 3, 0x10, 64, 0) == CALDERA_E_FAULT && NSC(&p, CALDERA_SYS_RECVFROM6, 3, ubuf, 64, 0x10) == CALDERA_E_FAULT);
      { caldera_sockaddr6 c6 = { { 0xFE, 0xC0, 1, 2 }, 8443 }; assert(caldera_process_copy_out(&p, ubuf + 600, &c6, sizeof c6)); ns_ready = 0; ns_connect_calls = 0;
        assert(NSC(&p, CALDERA_SYS_CONNECT6, 4, ubuf + 600) == 0 && ns_connect_calls == 2 && ns6_port == 8443 && ns6_last[2] == 1);                            /* slept once, then connected */
        assert(NSC(&p, CALDERA_SYS_CONNECT6, 4, 0x10) == CALDERA_E_FAULT && NSC(&p, CALDERA_SYS_CONNECT6, 77, ubuf + 600) == CALDERA_E_BADHANDLE);
        c6.port = 0; assert(caldera_process_copy_out(&p, ubuf + 600, &c6, sizeof c6) && NSC(&p, CALDERA_SYS_CONNECT6, 4, ubuf + 600) == CALDERA_E_INVAL); }
      UINT8 dst[16] = { 0xFE, 0xC0 }; dst[15] = 2; assert(caldera_process_copy_out(&p, ubuf + 400, dst, 16)); ns_ready = 0; ns6_ping_calls = 0;
      assert(NSC(&p, CALDERA_SYS_PING6, ubuf + 400, 2500) == 3 && ns6_ping_calls == 2 && !memcmp(ns6_last, dst, 16) && ns6_port == 2500);        /* it waited once and then had the round trip */
      assert(NSC(&p, CALDERA_SYS_PING6, ubuf + 400, 60001) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_PING6, 0x10, 100) == CALDERA_E_FAULT);
      { UINT32 sv = p.flags; p.flags &= ~CALDERA_CAP_NET; assert(NSC(&p, CALDERA_SYS_PING6, ubuf + 400, 100) == CALDERA_E_PERM); p.flags = sv; }
      assert(NSC(&p, CALDERA_SYS_NETINFO6, ubuf + 500) == 0 && caldera_process_copy_in(&p, &from6, ubuf + 500, 4)); caldera_net6_info ni; assert(caldera_process_copy_in(&p, &ni, ubuf + 500, sizeof ni) && ni.global[0] == 0x11 && ni.have_global == 1 && ni.have_router == 0);
      assert(NSC(&p, CALDERA_SYS_NETINFO6, 0x10) == CALDERA_E_FAULT); }
    assert(NSC(&p, CALDERA_SYS_SOCKTIMEOUT, 3, 1500) == 0 && ns_timeout_set == 1500 && NSC(&p, CALDERA_SYS_SOCKTIMEOUT, 3, 0x100000000ull) == CALDERA_E_INVAL);
    ns_ready = 0; ns_accept_calls = 0;
    assert(NSC(&p, CALDERA_SYS_LISTEN, 4, 0) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_LISTEN, 4, 70000) == CALDERA_E_INVAL && NSC(&p, CALDERA_SYS_LISTEN, 4, 8080) == 0 && ns_listen_port == 8080);
    { int open_before = ns_open; INT64 nf = NSC(&p, CALDERA_SYS_ACCEPT, 4); assert(nf >= 0 && nf != 4 && ns_accept_calls == 2 && ns_open == open_before + 1); }   /* slept, woke, got a new descriptor */
    assert(NSC(&p, CALDERA_SYS_ACCEPT, 0) == CALDERA_E_BADHANDLE && NSC(&p, CALDERA_SYS_ACCEPT, 77) == CALDERA_E_BADHANDLE);
    /* read/write on a stream socket go through the descriptor hooks; the console and other kinds are unaffected */
    ns_ready = 0;
    assert(NSC(&p, CALDERA_SYS_READ, 4, ubuf, 10) == 3);                                                       /* slept on the socket key, then read */
    assert(NSC(&p, CALDERA_SYS_WRITE, 4, ubuf, 5) == 5);
    assert(NSC(&p, CALDERA_SYS_CLOSE, 4) == 0 && ns_closed == 1 && NSC(&p, CALDERA_SYS_READ, 4, ubuf, 1) == CALDERA_E_BADHANDLE);
    /* closing every descriptor releases every socket exactly once, shared descriptors only at the last close */
    assert(NSC(&p, CALDERA_SYS_DUP2, 3, 10) == 10);
    assert(NSC(&p, CALDERA_SYS_CLOSE, 3) == 0 && ns_closed == 1);
    assert(NSC(&p, CALDERA_SYS_CLOSE, 10) == 0 && ns_closed == 2);
    int before = ns_closed;
    caldera_fdtable_close_all(&test_vfs, &p.fds);
    assert(ns_closed == before + 3);                                                                           /* the three remaining sockets (descriptors 5, 6 and the accepted one) */
    assert(p.in_syscall == 0 && p.safe_wait == 0);                                                           /* flags are clear between calls */
    #undef NSC
    caldera_process_destroy(&p); caldera_process_destroy(&q);
}

int main(void) {
    (void)spawned_arg;                                   /* recorded by the fake spawn for debugging; newer clang flags a set-but-unused global */
    mem = aligned_alloc(4096, REGION_PAGES * 4096);
    assert(mem);
    UINT64 base = addr(mem);
    assert(caldera_pmm_init(&pmm, base, base + REGION_PAGES * 4096));
    assert(caldera_pt_init(&kernel_pt, 0, 512, kalloc, 0));
    UINT64 RW = caldera_pt_attrs(CALDERA_PT_KERNEL_RW, &M);
    assert(caldera_pt_map(&kernel_pt, 0x08000000, 0x08000000, 0x1000, RW));
    assert(caldera_pt_map(&kernel_pt, base, base, REGION_PAGES * 4096, RW));         /* the "RAM" holding user pages */
    test_create();
    test_bad_images();
    test_oom_cleanup();
    test_copy();
    test_shared();
    test_syscalls();
    test_elf_process();
    test_spawn_wait();
    test_file_syscalls();
    test_cwd();
    test_args();
    test_sockets();
    free(mem);
    puts("ARM64 process and syscall tests passed");
    return 0;
}
