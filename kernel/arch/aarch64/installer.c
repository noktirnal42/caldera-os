#include "installer.h"
#include "virtio_blk.h"
#include "virtio_bus.h"
#include "esp.h"
#include "rng_kernel.h"
#include "task.h"
#include "../../lock.h"
#include "../../install.h"
extern void caldera_console_write(const char *text, UINT64 length);
static int vrd(void *c, UINT64 s, UINT32 n, void *b) { return caldera_vblk_read(c, s, n, b) == VBLK_OK ? 0 : -1; }
static int vwr(void *c, UINT64 s, UINT32 n, const void *b) { return caldera_vblk_write(c, s, n, b) == VBLK_OK ? 0 : -1; }
static void num(char *buf, unsigned *i, UINT64 n) { char t[20]; int l = 0; do { t[l++] = (char)('0' + n % 10); n /= 10; } while (n); while (l) buf[(*i)++] = t[--l]; }
static void serial_line(const char *a, UINT64 n, const char *b) {
    char buf[200]; unsigned i = 0; const char *p = "CALDERA ARM64: installer: "; for (; *p; ++p) buf[i++] = *p;
    for (; a && *a && i < 150; ++a) buf[i++] = *a; if (n != (UINT64)-1) num(buf, &i, n); for (; b && *b && i < 195; ++b) buf[i++] = *b;
    buf[i++] = '\r'; buf[i++] = '\n'; caldera_console_write(buf, i);
}
static void say_num(void (*log)(const char *, const char *), const char *a, UINT64 n, const char *b) { char buf[160]; unsigned i = 0; for (; *a && i < 100; ++a) buf[i++] = *a; num(buf, &i, n); for (; *b && i < 150; ++b) buf[i++] = *b; buf[i] = 0; log(buf, ""); }

static const char MARK[] = "CALDERA-INSTALL-TARGET";
/* A disk may be installed onto if it is writable, big enough and BLANK: sector 0 is zero (or only the marker) and sector 1 is zero. `marker`: 1 requires the marker, 0 accepts it or nothing. */
static int eligible(caldera_vblk *vb, UINT8 *buf, int marker) {
    if (vb->read_only || vb->capacity < CALDERA_INSTALL_MIN_SECTORS) return 0;
    if (caldera_vblk_read(vb, 0, 1, buf) != VBLK_OK) return 0;
    int has_mark = 1; for (UINT32 i = 0; i < sizeof MARK - 1; ++i) if (buf[i] != (UINT8)MARK[i]) has_mark = 0;
    UINT32 from = has_mark ? (UINT32)sizeof MARK - 1 : 0;
    for (UINT32 i = from; i < 512; ++i) if (buf[i]) return 0;
    if (marker && !has_mark) return 0;
    if (caldera_vblk_read(vb, 1, 1, buf) != VBLK_OK) return 0;
    for (UINT32 i = 0; i < 512; ++i) if (buf[i]) return 0;
    return 1;
}

static caldera_pmm *g_pmm; static caldera_fat *g_sys; static const void *g_skip;
void caldera_installer_attach(caldera_pmm *pmm, caldera_fat *system, const void *skip_ctx) { g_pmm = pmm; g_sys = system; g_skip = skip_ctx; }

/* Open the nth block device as a driver instance (memory from the page allocator) if it is eligible. */
static caldera_vblk *open_candidate(unsigned nth, int marker, caldera_vbus_dev *bd, UINT64 *vpages) {
    if (!caldera_vbus_find(VIRTIO_ID_BLOCK, nth, bd) || bd->ctx == g_skip) return 0;
    *vpages = (sizeof(caldera_vblk) + 4095) / 4096;
    caldera_vblk *vp = (caldera_vblk *)(UINTN)caldera_pmm_alloc_contiguous(g_pmm, *vpages); if (!vp) return 0;
    if (caldera_vblk_init(vp, bd->ops, bd->ctx, g_pmm) != VBLK_OK) { caldera_pmm_free_range(g_pmm, (UINT64)(UINTN)vp, *vpages); return 0; }
    if (!eligible(vp, (UINT8 *)(UINTN)vp->dma + 512, marker)) { caldera_vblk_shutdown(vp); caldera_pmm_free_range(g_pmm, (UINT64)(UINTN)vp, *vpages); return 0; }
    return vp;
}
static void close_candidate(caldera_vblk *vp, UINT64 vpages) { caldera_vblk_shutdown(vp); caldera_pmm_free_range(g_pmm, (UINT64)(UINTN)vp, vpages); }

