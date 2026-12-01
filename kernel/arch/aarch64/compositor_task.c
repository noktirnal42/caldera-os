#include "compositor_task.h"
#include "virtio_input.h"
#include "xhci.h"
#include "../../crypto/sha256.h"
#include "task.h"
#include "virtio_bus.h"
#include "irq.h"
#include "clock.h"
#include "../../input_core.h"
#include "../../gfx/compositor.h"
#include "../../timeutil.h"
#include "virtio_blk.h"
#include "fs_test.h"
#include "process_kernel.h"
#include "../../fat.h"
#include "../../gpt.h"
#include "installer.h"
#include "esp.h"

static caldera_vinput devs[4];
static unsigned ndevs, nusb, usb_base;
static input_t input;
static caldera_comp comp;
static caldera_surface fb, bg, back;
static void (*logf)(const char *);
static UINT64 stat_frames, stat_events;

/* ---- the desktop session: the system disk stays mounted so user programs can be started and open windows ---- */
static winsrv gui_srv; static int gui_active; static caldera_pmm *gui_pmm;
winsrv *caldera_gui_winsrv(void) { return gui_active ? &gui_srv : 0; }
/* Screenshots: the displayed frame is copied into a snapshot buffer (allocated on first use, one page-allocator block) in a single step with interrupts masked, so a screenshot never mixes two frames; the
 * caller then reads it back in pieces as 0xRRGGBB words. The pointer is not part of the snapshot (it is drawn straight into the display), nor are pixels outside the visible width. */
