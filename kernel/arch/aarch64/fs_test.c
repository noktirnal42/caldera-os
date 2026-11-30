#include "console_in.h"
#include "netsvc.h"
#include "fs_test.h"
#include "../../fat.h"
#include "../../gpt.h"
#include "process_kernel.h"
#include "task.h"

static int bd_read(void *c, UINT64 s, UINT32 n, void *b) { return caldera_vblk_read(c, s, n, b) == VBLK_OK ? 0 : -1; }
static int bd_write(void *c, UINT64 s, UINT32 n, const void *b) { return caldera_vblk_write(c, s, n, b) == VBLK_OK ? 0 : -1; }

/* The fixture's file contents: byte i of a file with seed s. Must match tests/fat_fixture.py. */
static UINT8 pat(UINT64 seed, UINT64 i) { return (UINT8)((seed * 31 + i * 7 + (i >> 8) * 13) & 0xFF); }

int caldera_disk_is_gpt(caldera_vblk *vb, UINT8 *buf) {
    static const char sig[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
    if (caldera_vblk_read(vb, 1, 1, buf) != VBLK_OK) return 0;
    for (int i = 0; i < 8; ++i) if (buf[i] != (UINT8)sig[i]) return 0;
    return 1;
}

static int verify_file(caldera_fat *fs, UINT8 *buf, const char *path, UINT32 size, UINT64 seed, UINT64 *bytes) {
    UINT32 off = 0;
    while (off < size || off == 0) {
        UINT32 got = 0, want = size - off < 4096 ? size - off : 4096;
        if (caldera_fat_read(fs, path, off, buf, want, &got) != FAT_OK || got != want) return 0;
        for (UINT32 i = 0; i < got; ++i) if (buf[i] != pat(seed, off + i)) return 0;
        *bytes += got;
        off += want;
        if (want == 0) break;
    }
    UINT32 extra = 99;                                      /* reading at the end returns nothing */
    return caldera_fat_read(fs, path, size, buf, 10, &extra) == FAT_OK && extra == 0;
}

static int last_error;
static int put_file(caldera_fat *fs, UINT8 *buf, UINT32 buf_size, const char *path, UINT32 size, UINT64 seed) {
    if (size > buf_size) return 0;
    for (UINT32 i = 0; i < size; ++i) buf[i] = pat(seed, i);
    last_error = caldera_fat_write_file(fs, path, buf, size);
    return last_error == FAT_OK;
}

typedef struct { UINT32 n; int found_file030; } count_ctx;
static int count_visit(void *c, const caldera_fat_info *info) {
    count_ctx *k = c;
    ++k->n;
    const char *want = "file030 with a longer name.txt", *a = info->name;
    int same = 1;
    for (UINT32 i = 0;; ++i) { if (a[i] != want[i]) { same = 0; break; } if (!a[i]) break; }
    if (same) k->found_file030 = 1;
    return 0;
}

/* Run /BIN/INIT.ELF from the mounted volume. It starts and waits for other programs from the same volume and reports
 * through its exit code (0 = every check it makes passed). Everything must be cleaned up afterwards: no process left, no page leaked. */
static int loopback_result;
static void loopback_task(void *arg) { (void)arg; loopback_result = caldera_console_in_loopback_test(); }
static int loopback_scenario(void) {
    loopback_result = 0;
    int ok = caldera_tasks_init() && caldera_task_create(loopback_task, 0) >= 0 && caldera_sched_start(1000, 1);
    if (ok) {
        caldera_sched_set_watchdog(3000);
        ok = caldera_tasks_run(1000000) == 1 && !caldera_sched_watchdog_fired();
        caldera_sched_stop();
    }
    caldera_console_in_shutdown();
    caldera_tasks_init();
    return ok && loopback_result;
}

/* Stand-in for a person at the keyboard: types into the console through the same line discipline the UART interrupt feeds. */
static void type_text(const char *s) { for (; *s; ++s) caldera_console_in_inject((UINT8)*s); }
static void typist(void *arg) {
    (void)arg;
    caldera_task_sleep(15); type_text("echo abX\x7f" "c\r");          /* backspace edits the line: the shell sees "echo abc" */
    caldera_task_sleep(15); type_text("exit 4\r");
    caldera_task_sleep(30); type_text("false\r"); caldera_console_in_inject(0x04);   /* Ctrl-D at an empty prompt ends the session */
}

static int exec_scenario(caldera_fat *fs, caldera_pmm *pmm, caldera_fs_report *r) {
    UINT64 free0 = caldera_pmm_free_count(pmm);
    caldera_exec_set_volume(fs, pmm);
    int ok = caldera_tasks_init() && caldera_console_in_init(), finished_flag = -9, dog_flag = 0;
    ok = ok && caldera_task_create(typist, 0) >= 0;
    int net_up = ok && caldera_netsvc_start(pmm);
    if (net_up) { caldera_exec_set_net(caldera_netsvc_ops()); ok = caldera_task_create(caldera_netsvc_pump_task, 0) >= 0; }
    INT64 pid = ok ? caldera_exec("/BIN/INIT.ELF", 0, CALDERA_CAP_SPAWN | CALDERA_CAP_DEBUG | CALDERA_CAP_NET | CALDERA_CAP_BOOT | CALDERA_CAP_TIME) : -1;
    ok = ok && pid > 0 && caldera_sched_start(1000, 1);
    if (ok) {
        caldera_sched_set_watchdog(40000);       /* generous: the socket tests wait on timeouts of their own */
        int finished = caldera_tasks_run(1000000);
        finished_flag = finished; dog_flag = caldera_sched_watchdog_fired();
        ok = finished == 1 && !dog_flag;
        caldera_sched_stop();
    }
    caldera_process *init = pid > 0 ? caldera_process_lookup((UINT32)pid) : 0;
    if (!(ok && init && init->state == PROC_EXITED && init->exit_code == 0)) {      /* say what happened: a failure here is hard to guess at */
        static const char hexd[] = "0123456789ABCDEF";
        struct { const char *label; UINT64 v; } f[] = { { "pid=", (UINT64)pid }, { " state=", init ? (UINT64)init->state : 99 }, { " exit=", init ? (UINT64)init->exit_code : 0 },
                                                       { " esr=", init ? init->fault_esr : 0 }, { " finished=", (UINT64)finished_flag }, { " watchdog=", (UINT64)dog_flag } };
        caldera_console_write("CALDERA ARM64:   exec scenario:", 31);
        for (UINT32 k = 0; k < 6; ++k) {
            UINT32 n = 0; while (f[k].label[n]) ++n;
            caldera_console_write(f[k].label, n);
            char h[18]; for (int i = 0; i < 16; ++i) h[i] = hexd[(f[k].v >> (60 - 4 * i)) & 15];
            caldera_console_write(h, 16);
        }
        caldera_console_write("\r\n", 2);
    }
    ok = ok && init && init->state == PROC_EXITED && init->exit_code == 0;
    r->exec_children = caldera_process_table_used();
    caldera_process_reap_orphans();                       /* init itself: its parent is the kernel */
    ok = ok && caldera_process_table_used() == 0;
    caldera_exec_set_net(0);
    caldera_netsvc_stop();
    caldera_exec_set_volume(0, 0);
    caldera_console_in_shutdown();
    caldera_tasks_init();
    r->exec_ok = ok;
    return ok && caldera_pmm_free_count(pmm) == free0;
}

int caldera_fs_test(caldera_vblk *vb, caldera_pmm *pmm, caldera_fs_report *rep) {
    caldera_fs_report r = {0};
    UINT64 pages = 32;
    UINT8 *mem = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(pmm, pages);
    if (!mem) return 0;
    UINT8 *buf = mem, *scratch = mem + 16 * 4096;           /* 64 KiB data buffer, 64 KiB for the checker's cluster bitmap */
    UINT32 buf_size = 16 * 4096;
    int ok = 1;
    caldera_blockdev disk = { vb, bd_read, vb->read_only ? 0 : bd_write, vb->capacity };
    caldera_gpt gpt;
    r.stage = 1;
    int gr = caldera_gpt_read(&disk, &gpt);
    r.fat_error = (UINT32)-gr;
    ok = ok && gr == GPT_OK && gpt.count == 1;
    r.partitions = gpt.count;
    caldera_blockdev part;
    caldera_blockview view;
    ok = ok && caldera_blockdev_window(&part, &view, &disk, gpt.parts[0].first_lba, gpt.parts[0].last_lba - gpt.parts[0].first_lba + 1);
    caldera_fat fs;
    if (ok) r.stage = 2;
    int mr = ok ? caldera_fat_mount(&fs, &part) : 0;
    if (ok && mr != FAT_OK) r.fat_error = (UINT32)-mr;
    ok = ok && mr == FAT_OK && fs.sectors_per_cluster == 1;
    if (ok) r.stage = 3;

    /* The files mtools put on the disk, through GPT, the partition window, virtio-blk and the FAT driver. */
    ok = ok && verify_file(&fs, buf, "/HELLO.TXT", 14, 1, &r.bytes_verified) && ++r.files_verified;
    ok = ok && verify_file(&fs, buf, "/A long file name with spaces.txt", 1000, 2, &r.bytes_verified) && ++r.files_verified;
    ok = ok && verify_file(&fs, buf, "/mixedcase.NAME.dat", 513, 3, &r.bytes_verified) && ++r.files_verified;   /* case-insensitive */
    ok = ok && verify_file(&fs, buf, "/big.bin", 300001, 6, &r.bytes_verified) && ++r.files_verified;           /* ~600 clusters */
    ok = ok && verify_file(&fs, buf, "/docs/deep/deeper/file.bin", 70000, 8, &r.bytes_verified) && ++r.files_verified;
    ok = ok && verify_file(&fs, buf, "/many/file030 with a longer name.txt", 40, 130, &r.bytes_verified) && ++r.files_verified;
    ok = ok && verify_file(&fs, buf, "/empty.txt", 0, 4, &r.bytes_verified) && ++r.files_verified;
    count_ctx k = {0, 0};
    ok = ok && caldera_fat_list(&fs, "/many", count_visit, &k) == FAT_OK && k.n == 60 && k.found_file030;
    caldera_fat_info info;
    ok = ok && caldera_fat_stat(&fs, "/nope", &info) == FAT_E_NOTFOUND && caldera_fat_stat(&fs, "/HELLO.TXT/x", &info) == FAT_E_NOTDIR;

    if (ok) r.stage = 4;
    caldera_fat_report before, after;
    ok = ok && caldera_fat_check(&fs, scratch, 16 * 4096, &before) == FAT_OK;
    r.clusters_free_before = before.free_clusters;
    if (ok) r.stage = 5;
    if (!vb->read_only) {
        /* Writes: new short and long names, replacing, growing past a directory cluster, directories, and removal. */
        r.stage = 10;
        ok = ok && put_file(&fs, buf, buf_size, "/KERNEL.TXT", 777, 201) && ++r.files_written;
        if (ok) r.stage = 11;
        ok = ok && put_file(&fs, buf, buf_size, "/written by the caldera kernel.dat", 30000, 202) && ++r.files_written;
        if (ok) r.stage = 12;
        ok = ok && put_file(&fs, buf, buf_size, "/HELLO.TXT", 5000, 203) && ++r.files_written;            /* replace, larger */
        if (ok) r.stage = 13;
        { int mk = ok ? caldera_fat_mkdir(&fs, "/caldera dir") : 0; if (ok && mk != FAT_OK) last_error = mk; ok = ok && mk == FAT_OK; }
        if (ok) r.stage = 14;
        for (UINT32 i = 0; ok && i < 40; ++i) {                                                           /* more entries than one cluster holds */
            char path[64] = "/caldera dir/entry number 000.txt";
            path[26] = (char)('0' + i / 100); path[27] = (char)('0' + (i / 10) % 10); path[28] = (char)('0' + i % 10);
            ok = put_file(&fs, buf, buf_size, path, 1 + i * 11, 300 + i) && ++r.files_written;
        }
        if (ok) r.stage = 15;
        ok = ok && verify_file(&fs, buf, "/KERNEL.TXT", 777, 201, &r.bytes_verified);
        ok = ok && verify_file(&fs, buf, "/written by the caldera kernel.dat", 30000, 202, &r.bytes_verified);
        ok = ok && verify_file(&fs, buf, "/HELLO.TXT", 5000, 203, &r.bytes_verified);
        ok = ok && verify_file(&fs, buf, "/caldera dir/entry number 039.txt", 1 + 39 * 11, 339, &r.bytes_verified);
        ok = ok && verify_file(&fs, buf, "/big.bin", 300001, 6, &r.bytes_verified);                       /* untouched by all that */
        if (ok) r.stage = 16;
        ok = ok && caldera_fat_remove(&fs, "/caldera dir") == FAT_E_NOTEMPTY;
        if (ok) r.stage = 17;
        for (UINT32 i = 0; ok && i < 40; ++i) {
            char path[64] = "/caldera dir/entry number 000.txt";
            path[26] = (char)('0' + i / 100); path[27] = (char)('0' + (i / 10) % 10); path[28] = (char)('0' + i % 10);
            ok = caldera_fat_remove(&fs, path) == FAT_OK;
        }
        if (ok) r.stage = 18;
        ok = ok && caldera_fat_remove(&fs, "/caldera dir") == FAT_OK;
        ok = ok && caldera_fat_remove(&fs, "/written by the caldera kernel.dat") == FAT_OK;
        if (ok) r.stage = 19;
        ok = ok && caldera_fat_check(&fs, scratch, 16 * 4096, &after) == FAT_OK;                           /* no leaks, FAT copies agree */
        r.clusters_free_after = after.free_clusters;
        if (ok) r.stage = 20;
        r.fat_error = (UINT32)-last_error;
        /* HELLO.TXT grew from 1 to 10 clusters and KERNEL.TXT took 2: 11 clusters. The root directory may also have grown by
         * one cluster for the new entries, and directories never shrink after deletions, so 12 is just as correct. */
        UINT64 used = before.free_clusters - after.free_clusters;
        ok = ok && (used == 11 || used == 12);
        ok = ok && caldera_vblk_flush(vb) == VBLK_OK;
    }
    if (ok) r.stage = 21;
    if (ok) {                                             /* the UART receive interrupt path, through the PL011's loopback mode */
        int lb = loopback_scenario();
        if (!lb) caldera_console_write("CALDERA ARM64:   console input loopback test FAILED\r\n", 55);
        ok = lb;
    }
    if (ok) ok = exec_scenario(&fs, pmm, &r);
    if (ok) r.stage = 0;
    caldera_pmm_free_range(pmm, (UINT64)(UINTN)mem, pages);
    if (rep) *rep = r;
    return ok;
}