/* Source reads happen with interrupts masked: the running system's volumes are used by programs' system calls, which the FAT driver cannot serve at the same time. */
/* The installed system must not start the installer every time it boots, and must not inherit the running system's identity: the markers and settings of this system are not copied (/ETC/INSTALL.ON, /ETC/SETUP.DONE,
 * /ETC/HOSTNAME), and the new system is marked for the first-run setup assistant (/ETC/SETUP.ON). */
static int same_path(const char *p, const char *m) { UINT32 i = 0; for (; m[i]; ++i) { char c = p[i]; if (c >= 'a' && c <= 'z') c = (char)(c - 32); if (c != m[i]) return 0; } return p[i] == 0; }
static int skip_marker(const char *p) { return same_path(p, "/ETC/INSTALL.ON") || same_path(p, "/ETC/SETUP.DONE") || same_path(p, "/ETC/HOSTNAME") || same_path(p, "/ETC/SETUP.ON"); }
static int mark_first_run(caldera_fat *sys) { caldera_fat_mkdir(sys, "/ETC"); return caldera_fat_write_file(sys, "/ETC/SETUP.ON", "x", 1) == FAT_OK ? 0 : -1; }
static caldera_irq_flags saved_flags;
static void src_enter(void *c) { (void)c; saved_flags = caldera_irq_save(); }
static void src_leave(void *c) { (void)c; caldera_irq_restore(saved_flags); }

/* Everything one installation needs: allocate, run, free. `w` hooks are set by the caller. Returns the engine's code. */
static int do_install(caldera_vblk *vp, int hooks, caldera_install_report *rep) {
    UINT64 work_pages = (sizeof(caldera_install_work) + 4095) / 4096, check_bytes = vp->capacity / 8 + 1, check_pages = (check_bytes + 4095) / 4096;
    caldera_install_work *w = (caldera_install_work *)(UINTN)caldera_pmm_alloc_contiguous(g_pmm, work_pages);
    UINT8 *check = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(g_pmm, check_pages);
    int r = INST_E_ARG;
    if (!w || !check) { serial_line("not enough memory", (UINT64)-1, ""); }
    else {
        UINT8 ids[16 * 3 + 8];
        if (caldera_rng_kernel_read(ids, sizeof ids, 0) != 0) serial_line("the random source is not ready; refusing to make GUIDs from nothing", (UINT64)-1, "");
        else {
            for (UINT32 i = 0; i < sizeof *w; ++i) ((UINT8 *)w)[i] = 0;
            w->skip = skip_marker; w->finish_esp = caldera_esp_prepare_slots; w->finish_sys = mark_first_run;
            if (hooks) { w->enter = src_enter; w->leave = src_leave; }
            UINT32 vid1 = ids[48] | ids[49] << 8 | ids[50] << 16 | (UINT32)ids[51] << 24, vid2 = ids[52] | ids[53] << 8 | ids[54] << 16 | (UINT32)ids[55] << 24;
            caldera_blockdev target = { vp, vrd, vwr, vp->capacity };
            r = caldera_install_system(&target, ids, ids + 16, ids + 32, vid1, vid2, caldera_esp_fs(), g_sys, w, check, check_pages * 4096, rep);
            if (r == INST_OK && caldera_vblk_flush(vp) != VBLK_OK) r = INST_E_COPY;
        }
    }
    if (w) caldera_pmm_free_range(g_pmm, (UINT64)(UINTN)w, work_pages);
    if (check) caldera_pmm_free_range(g_pmm, (UINT64)(UINTN)check, check_pages);
    return r;
}
static void report_serial(int r, const caldera_install_report *rep) {
    if (r == INST_OK) {
        serial_line("EFI System Partition sectors ", rep->esp_first, ""); serial_line("  ... to ", rep->esp_last, "");
        serial_line("system partition sectors ", rep->sys_first, ""); serial_line("  ... to ", rep->sys_last, "");
        serial_line("ESP: ", rep->files[0], " files"); serial_line("  ", rep->bytes[0], " bytes copied");
        serial_line("system: ", rep->files[1], " files"); serial_line("  ", rep->bytes[1], " bytes copied");
        serial_line("done: both volumes written and checked clean", (UINT64)-1, "");
    } else {
        serial_line("FAILED at step ", (UINT64)rep->stage, " (1 layout, 2 partition table, 3 format, 4 mount, 5 copy ESP, 6 copy system, 7 check)");
        serial_line("  error ", (UINT64)(r < 0 ? -r : r), ""); serial_line("  driver detail ", (UINT64)(rep->detail < 0 ? -rep->detail : rep->detail), ""); serial_line("  while handling ", (UINT64)-1, rep->failed);
    }
}

