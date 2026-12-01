#include "install.h"
static const UINT8 ESP_TYPE[16] = { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B };   /* C12A7328-F81F-11D2-BA4B-00A0C93EC93B, as stored */
static const UINT8 SYS_TYPE[16] = { 0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 };   /* EBD0A0A2-B9E5-4433-87C0-68B6B72699C7 (basic data) until Caldera has its own */
static UINT32 slen(const char *s) { UINT32 n = 0; while (s[n]) ++n; return n; }
static void scpy(char *d, const char *s) { UINT32 i = 0; while ((d[i] = s[i])) ++i; }

int caldera_install_layout(UINT64 total, UINT64 *ef, UINT64 *el, UINT64 *sf, UINT64 *sl) {
    if (total < CALDERA_INSTALL_MIN_SECTORS) return INST_E_SMALL;
    UINT64 e1 = 2048, e2 = 2048 + CALDERA_INSTALL_ESP_SECTORS - 1, s1 = e2 + 1;
    UINT64 s2 = (total - 33) / 2048 * 2048 - 1;                                    /* the last whole MiB before the backup table */
    if (s2 < s1 || s2 > total - 34 || s2 - s1 + 1 < 36u * 2048u) return INST_E_SMALL;
    *ef = e1; *el = e2; *sf = s1; *sl = s2; return INST_OK;
}

static int collect(void *ctx, const caldera_fat_info *i) {                       /* entries number skip .. skip + BATCH - 1 of the directory, without "." and ".." */
    caldera_install_level *l = ctx;
    if ((i->name[0] == '.' && i->name[1] == 0) || (i->name[0] == '.' && i->name[1] == '.' && i->name[2] == 0)) return 0;
    if (l->skip) { --l->skip; return 0; }
    caldera_install_ent *e = &l->e[l->n++]; scpy(e->name, i->name); e->size = i->size; e->wdate = i->wdate; e->wtime = i->wtime; e->is_dir = (i->attr & CALDERA_FAT_ATTR_DIR) != 0;
    return l->n >= CALDERA_INSTALL_BATCH;
}
static int join(char *out, UINT32 cap, const char *dir, const char *name) {
    UINT32 a = slen(dir), b = slen(name);
    if (a + 1 + b + 1 > cap) return -1;
    for (UINT32 i = 0; i < a; ++i) out[i] = dir[i];
    UINT32 k = a; if (!(a == 1 && dir[0] == '/')) out[k++] = '/';
    for (UINT32 i = 0; i < b; ++i) out[k++] = name[i];
    out[k] = 0; return 0;
}
int caldera_install_copy_tree(caldera_fat *src, caldera_fat *dst, const char *path, caldera_install_work *w, unsigned depth, UINT32 *files, UINT32 *dirs, UINT64 *bytes, caldera_install_report *r) {
    if (depth >= CALDERA_INSTALL_DEPTH) { scpy(r->failed, path); return INST_E_DEEP; }
    caldera_install_level *l = &w->lv[depth]; UINT32 done = 0;
    for (;;) {
        l->n = 0; l->skip = done;
        if (w->enter) w->enter(w->hook_ctx);
        int lr = caldera_fat_list(src, path, collect, l);
        if (w->leave) w->leave(w->hook_ctx);
        if (lr != FAT_OK) { scpy(r->failed, path); r->detail = lr; return INST_E_COPY; }
        for (UINT32 k = 0; k < l->n; ++k) {
            const caldera_install_ent *e = &l->e[k]; char child[CALDERA_INSTALL_PATH];
            if (join(child, sizeof child, path, e->name)) { scpy(r->failed, path); return INST_E_NAME; }
            if (w->skip && w->skip(child)) continue;
            caldera_fat_set_time(dst, e->wdate ? caldera_fat_dos_to_unix(e->wdate, e->wtime) : 0);                    /* the copy keeps the source's modification time */
            if (e->is_dir) {
                int m = caldera_fat_mkdir(dst, child); if (m != FAT_OK) { scpy(r->failed, child); r->detail = m; return INST_E_COPY; }
                ++*dirs;
                int c = caldera_install_copy_tree(src, dst, child, w, depth + 1, files, dirs, bytes, r); if (c != INST_OK) return c;
            } else {
                int m = caldera_fat_write_file(dst, child, "", 0); if (m != FAT_OK) { scpy(r->failed, child); r->detail = m; return INST_E_COPY; }
                for (UINT64 off = 0; off < e->size; ) {
                    UINT32 got = 0, want = e->size - off > sizeof w->copy ? (UINT32)sizeof w->copy : (UINT32)(e->size - off);
                    if (w->enter) w->enter(w->hook_ctx);
                    int rr = caldera_fat_read(src, child, off, w->copy, want, &got);
                    if (w->leave) w->leave(w->hook_ctx); if (rr != FAT_OK || got != want) { scpy(r->failed, child); r->detail = rr; return INST_E_COPY; }
                    UINT32 put = 0; rr = caldera_fat_write_at(dst, child, off, w->copy, got, &put); if (rr != FAT_OK || put != got) { scpy(r->failed, child); r->detail = rr; return INST_E_COPY; }
                    off += got;
                }
                ++*files; *bytes += e->size;
            }
        }
        if (l->n < CALDERA_INSTALL_BATCH) break;                                                                     /* the last batch */
        done += l->n;
    }
    return INST_OK;
}