static UINT32 *snap; static UINT64 snap_pages; static UINT32 snap_w, snap_h, snap_owner;
INT64 caldera_gui_snapshot(UINT32 pid) {
    if (!gui_active || !gui_pmm) return CALDERA_E_NOSYS;
    UINT64 need = ((UINT64)fb.width * fb.height * 4 + 4095) / 4096;
    if (!snap) { snap = (UINT32 *)(UINTN)caldera_pmm_alloc_contiguous(gui_pmm, need); if (!snap) return CALDERA_E_NOMEM; snap_pages = need; }
    caldera_irq_flags f = caldera_irq_save();
    for (UINT32 y = 0; y < fb.height; ++y) {
        const volatile uint32_t *src = fb.px + (UINT64)y * fb.stride; UINT32 *dst = snap + (UINT64)y * fb.width;
        for (UINT32 x = 0; x < fb.width; ++x) { UINT32 v = src[x] & 0xFFFFFFu; dst[x] = fb.bgr ? ((v & 0xFF) << 16 | (v & 0xFF00) | (v >> 16)) : v; }
    }
    snap_w = fb.width; snap_h = fb.height; snap_owner = pid;
    caldera_irq_restore(f);
    return (INT64)((UINT64)snap_w << 16 | snap_h);
}
INT64 caldera_gui_read_rows(caldera_process *p, UINT32 y0, UINT32 rows, UINT64 uva) {
    if (!snap || snap_owner != p->pid) return CALDERA_E_INVAL;                                   /* no snapshot of yours */
    if (y0 >= snap_h || rows == 0) return CALDERA_E_INVAL;
    if (rows > snap_h - y0) rows = snap_h - y0;
    for (UINT32 r = 0; r < rows; ++r)
        if (!caldera_process_copy_out(p, uva + (UINT64)r * snap_w * 4, snap + (UINT64)(y0 + r) * snap_w, (UINT64)snap_w * 4)) return CALDERA_E_FAULT;
    return rows;
}
void caldera_gui_screen(UINT32 *w, UINT32 *h) { *w = gui_active ? (UINT32)comp.w : 0; *h = gui_active ? (UINT32)comp.h : 0; }
static void *gui_alloc(uint64_t bytes) { UINT64 pages = (bytes + 4095) / 4096; return (void *)(UINTN)caldera_pmm_alloc_contiguous(gui_pmm, pages); }
static void gui_free(void *p, uint64_t bytes) { caldera_pmm_free_range(gui_pmm, (UINT64)(UINTN)p, (bytes + 4095) / 4096); }
static void gui_unmap(const win_client *c) {
    caldera_process *p = caldera_process_lookup(c->owner);
    if (p && p->state == PROC_READY) { caldera_process_unmap_shared(p, c->uva, ((UINT64)c->w * (UINT64)c->h * 4 + 4095) / 4096); __asm__ volatile("dsb ishst; tlbi vmalle1is; dsb ish; isb" ::: "memory"); }
}
static caldera_vblk sess_vb; static caldera_blockdev sess_disk, sess_part; static caldera_blockview sess_view; static caldera_fat sess_fs; static caldera_gpt sess_gpt;
static int sess_rd(void *c, UINT64 s, UINT32 n, void *b) { return caldera_vblk_read(c, s, n, b) == VBLK_OK ? 0 : -1; }
static int sess_wr(void *c, UINT64 s, UINT32 n, const void *b) { return caldera_vblk_write(c, s, n, b) == VBLK_OK ? 0 : -1; }
static const void *sess_dev_ctx;
static int mount_session_volume(caldera_pmm *pmm) {
    caldera_vbus_dev bbd;
    {   /* an installed system: the system partition sits on the same disk as the ESP, whose driver is already running */
        const caldera_gpt *t = 0; const caldera_blockdev *ed = caldera_esp_disk(&t);
        if (ed && t && t->count >= 2) { int si = caldera_gpt_system_index(t);
            if (si > 0 && caldera_blockdev_window(&sess_part, &sess_view, ed, t->parts[si].first_lba, t->parts[si].last_lba - t->parts[si].first_lba + 1) && caldera_fat_mount(&sess_fs, &sess_part) == FAT_OK) { sess_dev_ctx = 0; return 1; } }
    }
    for (unsigned nth = 0; caldera_vbus_find(VIRTIO_ID_BLOCK, nth, &bbd); ++nth) {
        if (caldera_vblk_init(&sess_vb, bbd.ops, bbd.ctx, pmm) != VBLK_OK) continue;
        if (!caldera_disk_is_gpt(&sess_vb, (UINT8 *)(UINTN)sess_vb.dma + 512)) { caldera_vblk_shutdown(&sess_vb); continue; }
        sess_disk = (caldera_blockdev){ &sess_vb, sess_rd, sess_vb.read_only ? 0 : sess_wr, sess_vb.capacity };
        if (caldera_gpt_read(&sess_disk, &sess_gpt) == GPT_OK && sess_gpt.count >= 1 &&
            caldera_blockdev_window(&sess_part, &sess_view, &sess_disk, sess_gpt.parts[caldera_gpt_system_index(&sess_gpt)].first_lba, sess_gpt.parts[caldera_gpt_system_index(&sess_gpt)].last_lba - sess_gpt.parts[caldera_gpt_system_index(&sess_gpt)].first_lba + 1) && caldera_fat_mount(&sess_fs, &sess_part) == FAT_OK) { sess_dev_ctx = bbd.ctx; return 1; }
        caldera_vblk_shutdown(&sess_vb);
    }
    return 0;
}

static void put_num(char *buf, unsigned *i, UINT64 n) { char t[20]; int l = 0; do { t[l++] = (char)('0' + n % 10); n /= 10; } while (n); while (l) buf[(*i)++] = t[--l]; }
static void log_line(const char *a, const char *b) {
    char buf[200]; unsigned i = 0;
    for (const char *p = "CALDERA ARM64: compositor: "; *p; ++p) buf[i++] = *p;
    for (; a && *a && i < 170; ++a) buf[i++] = *a;
    for (; b && *b && i < 196; ++b) buf[i++] = *b;
    buf[i++] = '\r'; buf[i++] = '\n'; buf[i] = 0;
    logf(buf);
}

