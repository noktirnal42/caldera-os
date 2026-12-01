#include "installer.h"
#include "virtio_blk.h"
#include "virtio_bus.h"
#include "esp.h"
#include "rng_kernel.h"
#include "../../install.h"
static int vrd(void *c, UINT64 s, UINT32 n, void *b) { return caldera_vblk_read(c, s, n, b) == VBLK_OK ? 0 : -1; }
static int vwr(void *c, UINT64 s, UINT32 n, const void *b) { return caldera_vblk_write(c, s, n, b) == VBLK_OK ? 0 : -1; }
static void num(char *buf, unsigned *i, UINT64 n) { char t[20]; int l = 0; do { t[l++] = (char)('0' + n % 10); n /= 10; } while (n); while (l) buf[(*i)++] = t[--l]; }
static void say_num(void (*log)(const char *, const char *), const char *a, UINT64 n, const char *b) { char buf[160]; unsigned i = 0; for (; *a && i < 100; ++a) buf[i++] = *a; num(buf, &i, n); for (; *b && i < 150; ++b) buf[i++] = *b; buf[i] = 0; log(buf, ""); }
static const char MARK[] = "CALDERA-INSTALL-TARGET";
static int is_target(caldera_vblk *vb, UINT8 *buf) {
    if (vb->read_only || vb->capacity < CALDERA_INSTALL_MIN_SECTORS) return 0;
    if (caldera_vblk_read(vb, 0, 1, buf) != VBLK_OK) return 0;
    for (UINT32 i = 0; i < sizeof MARK - 1; ++i) if (buf[i] != (UINT8)MARK[i]) return 0;
    for (UINT32 i = sizeof MARK - 1; i < 512; ++i) if (buf[i]) return 0;
    if (caldera_vblk_read(vb, 1, 1, buf) != VBLK_OK) return 0;
    for (UINT32 i = 0; i < 512; ++i) if (buf[i]) return 0;
    return 1;
}
int caldera_installer_run(caldera_pmm *pmm, caldera_fat *system, const void *skip_ctx, void (*log)(const char *a, const char *b)) {
    caldera_vbus_dev bd;
    for (unsigned nth = 0; caldera_vbus_find(VIRTIO_ID_BLOCK, nth, &bd); ++nth) {
        if (bd.ctx == skip_ctx) continue;                                              /* the disk the system runs from is never a candidate */
        UINT64 vpages = (sizeof(caldera_vblk) + 4095) / 4096; caldera_vblk *vp = (caldera_vblk *)(UINTN)caldera_pmm_alloc_contiguous(pmm, vpages);     /* off the kernel's static memory: this runs at most once */
        if (!vp) continue;
        if (caldera_vblk_init(vp, bd.ops, bd.ctx, pmm) != VBLK_OK) { caldera_pmm_free_range(pmm, (UINT64)(UINTN)vp, vpages); continue; }
        UINT8 *probe = (UINT8 *)(UINTN)vp->dma + 512;
        if (!is_target(vp, probe)) { caldera_vblk_shutdown(vp); caldera_pmm_free_range(pmm, (UINT64)(UINTN)vp, vpages); continue; }
#define vb (*vp)
        say_num(log, "installer: target disk found, ", vb.capacity, " sectors; installing the running system");
        UINT64 work_pages = (sizeof(caldera_install_work) + 4095) / 4096, check_bytes = vb.capacity / 8 + 1, check_pages = (check_bytes + 4095) / 4096;
        caldera_install_work *w = (caldera_install_work *)(UINTN)caldera_pmm_alloc_contiguous(pmm, work_pages);
        UINT8 *check = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(pmm, check_pages);
        if (!w || !check) { log("installer: not enough memory", ""); if (w) caldera_pmm_free_range(pmm, (UINT64)(UINTN)w, work_pages); if (check) caldera_pmm_free_range(pmm, (UINT64)(UINTN)check, check_pages); caldera_vblk_shutdown(&vb); caldera_pmm_free_range(pmm, (UINT64)(UINTN)vp, vpages); return 0; }
        UINT8 ids[16 * 3 + 8];
        if (caldera_rng_kernel_read(ids, sizeof ids, 0) != 0) { log("installer: the random source is not ready; refusing to make GUIDs from nothing", ""); caldera_pmm_free_range(pmm, (UINT64)(UINTN)w, work_pages); caldera_pmm_free_range(pmm, (UINT64)(UINTN)check, check_pages); caldera_vblk_shutdown(&vb); caldera_pmm_free_range(pmm, (UINT64)(UINTN)vp, vpages); return 0; }
        UINT32 vid1 = ids[48] | ids[49] << 8 | ids[50] << 16 | (UINT32)ids[51] << 24, vid2 = ids[52] | ids[53] << 8 | ids[54] << 16 | (UINT32)ids[55] << 24;
        caldera_blockdev target = { &vb, vrd, vwr, vb.capacity }; caldera_install_report rep;
        caldera_fat *esp = caldera_esp_fs();
        if (!esp) log("installer: the running system's EFI System Partition is not reachable: the new one will hold only its folders", "");
        int r = caldera_install_system(&target, ids, ids + 16, ids + 32, vid1, vid2, esp, system, w, check, check_pages * 4096, &rep);
        if (r == INST_OK && caldera_vblk_flush(&vb) != VBLK_OK) r = INST_E_COPY;
        if (r == INST_OK) {
            say_num(log, "installer: EFI System Partition sectors ", rep.esp_first, ""); say_num(log, "installer:   ... to ", rep.esp_last, "");
            say_num(log, "installer: system partition sectors ", rep.sys_first, ""); say_num(log, "installer:   ... to ", rep.sys_last, "");
            say_num(log, "installer: ESP: ", rep.files[0], " files, "); say_num(log, "installer:   ", rep.bytes[0], " bytes copied");
            say_num(log, "installer: system: ", rep.files[1], " files, "); say_num(log, "installer:   ", rep.bytes[1], " bytes copied");
            log("installer: done: both volumes written and checked clean", "");
        } else {
            say_num(log, "installer: FAILED at step ", (UINT64)rep.stage, " (1 layout, 2 partition table, 3 format, 4 mount, 5 copy ESP, 6 copy system, 7 check)");
            say_num(log, "installer:   error ", (UINT64)(r < 0 ? -r : r), " driver detail "); say_num(log, "installer:   detail ", (UINT64)(rep.detail < 0 ? -rep.detail : rep.detail), ""); log("installer:   while handling ", rep.failed);
        }
        caldera_pmm_free_range(pmm, (UINT64)(UINTN)w, work_pages); caldera_pmm_free_range(pmm, (UINT64)(UINTN)check, check_pages);
        caldera_vblk_shutdown(&vb); caldera_pmm_free_range(pmm, (UINT64)(UINTN)vp, vpages);
        return r == INST_OK;
    }
    return 0;
}
#undef vb