static int fail(caldera_install_report *r, int stage, int code, int detail) { r->stage = stage; r->detail = detail; return code; }
int caldera_install_system(const caldera_blockdev *target, const UINT8 disk_guid[16], const UINT8 esp_guid[16], const UINT8 sys_guid[16], UINT32 esp_volume_id, UINT32 sys_volume_id,
                           caldera_fat *src_esp, caldera_fat *src_sys, caldera_install_work *w, UINT8 *check, UINT64 check_bytes, caldera_install_report *r) {
    if (!target || !target->write || !disk_guid || !esp_guid || !sys_guid || !src_sys || !w || !check || !r) return INST_E_ARG;
    UINT8 *z = (UINT8 *)r; for (UINT32 i = 0; i < sizeof *r; ++i) z[i] = 0;
    if (check_bytes < target->sectors / 8 + 1) return fail(r, 0, INST_E_ARG, 0);
    r->stage = 1;
    int lr = caldera_install_layout(target->sectors, &r->esp_first, &r->esp_last, &r->sys_first, &r->sys_last); if (lr != INST_OK) return fail(r, 1, lr, 0);
    caldera_gpt_partition p[2]; for (UINT32 i = 0; i < sizeof p; ++i) ((UINT8 *)p)[i] = 0;
    for (int k = 0; k < 16; ++k) { p[0].type_guid[k] = ESP_TYPE[k]; p[0].unique_guid[k] = esp_guid[k]; p[1].type_guid[k] = SYS_TYPE[k]; p[1].unique_guid[k] = sys_guid[k]; }
    p[0].first_lba = r->esp_first; p[0].last_lba = r->esp_last; scpy(p[0].name, "CALDERA ESP");
    p[1].first_lba = r->sys_first; p[1].last_lba = r->sys_last; scpy(p[1].name, "Caldera system");
    r->stage = 2;
    int g = caldera_gpt_format(target, disk_guid, p, 2, w->gpt); if (g != GPTW_OK) return fail(r, 2, INST_E_GPT, g);
    const UINT64 first[2] = { r->esp_first, r->sys_first }, last[2] = { r->esp_last, r->sys_last }; const char *label[2] = { "CALDERA ESP", "CALDERAFS" }; const UINT32 vid[2] = { esp_volume_id, sys_volume_id };
    r->stage = 3;
    for (int i = 0; i < 2; ++i) {
        if (!caldera_blockdev_window(&w->part[i], &w->view[i], target, first[i], last[i] - first[i] + 1)) return fail(r, 3, INST_E_FORMAT, i);
        int f = caldera_fat32_format(&w->part[i], (UINT32)first[i], label[i], vid[i], w->fmt); if (f != FATFMT_OK) return fail(r, 3, INST_E_FORMAT, f);
        int m = caldera_fat_mount(&w->dst[i], &w->part[i]); if (m != FAT_OK) return fail(r, 4, INST_E_MOUNT, m);
    }
    r->stage = 5;
    if (src_esp) { int c = caldera_install_copy_tree(src_esp, &w->dst[0], "/", w, 0, &r->files[0], &r->dirs[0], &r->bytes[0], r); if (c != INST_OK) { r->stage = 5; return c; } }
    else { caldera_fat_mkdir(&w->dst[0], "/EFI"); caldera_fat_mkdir(&w->dst[0], "/EFI/BOOT"); caldera_fat_mkdir(&w->dst[0], "/EFI/CALDERA"); }
    if (w->finish_esp && w->finish_esp(&w->dst[0]) != 0) { scpy(r->failed, "/EFI/CALDERA/BOOT.CFG"); return INST_E_COPY; }
    r->stage = 6;
    { int c = caldera_install_copy_tree(src_sys, &w->dst[1], "/", w, 0, &r->files[1], &r->dirs[1], &r->bytes[1], r); if (c != INST_OK) { r->stage = 6; return c; } }
    if (w->finish_sys && w->finish_sys(&w->dst[1]) != 0) { scpy(r->failed, "/ETC/SETUP.ON"); r->stage = 6; return INST_E_COPY; }
    r->stage = 7;
    for (int i = 0; i < 2; ++i) { caldera_fat_report fr; int c = caldera_fat_check(&w->dst[i], check, check_bytes, &fr); if (c != FAT_OK) return fail(r, 7, INST_E_CHECK, c); }
    return INST_OK;
}
