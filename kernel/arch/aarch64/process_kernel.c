#include "console_in.h"
#include "timer.h"
#include "netsvc.h"
#include "rng_kernel.h"
#include "esp.h"
#include "clock.h"
#include "installer.h"
#include "process_kernel.h"
#include "task.h"
#include "mmu.h"
#include "../../fat.h"
#include "../../vfs.h"

static void write_hex(UINT64 v) {
    static const char digits[] = "0123456789ABCDEF";
    char out[19] = "0x0000000000000000";
    for (int i = 17; i >= 2; --i) { out[i] = digits[v & 15]; v >>= 4; }
    caldera_console_write(out, 18);
}
static void write_text(const char *s) { UINT64 n = 0; while (s[n]) ++n; caldera_console_write(s, n); }

static void ops_console(const char *text, UINT64 length) {
    write_text("CALDERA user: ");
    caldera_console_write(text, length);
    if (!length || text[length - 1] != '\n') write_text("\r\n");
}
static int ops_block(const void *key) { return caldera_task_block(key); }
static void ops_wake(const void *key) { caldera_task_wake(key); }
static void ops_yield(void) { caldera_task_yield(); }
/* ---- the file system seen by programs: FAT behind the VFS ---- */
static caldera_vfs kvfs;
static int fat_err(int r) {
    switch (r) {
    case FAT_OK: return 0;
    case FAT_E_NOTFOUND: return CALDERA_E_NOENT;
    case FAT_E_EXISTS: return CALDERA_E_EXIST;
    case FAT_E_NOTDIR: return CALDERA_E_NOTDIR;
    case FAT_E_ISDIR: return CALDERA_E_ISDIR;
    case FAT_E_FULL: return CALDERA_E_NOSPC;
    case FAT_E_READONLY: return CALDERA_E_PERM;
    case FAT_E_NAME: case FAT_E_ARG: case FAT_E_NOTEMPTY: return CALDERA_E_INVAL;
    default: return CALDERA_E_IO;
    }
}
static int vfs_stat(void *c, const char *path, caldera_vfs_stat *st) {
    caldera_fat_info i; int r = caldera_fat_stat(c, path, &i);
    if (r != FAT_OK) return fat_err(r);
    st->size = i.size; st->is_dir = (i.attr & CALDERA_FAT_ATTR_DIR) != 0;
    st->mtime = caldera_fat_dos_to_unix(i.wdate, i.wtime); st->ctime = caldera_fat_dos_to_unix(i.cdate, i.ctime);
    return 0;
}
/* Files this driver writes are stamped with the wall clock (UTC) once it has been set; before that, with the driver's fixed default. */
static void stamp(void *c) { INT64 us = caldera_wall_now_us(); caldera_fat_set_time(c, us > 0 ? us / 1000000 : 0); }
static int vfs_read(void *c, const char *path, UINT64 off, void *buf, UINT32 len, UINT32 *done) { return fat_err(caldera_fat_read(c, path, off, buf, len, done)); }
static int vfs_write_at(void *c, const char *path, UINT64 off, const void *data, UINT32 len, UINT32 *done) { stamp(c); return fat_err(caldera_fat_write_at(c, path, off, data, len, done)); }
static int vfs_create(void *c, const char *path) { stamp(c); return fat_err(caldera_fat_write_file(c, path, "", 0)); }   /* creates, or empties an existing file */
static int vfs_mkdir(void *c, const char *path) { stamp(c); return fat_err(caldera_fat_mkdir(c, path)); }
static int vfs_remove(void *c, const char *path) {
    caldera_fat_info i; int r = caldera_fat_stat(c, path, &i);
    if (r == FAT_OK && (i.attr & CALDERA_FAT_ATTR_DIR)) { r = caldera_fat_remove(c, path); return r == FAT_E_NOTEMPTY ? CALDERA_E_EXIST : fat_err(r); }
    return fat_err(caldera_fat_remove(c, path));
}
typedef struct { UINT32 want, seen; caldera_vfs_dirent *out; int found; } dir_walk;
static int dir_cb(void *c, const caldera_fat_info *info) {
    dir_walk *w = c;
    if (w->seen++ != w->want) return 0;
    UINT32 n = 0;
    for (; info->name[n] && n < sizeof w->out->name - 1; ++n) w->out->name[n] = info->name[n];
    w->out->name[n] = 0; w->out->size = info->size; w->out->is_dir = (info->attr & CALDERA_FAT_ATTR_DIR) != 0; w->out->mtime = caldera_fat_dos_to_unix(info->wdate, info->wtime);
    w->found = 1;
    return 1;
}
static int vfs_readdir(void *c, const char *dir, UINT32 index, caldera_vfs_dirent *out) {
    dir_walk w = { index, 0, out, 0 };
    int r = caldera_fat_list(c, dir, dir_cb, &w);
    return r != FAT_OK ? fat_err(r) : w.found;
}
static int vfs_rename(void *c, const char *from, const char *to) { stamp(c); return fat_err(caldera_fat_rename(c, from, to)); }
static void vfs_console(void *c, const char *text, UINT32 n) { (void)c; caldera_console_write(text, n); }
static void vfs_wake(void *c, const void *key) { (void)c; caldera_task_wake(key); }