/* ---- unattended mode: a marked disk is installed onto at desktop start ---- */
int caldera_installer_run(caldera_pmm *pmm, caldera_fat *system, const void *skip_ctx, void (*log)(const char *a, const char *b)) {
    caldera_installer_attach(pmm, system, skip_ctx);
    for (unsigned nth = 0; ; ++nth) {
        caldera_vbus_dev bd; UINT64 vpages; caldera_vbus_dev probe; if (!caldera_vbus_find(VIRTIO_ID_BLOCK, nth, &probe)) break;
        caldera_vblk *vp = open_candidate(nth, 1, &bd, &vpages); if (!vp) continue;
        say_num(log, "installer: target disk found, ", vp->capacity, " sectors; installing the running system");
        static caldera_install_report rep; int r = do_install(vp, 0, &rep);
        report_serial(r, &rep);
        if (r == INST_OK) log("installer: done: both volumes written and checked clean", ""); else log("installer: FAILED (see the serial log)", "");
        close_candidate(vp, vpages);
        return r == INST_OK;
    }
    return 0;
}

/* ---- interactive mode: the installer program ---- */
static caldera_install_report g_rep; static volatile UINT32 g_state;      /* 0 idle, 1 running, 2 done, 3 failed */
static volatile int g_error; static unsigned g_nth;
static void install_task(void *unused) {
    (void)unused;
    caldera_vbus_dev bd; UINT64 vpages; caldera_vblk *vp = open_candidate(g_nth, 0, &bd, &vpages);
    if (!vp) { g_error = INST_E_ARG; g_rep.stage = 0; g_state = 3; serial_line("the chosen disk is no longer a blank candidate", (UINT64)-1, ""); return; }
    serial_line("installing onto a disk chosen in the installer program, sectors ", vp->capacity, "");
    int r = do_install(vp, 1, &g_rep);
    report_serial(r, &g_rep);
    close_candidate(vp, vpages);
    g_error = r; g_state = r == INST_OK ? 2 : 3;
}
INT64 caldera_installer_syscall(UINT32 op, void *buf, UINT64 arg) {
    if (!g_pmm || !g_sys) return CALDERA_E_NOSYS;
    if (op == CALDERA_INSTALL_LIST) {
        caldera_install_disks *d = buf; d->count = 0;
        if (g_state == 1) return 0;                                                   /* one installation at a time: nothing is offered while one runs */
        for (unsigned nth = 0; d->count < CALDERA_INSTALL_MAX_DISKS; ++nth) {
            caldera_vbus_dev bd, probe; UINT64 vpages; if (!caldera_vbus_find(VIRTIO_ID_BLOCK, nth, &probe)) break;
            caldera_vblk *vp = open_candidate(nth, 0, &bd, &vpages); if (!vp) continue;
            d->disk[d->count].index = nth; d->disk[d->count].sectors = vp->capacity; d->disk[d->count].mib = (UINT32)(vp->capacity / 2048); ++d->count;
            close_candidate(vp, vpages);
        }
        return 0;
    }
    if (op == CALDERA_INSTALL_START) {
        if (g_state == 1) return CALDERA_E_AGAIN;
        caldera_vbus_dev bd; UINT64 vpages; caldera_vblk *vp = open_candidate((unsigned)arg, 0, &bd, &vpages);
        if (!vp) return CALDERA_E_INVAL;                                              /* not blank, too small, read-only, or the disk the system runs from */
        close_candidate(vp, vpages);
        for (UINT32 i = 0; i < sizeof g_rep; ++i) ((UINT8 *)&g_rep)[i] = 0;
        g_nth = (unsigned)arg; g_error = 0; g_state = 1; g_rep.stage = 1;
        if (caldera_task_create(install_task, 0) < 0) { g_state = 3; g_error = INST_E_ARG; return CALDERA_E_NOMEM; }
        return 0;
    }
    if (op == CALDERA_INSTALL_STATUS) {
        caldera_install_status *st = buf;
        st->state = g_state; st->stage = (UINT32)g_rep.stage; st->files = g_rep.files[0] + g_rep.files[1]; st->dirs = g_rep.dirs[0] + g_rep.dirs[1]; st->bytes = g_rep.bytes[0] + g_rep.bytes[1];
        st->error = g_error; st->detail = g_rep.detail; for (UINT32 i = 0; i < sizeof st->failed - 1 && g_rep.failed[i]; ++i) st->failed[i] = g_rep.failed[i];
        return 0;
    }
    return CALDERA_E_INVAL;
}