static void usb_log(const char *s) { log_line(s, ""); }
static void usb_emit(void *c, unsigned d, unsigned t, unsigned code, int v) { (void)c; input_feed(&input, d, t, code, v); }
/* USB mass storage: mount the stick's FAT file system, report what is on it, and prove writing works by adding a file (tools/test-usb-storage.sh checks the image afterwards). */
static int usb_rd(void *c, UINT64 s, UINT32 n, void *b) { (void)c; return caldera_usb_msc_read(s, n, b); }
static int usb_wr(void *c, UINT64 s, UINT32 n, const void *b) { (void)c; return caldera_usb_msc_write(s, n, b); }
static void usb_storage_report(caldera_pmm *pmm) {
    static caldera_blockdev disk; static caldera_fat fs; static char text[64];
    disk = (caldera_blockdev){ 0, usb_rd, usb_wr, caldera_usb_msc_sectors() };
    char num[24]; unsigned i = 0; put_num(num, &i, disk.sectors); num[i] = 0; log_line("USB storage: sectors ", num);
    if (caldera_fat_mount(&fs, &disk) != FAT_OK) { log_line("USB storage: no FAT file system on the device", ""); return; }
    UINT32 got = 0; int r = caldera_fat_read(&fs, "/USB.TXT", 0, text, sizeof text - 1, &got);
    if (r == FAT_OK) { text[got] = 0; for (UINT32 k = 0; k < got; ++k) if (text[k] == '\n' || text[k] == '\r') text[k] = 0; log_line("USB storage: /USB.TXT says: ", text); } else log_line("USB storage: /USB.TXT not found", "");
    { caldera_fat_info bi;                                                                           /* a big file: many multi-sector transfers; the kernel's SHA-256 of it is logged for the host to compare */
      if (caldera_fat_stat(&fs, "/BIG.BIN", &bi) == FAT_OK) {
          static UINT8 blk[4096]; caldera_sha256_ctx sc; caldera_sha256_init(&sc); UINT64 off = 0; int ok = 1;
          while (off < bi.size) { UINT32 g = 0, want = bi.size - off < sizeof blk ? (UINT32)(bi.size - off) : (UINT32)sizeof blk; if (caldera_fat_read(&fs, "/BIG.BIN", off, blk, want, &g) != FAT_OK || g != want) { ok = 0; break; } caldera_sha256_update(&sc, blk, g); off += g; }
          UINT8 dg[32]; caldera_sha256_final(&sc, dg); char hx[65]; caldera_sha256_hex(dg, hx);
          log_line(ok ? "USB storage: /BIG.BIN sha256 " : "USB storage: reading /BIG.BIN failed ", hx);
      } }
    { UINT8 *big = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(pmm, 18);                              /* 70000 bytes from the page allocator (a static buffer would cost the kernel image 70 KB of its 1 MiB) */
      if (big) { for (UINT32 k = 0; k < 70000; ++k) big[k] = (UINT8)(k * 13 + (k >> 8) * 7 + 5);
        log_line(caldera_fat_write_file(&fs, "/OUT.BIN", big, 70000) == FAT_OK ? "USB storage: wrote /OUT.BIN (70000 bytes)" : "USB storage: writing /OUT.BIN failed", ""); caldera_pmm_free_range(pmm, (UINT64)(UINTN)big, 18); }
      else log_line("USB storage: no memory for /OUT.BIN", ""); }
    static const char msg[] = "written by the Caldera kernel through USB mass storage\n";
    log_line(caldera_fat_write_file(&fs, "/CALDERA.TXT", msg, sizeof msg - 1) == FAT_OK ? "USB storage: wrote /CALDERA.TXT" : "USB storage: writing /CALDERA.TXT failed", "");
}
static void copy_words(volatile uint32_t *dst, const volatile uint32_t *src, UINT64 n) { for (UINT64 i = 0; i < n; ++i) dst[i] = src[i]; }
static void copy_rect(const caldera_surface *dst, const caldera_surface *src, int x, int y, int w, int h) {
    for (int r = 0; r < h; ++r) copy_words(dst->px + (UINT64)(y + r) * dst->stride + x, src->px + (UINT64)(y + r) * src->stride + x, (UINT64)w);
}

static void update_status(void) {
    int64_t now = caldera_wall_now_us();
    char text[48]; unsigned i = 0;
    if (now > 0) {                                                                                    /* local time in the system's zone, with its abbreviation (UTC until a zone is set) */
        int32_t off, dst; char abbr[8]; caldera_zone_at(now / 1000000, &off, &dst, abbr);
        char t[20]; caldera_format_bar(now / 1000000 + off, t); for (; t[i] && i < 24; ++i) text[i] = t[i];
        text[i++] = ' '; for (unsigned k = 0; abbr[k] && k < 7; ++k) text[i++] = abbr[k];
        const char *tail = "  LIVE"; for (unsigned k = 0; tail[k]; ++k) text[i++] = tail[k];
    } else { const char *s = "NO CLOCK  LIVE"; for (; s[i]; ++i) text[i] = s[i]; }
    text[i] = 0;
    unsigned same = 1; for (unsigned k = 0; k < sizeof comp.status; ++k) { if (comp.status[k] != text[k]) { same = 0; break; } if (!text[k]) break; }
    if (!same) { caldera_comp_set_status(&comp, text); if (logf) log_line("top bar: ", text); }
}