/* Called when a process ends: its descriptors close, so a parent reading a pipe sees end-of-file. */
static void close_files(caldera_process *p) { caldera_fdtable_close_all(&kvfs, &p->fds); }
static void ops_exit(caldera_process *p) { close_files(p); caldera_task_wake(p); caldera_task_exit_current(); }   /* wake a parent sleeping in wait */

/* ---- process table and exec ---- */
static caldera_process table[CALDERA_PROCESS_TABLE];
static caldera_sys_ops OPS;   /* defined with its initializer further down; its vfs pointer is set while a volume is attached */
static caldera_fat *exec_fs;
static caldera_pmm *exec_pmm;
#define EXEC_MAX_FILE (128u * 1024u)

UINT32 caldera_process_running_count(void) { UINT32 n = 0; for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) if (table[i].state == PROC_READY) ++n; return n; }

static int alive(UINT32 pid) {
    for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) if (table[i].pid == pid && table[i].state == PROC_READY) return 1;
    return 0;
}

caldera_process *caldera_process_lookup(UINT32 pid) {
    for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) if (table[i].state != PROC_FREE && table[i].pid == pid) return &table[i];
    return 0;
}

UINT32 caldera_process_table_used(void) {
    UINT32 n = 0;
    for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) if (table[i].state != PROC_FREE) ++n;
    return n;
}

static void release(caldera_process *p) {
    caldera_process_destroy(p);
    p->state = PROC_FREE;
    p->pid = 0;
}

UINT32 caldera_process_reap_orphans(void) {
    UINT32 n = 0;
    for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) {
        caldera_process *p = &table[i];
        int finished = p->state == PROC_EXITED || p->state == PROC_FAULTED || p->state == PROC_KILLED;
        if (finished && (p->parent_pid == 0 || !alive(p->parent_pid))) { release(p); ++n; }
    }
    return n;
}

/* Ctrl-C on a pty: end the foreground process as its owner's kill() would (children only; retried later if it is inside the kernel). */
static INT64 ops_kill(caldera_process *parent, UINT64 pid);
static int vfs_signal(void *ctx, UINT32 owner, UINT32 target) {
    (void)ctx;
    caldera_process *o = caldera_process_lookup(owner);
    if (!o) return 1;
    return ops_kill(o, target) == CALDERA_E_AGAIN ? 0 : 1;
}

void caldera_exec_set_volume(struct caldera_fat *fs, caldera_pmm *pmm) {
    if (!fs) {
        caldera_process_reap_orphans();
        OPS.vfs = 0;
    } else {
        caldera_vfs_ops ops = { fs, vfs_stat, vfs_read, vfs_write_at, vfs_create, vfs_mkdir, vfs_remove, vfs_readdir, vfs_rename };
        caldera_vfs_init(&kvfs, &ops, vfs_console, vfs_wake, 0);
        caldera_vfs_set_console_input(&kvfs, caldera_console_in_read, caldera_console_in_key());
        caldera_netsvc_attach(&kvfs);
        caldera_vfs_set_signal_hook(&kvfs, vfs_signal);
        caldera_vfs_set_ready_hooks(&kvfs, caldera_netsvc_sock_ready, caldera_console_in_ready);
        OPS.vfs = &kvfs;
    }
    exec_fs = fs; exec_pmm = pmm;
}

static INT64 do_exec(caldera_process *parent, const char *path, UINT32 argc, const char *args, UINT32 args_len, UINT64 numeric_arg, UINT32 caps) {
    if (!exec_fs || !exec_pmm || !path) return CALDERA_E_NOENT;
    const caldera_pt *kpt = caldera_mmu_kernel_pt();
    const caldera_mair_index *mair = caldera_mmu_mair();
    if (!kpt || !mair) return CALDERA_E_NOENT;
    caldera_process *slot = 0;
    for (int pass = 0; pass < 2 && !slot; ++pass) {
        for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) if (table[i].state == PROC_FREE) { slot = &table[i]; break; }
        if (!slot && pass == 0) caldera_process_reap_orphans();
    }
    if (!slot) return CALDERA_E_NOMEM;
    caldera_fat_info info;
    if (caldera_fat_stat(exec_fs, path, &info) != FAT_OK || (info.attr & CALDERA_FAT_ATTR_DIR) || info.size < 64 || info.size > EXEC_MAX_FILE) return CALDERA_E_NOENT;
    UINT64 pages = (info.size + 4095) / 4096;
    UINT8 *image = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(exec_pmm, pages);
    if (!image) return CALDERA_E_NOMEM;
    UINT32 got = 0;
    int ok = caldera_fat_read(exec_fs, path, 0, image, info.size, &got) == FAT_OK && got == info.size;
    ok = ok && caldera_process_create_elf(slot, exec_pmm, kpt, mair, image, info.size, 0, caps);   /* segments are copied; the file buffer is not kept */
    caldera_pmm_free_range(exec_pmm, (UINT64)(UINTN)image, pages);
    if (!ok) { slot->state = PROC_FREE; return CALDERA_E_NOENT; }
    slot->parent_pid = parent ? parent->pid : 0;
    { const char *base = path; for (const char *q = path; *q; ++q) if (*q == '/') base = q + 1;
      UINT32 k = 0; for (; base[k] && k + 1 < CALDERA_PROC_NAME; ++k) slot->name[k] = base[k]; for (; k < CALDERA_PROC_NAME; ++k) slot->name[k] = 0; }
    if (args) { if (!caldera_process_set_args(slot, argc, args, args_len)) { caldera_process_destroy(slot); slot->state = PROC_FREE; return CALDERA_E_INVAL; } }
    else slot->arg = numeric_arg;
    if (parent) { for (UINT32 i = 0; i < CALDERA_PATH_MAX; ++i) slot->cwd[i] = parent->cwd[i]; }   /* the child starts where its parent is */
    if (parent) caldera_fdtable_inherit(&kvfs, &slot->fds, &parent->fds, 3);   /* the child shares stdin, stdout and stderr; anything else a parent wants to pass it dup2s onto those */
    else if (caldera_fdtable_std(&kvfs, &slot->fds) != 0) { release(slot); return CALDERA_E_MFILE; }
    if (!caldera_process_spawn(slot)) { close_files(slot); release(slot); return CALDERA_E_NOMEM; }
    return (INT64)slot->pid;
}

INT64 caldera_exec(const char *path, UINT64 arg, UINT32 caps) { return do_exec(0, path, 0, 0, 0, arg, caps); }
INT64 caldera_exec_args(const char *path, UINT32 argc, const char *args, UINT32 args_len, UINT32 caps) { return do_exec(0, path, argc, args, args_len, 0, caps); }