static void draw_scene(void) {
    copy_words(back.px, bg.px, (UINT64)bg.stride * bg.height);
    caldera_comp_render(&comp, &back);
    copy_words(fb.px, back.px, (UINT64)back.stride * back.height);
    caldera_comp_draw_cursor(&comp, &fb);
    ++stat_frames;
}

static void compositor_task(void *unused) {
    (void)unused;
    int cx, cy, cw, ch; caldera_comp_cursor_rect(&comp, &cx, &cy, &cw, &ch);
    UINT64 last_status_check = 0;
    for (;;) {
        unsigned flags = 0; int drew_note = 0;
        for (unsigned d = 0; d < ndevs; ++d) {
            UINT16 t, c; int v;
            for (unsigned n = 0; n < 256 && caldera_vinput_poll(&devs[d], &t, &c, &v) == 1; ++n) { input_feed(&input, d, t, c, v); ++stat_events; }
        }
        input_tick(&input, (uint32_t)((uint64_t)caldera_sched_ticks() * 1000u / (caldera_sched_hz() ? caldera_sched_hz() : 1000u)));   /* software key repeat */
        if (caldera_usb_controller()) caldera_usb_poll(usb_emit, 0, usb_base);
        input_event e;
        while (input_pop(&input, &e)) {
            unsigned f = caldera_comp_handle(&comp, &e); flags |= f;
            if (f & COMP_NOTE) { log_line(comp.note, ""); drew_note = 1; }
            if (f & COMP_LINE) { log_line("line: ", comp.last_line); }
        }
        (void)drew_note;
        if (gui_active) {
            for (int i = 0; i < WIN_MAX; ++i) if (gui_srv.w[i].used) { caldera_process *op = caldera_process_lookup(gui_srv.w[i].owner); if (!op || op->state != PROC_READY) winsrv_close_owner(&gui_srv, gui_srv.w[i].owner); }
            if (caldera_comp_sync_clients(&comp)) { flags |= COMP_SCENE; for (int i = 0; i < comp.ncl; ++i) { static unsigned shown; if (comp.ncl > (int)shown) { log_line("window opened: ", wm_get(&comp.wm, comp.cl[i].wm_id)->title); } shown = (unsigned)comp.ncl; } }
            static unsigned last_gen; if (gui_srv.generation != last_gen) { last_gen = gui_srv.generation; flags |= COMP_SCENE; }
        }
        UINT64 ticks = caldera_sched_ticks();
        if (ticks - last_status_check >= 50) { last_status_check = ticks; char before[48]; for (unsigned k = 0; k < sizeof before; ++k) before[k] = comp.status[k]; update_status(); for (unsigned k = 0; k < sizeof before; ++k) if (before[k] != comp.status[k]) { flags |= COMP_SCENE; break; } }
        if (flags & COMP_SCENE) { draw_scene(); caldera_comp_cursor_rect(&comp, &cx, &cy, &cw, &ch); }
        else if (flags & COMP_CURSOR) {
            copy_rect(&fb, &back, cx, cy, cw, ch);                                                  /* put back what the old cursor covered */
            caldera_comp_draw_cursor(&comp, &fb);
            caldera_comp_cursor_rect(&comp, &cx, &cy, &cw, &ch);
        }
        if (!caldera_task_sleep(1)) caldera_task_yield();
    }
}