static INT64 ops_spawn(caldera_process *parent, const char *path, UINT32 argc, const char *args, UINT32 args_len, UINT32 caps) { return do_exec(parent, path, argc, args, args_len, 0, caps); }

static int ops_wait(caldera_process *parent, UINT64 pid, INT64 *status, int *faulted, const void **key) {
    caldera_process *c = pid && pid <= 0xFFFFFFFFu ? caldera_process_lookup((UINT32)pid) : 0;
    if (!c || c->parent_pid != parent->pid) return CALDERA_E_NOCHILD;           /* only your own children, and each only once */
    if (c->state == PROC_READY) { *key = c; return 1; }                          /* still running: sleep until it ends */
    *faulted = c->state == PROC_FAULTED || c->state == PROC_KILLED;
    *status = c->state == PROC_EXITED ? c->exit_code : (INT64)c->fault_esr;
    close_files(c);
    release(c);
    return 0;
}

static INT64 ops_kill(caldera_process *parent, UINT64 pid) {
    caldera_process *c = pid && pid <= 0xFFFFFFFFu ? caldera_process_lookup((UINT32)pid) : 0;
    if (!c || c->parent_pid != parent->pid || c->state != PROC_READY) return CALDERA_E_NOCHILD;     /* only your own running children */
    if (c->in_syscall && !c->safe_wait) return CALDERA_E_AGAIN;       /* in the middle of kernel work (a file system call): not now */
    if (!caldera_process_kill(c)) return CALDERA_E_AGAIN;
    close_files(c);
    caldera_task_wake(c);                                             /* a parent sleeping in wait() */
    return 0;
}

/* The clock is the hardware counter, not the scheduler tick: ticks are lost when the host is busy, and sockets time out on this clock too. */
static UINT64 ops_now(void) { UINT64 f = caldera_counter_frequency(); return caldera_counter_read() / (f / 1000u); }
static int ops_sleep(UINT64 ms) {
    UINT64 deadline = ops_now() + ms;
    while (ops_now() < deadline) {
        UINT64 left = deadline - ops_now();
        UINT64 t = (left * caldera_sched_hz() + 999u) / 1000u;
        if (!caldera_task_sleep(t ? t : 1)) return 0;
    }
    return 1;
}
static INT64 ops_bootslot(caldera_process *p, UINT32 op, void *buf, UINT64 arg) {
    (void)p;
    if (op == CALDERA_BOOT_STATUS) {
        caldera_bootslot_status *st = buf; caldera_bootcfg cfg; caldera_esp_read_cfg(&cfg);
        st->esp_available = (UINT32)caldera_esp_available(); st->running = caldera_boot_slot(); st->running_trial = (UINT32)caldera_boot_is_trial();
        st->active = cfg.active; st->trial = cfg.trial; st->failed = cfg.failed; st->tries = cfg.tries;
        return 0;
    }
    if (!caldera_esp_available()) return CALDERA_E_NOSYS;
    if (op == CALDERA_BOOT_STAGE) {
        if (!exec_fs || !exec_pmm) return CALDERA_E_NOENT;
        caldera_fat_info info;
        if (caldera_fat_stat(exec_fs, (const char *)buf, &info) != FAT_OK || (info.attr & CALDERA_FAT_ATTR_DIR) || info.size < 64 || info.size > 0x80000u) return CALDERA_E_NOENT;
        UINT64 pages = (info.size + 4095) / 4096;
        UINT8 *img = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(exec_pmm, pages);
        if (!img) return CALDERA_E_NOMEM;
        UINT32 got = 0; char slot = 0;
        int r = caldera_fat_read(exec_fs, (const char *)buf, 0, img, info.size, &got);
        INT64 res = r == FAT_OK && got == info.size ? caldera_esp_stage(img, info.size, (unsigned)arg, &slot) : CALDERA_E_IO;
        caldera_pmm_free_range(exec_pmm, (UINT64)(UINTN)img, pages);
        return res == 0 ? (INT64)slot : (res < 0 && res > -100 ? CALDERA_E_IO : res);
    }
    if (op == CALDERA_BOOT_CONFIRM) return caldera_boot_is_trial() ? caldera_esp_confirm(caldera_boot_slot()) : 0;
    if (op == CALDERA_BOOT_STAGE_LOADER) {
        if (!exec_fs || !exec_pmm) return CALDERA_E_NOENT;
        caldera_fat_info info;
        if (caldera_fat_stat(exec_fs, (const char *)buf, &info) != FAT_OK || (info.attr & CALDERA_FAT_ATTR_DIR) || info.size < 512 || info.size > 0x100000u) return CALDERA_E_NOENT;
        UINT64 pages = (info.size + 4095) / 4096;
        UINT8 *img = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(exec_pmm, pages);
        if (!img) return CALDERA_E_NOMEM;
        UINT32 got = 0;
        int r = caldera_fat_read(exec_fs, (const char *)buf, 0, img, info.size, &got);
        INT64 res = r == FAT_OK && got == info.size ? caldera_esp_stage_loader(img, info.size) : CALDERA_E_IO;
        caldera_pmm_free_range(exec_pmm, (UINT64)(UINTN)img, pages);
        return res == 0 ? 0 : CALDERA_E_IO;
    }
    return CALDERA_E_INVAL;
}
static INT64 ops_clock(UINT32 op, UINT64 arg, void *buf) {
    if (op == CALDERA_CLOCK_GET) {
        caldera_clock_info *ci = buf; INT64 us = caldera_wall_now_us();
        ci->seconds = us > 0 ? (UINT64)(us / 1000000) : 0; ci->micros = us > 0 ? (UINT32)(us % 1000000) : 0; ci->source = (UINT32)caldera_wall_source();
        return 0;
    }
    if (op == CALDERA_CLOCK_INFO) { caldera_wall_fill_info((struct caldera_time_info_s *)buf); return 0; }
    if (op == CALDERA_CLOCK_ADJUST) { int r = caldera_wall_adjust_us((INT64)arg, (int)*(UINT32 *)buf); return r < 0 ? CALDERA_E_INVAL : r; }
    if (op == CALDERA_CLOCK_SETZONE) return caldera_zone_load((const UINT8 *)buf, arg) == 0 ? 0 : CALDERA_E_INVAL;
    if (op == CALDERA_CLOCK_LEAPNOTE) { caldera_wall_note_leap((int)arg); return 0; }
    if (op == CALDERA_CLOCK_ZONEAT) { caldera_zone_query *q = buf; caldera_zone_at(q->unix_seconds, &q->utoff, &q->isdst, q->abbr); return 0; }
    return caldera_wall_set_us((INT64)arg, (int)*(UINT32 *)buf) ? 0 : CALDERA_E_INVAL;
}
static INT64 ops_window(caldera_process *p, UINT64 op, UINT64 a1, UINT64 a2, UINT64 a3) {
    winsrv *srv = caldera_gui_winsrv(); if (!srv) return CALDERA_E_NOSYS;
    if (op == CALDERA_WIN_SNAPSHOT) return caldera_gui_snapshot(p->pid);
    if (op == CALDERA_WIN_READ) return a1 > 0xFFFF || a2 > 0xFFFF ? CALDERA_E_INVAL : caldera_gui_read_rows(p, (UINT32)a1, (UINT32)a2, a3);
    if (op == CALDERA_WIN_CREATE) {
        char title[WIN_TITLE]; UINT32 n = 0;
        for (; n < WIN_TITLE - 1; ++n) { char ch; if (!caldera_process_copy_in(p, &ch, a3 + n, 1)) return CALDERA_E_FAULT; if (!ch) break; title[n] = ch; }
        title[n] = 0;
        if (a1 > WIN_MAX_W || a2 > WIN_MAX_H) return CALDERA_E_INVAL;
        UINT32 id = winsrv_create(srv, p->pid, (int)a1, (int)a2, title);
        return id ? (INT64)id : CALDERA_E_NOMEM;
    }
    win_client *w = winsrv_get(srv, (UINT32)a1, p->pid);
    if (!w || a1 > 0xFFFFFFFFull) return CALDERA_E_BADHANDLE;
    if (op == CALDERA_WIN_MAP) {
        UINT64 uva = WIN_UVA_BASE + (UINT64)(w - srv->w) * WIN_UVA_SPAN, pages = ((UINT64)w->w * (UINT64)w->h * 4 + 4095) / 4096;
        if (w->uva) return (INT64)w->uva;
        if (!caldera_process_map_shared(p, uva, (UINT64)(UINTN)w->px, pages)) return CALDERA_E_NOMEM;
        w->uva = uva; return (INT64)uva;
    }
    if (op == CALDERA_WIN_PRESENT) { if (!a2) { winsrv_touch(srv); return 0; } if (!caldera_process_copy_in(p, w->px, a2, (UINT64)w->w * (UINT64)w->h * 4)) return CALDERA_E_FAULT; winsrv_touch(srv); return 0; }
    if (op == CALDERA_WIN_EVENT) {
        win_event e; int r = winsrv_pop_event(srv, (UINT32)a1, p->pid, &e);
        if (r < 0) return CALDERA_E_BADHANDLE;
        if (r == 0) return 0;
        caldera_win_event out = { e.kind, e.x, e.y, e.button_or_key, e.mods };
        return caldera_process_copy_out(p, a2, &out, sizeof out) ? 1 : CALDERA_E_FAULT;
    }
    if (op == CALDERA_WIN_RESIZE) { if (a2 > WIN_MAX_W || a3 > WIN_MAX_H) return CALDERA_E_INVAL; return winsrv_resize(srv, (UINT32)a1, p->pid, (int)a2, (int)a3) ? 0 : CALDERA_E_INVAL; }
    if (op == CALDERA_WIN_ROLE) {
        if (a2 > 4) return CALDERA_E_INVAL;
        if ((a2 == CALDERA_WINROLE_BAR || a2 == CALDERA_WINROLE_DOCK) && !(p->flags & CALDERA_CAP_SHELL)) return CALDERA_E_PERM;
        for (int i = 0; i < WIN_MAX; ++i) if ((a2 == CALDERA_WINROLE_BAR || a2 == CALDERA_WINROLE_DOCK) && srv->w[i].used && srv->w[i].role == (int)a2 && &srv->w[i] != w) return CALDERA_E_EXIST;
        int x = (int)(int16_t)(a3 & 0xFFFF), y = (int)(int16_t)((a3 >> 16) & 0xFFFF);
        return winsrv_set_role(srv, (UINT32)a1, p->pid, (int)a2, x, y) ? 0 : CALDERA_E_INVAL;
    }
    if (op == CALDERA_WIN_CLOSE) return winsrv_close(srv, (UINT32)a1, p->pid) ? 0 : CALDERA_E_BADHANDLE;
    return CALDERA_E_INVAL;
}
static void ops_sysinfo(caldera_sysinfo *si) {
    si->uptime_ms = ops_now();
    if (exec_pmm) { si->mem_total = exec_pmm->pages * CALDERA_PAGE_SIZE; si->mem_free = exec_pmm->free_pages * CALDERA_PAGE_SIZE; }
    si->procs_max = CALDERA_PROCESS_TABLE; si->procs_used = caldera_process_table_used();
    si->windows_max = WIN_MAX; si->fds_max = CALDERA_MAX_FDS; si->cpus = 1; caldera_gui_screen(&si->screen_w, &si->screen_h);
}
static int ops_procinfo(UINT32 index, caldera_procinfo *pi) {
    UINT32 seen = 0;
    for (UINT32 i = 0; i < CALDERA_PROCESS_TABLE; ++i) {
        const caldera_process *p = &table[i];
        if (p->state == PROC_FREE) continue;
        if (seen++ != index) continue;
        pi->pid = p->pid; pi->ppid = p->parent_pid; pi->caps = p->flags;
        pi->state = p->state == PROC_READY ? 1u : p->state == PROC_EXITED ? 2u : p->state == PROC_FAULTED ? 3u : 4u;
        UINT64 pages = 0; for (UINT32 b = 0; b < p->block_count; ++b) pages += p->blocks[b].pages;
        pi->mem_bytes = pages * CALDERA_PAGE_SIZE;
        for (UINT32 k = 0; k < CALDERA_PROC_NAME; ++k) pi->name[k] = p->name[k];
        return 1;
    }
    return 0;
}
static INT64 ops_install(caldera_process *p, UINT32 op, void *buf, UINT64 arg) { (void)p; return caldera_installer_syscall(op, buf, arg); }
static caldera_sys_ops OPS = { ops_console, ops_block, ops_wake, ops_yield, ops_exit, ops_spawn, 0, ops_wait, ops_now, ops_sleep, ops_kill, 0, caldera_rng_syscall, ops_bootslot, ops_clock, ops_window, ops_sysinfo, ops_procinfo, ops_install };
void caldera_exec_set_net(const caldera_net_ops *ops) { OPS.net = ops; }