int caldera_compositor_run(caldera_pmm *pmm, const CALDERA_HANDOFF *h, void (*log)(const char *)) {
    if (!pmm || !h || !log) return 0;
    logf = log;
    if (!h->FrameBufferBase || (h->FrameBufferBase & 3) || h->Width < 480 || h->Height < 320 || h->PixelsPerScanLine < h->Width || h->PixelFormat > 1) return 0;
    UINT64 words = (UINT64)h->PixelsPerScanLine * h->Height;
    if (words > h->FrameBufferSize / 4) return 0;
    caldera_vbus_dev ibd;
    for (unsigned nth = 0; ndevs < INPUT_MAX_DEVICES && ndevs < 4 && caldera_vbus_find(VIRTIO_ID_INPUT, nth, &ibd); ++nth) {                 /* keyboards, tablets and mice on MMIO or PCI */
        if (caldera_vinput_init(&devs[ndevs], ibd.ops, ibd.ctx, pmm) != VINPUT_OK) { log_line("an input device failed to start", ""); continue; }
        log_line("input device: ", devs[ndevs].name);
        ++ndevs;
    }
    usb_base = ndevs; nusb = (unsigned)caldera_usb_init(pmm, usb_log);
    if (caldera_usb_msc_present()) usb_storage_report(pmm);
    if (!ndevs && !nusb && !caldera_usb_controller()) return 0;
    UINT64 pages = (words * 4 + 4095) / 4096;
    UINT64 bgmem = caldera_pmm_alloc_contiguous(pmm, pages), backmem = caldera_pmm_alloc_contiguous(pmm, pages);
    if (!bgmem || !backmem) { log_line("no memory for the back buffers", ""); return 0; }
    int bgr = h->PixelFormat == 0;
    fb = (caldera_surface){ (volatile uint32_t *)(UINTN)h->FrameBufferBase, h->Width, h->Height, h->PixelsPerScanLine, bgr };
    bg = (caldera_surface){ (volatile uint32_t *)(UINTN)bgmem, h->Width, h->Height, h->PixelsPerScanLine, bgr };
    back = (caldera_surface){ (volatile uint32_t *)(UINTN)backmem, h->Width, h->Height, h->PixelsPerScanLine, bgr };
    input_init(&input, (int)h->Width, (int)h->Height);
    for (unsigned d = 0; d < ndevs; ++d) if (devs[d].has_abs) { input_set_abs_range(&input, d, 0, devs[d].abs_min[0], devs[d].abs_max[0]); input_set_abs_range(&input, d, 1, devs[d].abs_min[1], devs[d].abs_max[1]); }
    caldera_comp_init(&comp, (int)h->Width, (int)h->Height);
    update_status();
    caldera_desktop_wallpaper(&bg);
    draw_scene();
    { char buf[96]; unsigned i = 0; const char *p = "running at "; for (; *p; ++p) buf[i++] = *p; put_num(buf, &i, h->Width); buf[i++] = 'x'; put_num(buf, &i, h->Height); const char *q = ", input devices: "; for (; *q; ++q) buf[i++] = *q; put_num(buf, &i, ndevs + nusb); buf[i] = 0; log_line(buf, ""); }
    gui_pmm = pmm;
    if (mount_session_volume(pmm)) {
        caldera_installer_run(pmm, &sess_fs, sess_dev_ctx, log_line); caldera_installer_attach(pmm, &sess_fs, sess_dev_ctx);                             /* only if a disk marked as an install target is attached; before any program can touch the volume */
        winsrv_init(&gui_srv, gui_alloc, gui_free); gui_srv.unmap = gui_unmap; caldera_comp_set_winsrv(&comp, &gui_srv); gui_active = 1;
        caldera_exec_set_volume(&sess_fs, pmm);
        log_line("desktop session: system disk mounted, programs may open windows", "");
    }
    if (!caldera_tasks_init() || caldera_task_create(compositor_task, 0) < 0) { log_line("could not start the frame task", ""); return 0; }
    if (gui_active) {
        caldera_fat_info gi;
        if (caldera_fat_stat(&sess_fs, "/ETC/GUI.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/GDEMO.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/GDEMO.ELF" : "could not start /BIN/GDEMO.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/TERM.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/TERM.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_SPAWN | CALDERA_CAP_NET | CALDERA_CAP_DEBUG | CALDERA_CAP_SCREEN);
            log_line(gp > 0 ? "started /BIN/TERM.ELF" : "could not start /BIN/TERM.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/FILES.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/FILES.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/FILES.ELF" : "could not start /BIN/FILES.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/EDIT.ON", &gi) == FAT_OK) {
            static const char edit_args[] = "edit\0/NOTES.TXT";                                          /* the file to open: the program's own default, spelled out */
            INT64 gp = caldera_exec_args("/BIN/EDIT.ELF", 2, edit_args, sizeof edit_args, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/EDIT.ELF" : "could not start /BIN/EDIT.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/SETTINGS.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/SETTINGS.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_SPAWN | CALDERA_CAP_TIME | CALDERA_CAP_NET | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/SETTINGS.ELF" : "could not start /BIN/SETTINGS.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/CALC.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/CALC.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/CALC.ELF" : "could not start /BIN/CALC.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/MON.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/MON.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/MON.ELF" : "could not start /BIN/MON.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/LAUNCH.ON", &gi) == FAT_OK) {                             /* the package launcher */
            INT64 gp = caldera_exec("/BIN/LAUNCH.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_SPAWN | CALDERA_CAP_NET | CALDERA_CAP_SCREEN | CALDERA_CAP_TIME | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/LAUNCH.ELF" : "could not start /BIN/LAUNCH.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/SETUP.ON", &gi) == FAT_OK) {                              /* first run of an installed system: the setup assistant, which removes this marker when it is done */
            INT64 gp = caldera_exec("/BIN/SETUP.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_SPAWN | CALDERA_CAP_TIME | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/SETUP.ELF" : "could not start /BIN/SETUP.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/INSTALL.ON", &gi) == FAT_OK) {
            INT64 gp = caldera_exec("/BIN/INSTALL.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG | CALDERA_CAP_INSTALL);
            log_line(gp > 0 ? "started /BIN/INSTALL.ELF" : "could not start /BIN/INSTALL.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/SHOT.ON", &gi) == FAT_OK) {                              /* take a screenshot after 4 seconds, for the test harness */
            static const char shot_args[] = { 's', 'h', 'o', 't', 0, '-', 'd', 0, '4', 0, '/', 'S', 'N', 'A', 'P', '.', 'P', 'N', 'G', 0 };
            INT64 gp = caldera_exec_args("/BIN/SHOT.ELF", 4, shot_args, sizeof shot_args, CALDERA_CAP_SCREEN | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/SHOT.ELF" : "could not start /BIN/SHOT.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/VIEW.ON", &gi) == FAT_OK) {                              /* the marker file's text is the image to open (default /SNAP.PNG) */
            static char vpath[64]; UINT32 got = 0; for (int i = 0; i < 64; ++i) vpath[i] = 0;
            if (caldera_fat_read(&sess_fs, "/ETC/VIEW.ON", 0, vpath, 60, &got) != FAT_OK) got = 0;
            while (got && (vpath[got - 1] == '\n' || vpath[got - 1] == '\r' || vpath[got - 1] == ' ')) vpath[--got] = 0;
            static char vargs[80]; int n = 0; for (const char *q = "view"; *q; ++q) vargs[n++] = *q; vargs[n++] = 0; UINT32 argc = 1;
            if (got && vpath[0] == '/') { for (UINT32 i = 0; i < got; ++i) vargs[n++] = vpath[i]; vargs[n++] = 0; argc = 2; }
            INT64 gp = caldera_exec_args("/BIN/VIEW.ELF", argc, vargs, (UINT32)n, CALDERA_CAP_GUI | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/VIEW.ELF" : "could not start /BIN/VIEW.ELF", "");
        }
        if (caldera_fat_stat(&sess_fs, "/ETC/SHELL.ON", &gi) == FAT_OK) {                        /* a program that is the desktop's top bar (the window role BAR) */
            INT64 gp = caldera_exec("/BIN/GBAR.ELF", 0, CALDERA_CAP_GUI | CALDERA_CAP_SHELL | CALDERA_CAP_DEBUG);
            log_line(gp > 0 ? "started /BIN/GBAR.ELF" : "could not start /BIN/GBAR.ELF", "");
        }
    }
    if (!caldera_sched_start(100, 1)) { log_line("could not start the frame task", ""); return 0; }
    for (;;) caldera_tasks_run(0xFFFFFFFFu);
}