void caldera_user_init(void) {
    /* CPACR_EL1.FPEN = 0b01: floating point and SIMD trap at EL0, stay available to the kernel. */
    __asm__ volatile("msr cpacr_el1, %0; isb" :: "r"(1ULL << 20) : "memory");
}

static void user_task_entry(void *argument) {
    caldera_process *p = argument;
    if (!caldera_sched_active()) {              /* EL0 runs with IRQs enabled: refuse unless the tick is configured */
        p->state = PROC_FAULTED;
        caldera_task_exit_current();
    }
    caldera_enter_user(p->entry, p->user_sp, caldera_task_stack_top(caldera_task_current()), p->arg, p->arg1);
}

int caldera_process_spawn(caldera_process *p) {
    if (!p || p->state != PROC_READY || p->task >= 0 || !p->pt.root) return 0;
    int id = caldera_task_create_user(user_task_entry, p, p, p->pt.root);
    if (id < 0) return 0;
    p->task = id;
    return 1;
}

int caldera_process_kill(caldera_process *p) {
    if (!p || p->task < 0 || p->state != PROC_READY) return 0;
    p->state = PROC_KILLED;
    return caldera_task_kill((UINT32)p->task);
}

static const char *describe(UINT64 ec) {
    switch (ec) {
    case 0x24: return "data abort";
    case 0x20: return "instruction abort";
    case 0x07: return "floating point or SIMD use";
    case 0x18: return "system register access";
    case 0x3C: return "breakpoint";
    case 0x0E: return "illegal execution state";
    case 0x00: return "undefined instruction";
    default: return "exception";
    }
}

int caldera_user_sync_exception(caldera_exception_frame *f) {
    caldera_process *p = caldera_task_current_process();
    if (!p) return 0;
    UINT64 ec = (f->esr >> 26) & 0x3F;
    if (ec == 0x15) { /* SVC from AArch64 EL0; ELR already points past the svc */
        UINT64 args[6] = { f->x[0], f->x[1], f->x[2], f->x[3], f->x[4], f->x[5] };
        f->x[0] = (UINT64)caldera_syscall(p, f->x[8], args, &OPS);
        return 1;
    }
    p->fault_esr = f->esr; p->fault_far = f->far; p->fault_elr = f->elr;
    p->state = PROC_FAULTED;
    close_files(p);
    caldera_task_wake(p);                       /* a parent in wait() should see this now */
    write_text("CALDERA ARM64: process "); write_hex(p->pid); write_text(" killed: "); write_text(describe(ec));
    write_text(" ESR="); write_hex(f->esr); write_text(" ELR="); write_hex(f->elr); write_text(" FAR="); write_hex(f->far);
    write_text("\r\n");
    caldera_task_exit_current();
    return 1;
}
