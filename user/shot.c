#include "libc.h"
#include "pngw.h"
/* shot [-d SECONDS] [PATH]: take a screenshot of the whole desktop and write it as a PNG (8-bit RGB). The screen is copied aside in one step (so it never mixes two frames) and then written row by row;
 * the pointer is not included. Without PATH the first free /SHOT0001.PNG, /SHOT0002.PNG, ... is used. Needs the screen right (CALDERA_CAP_SCREEN), which the shell passes to its children when it has it.
 * Exit: 0 ok, 1 could not capture or write, 2 usage, 3 not allowed. */
static pngw_t png;
static uint32_t row[2048];
static int out_fd = -1;
static int sink(void *ctx, const void *d, uint32_t n) { (void)ctx; return write_all(out_fd, d, n) ? 1 : 0; }
static int exists(const char *p) { caldera_user_stat st; return sys_stat(p, &st) == 0; }
int main(int argc, char **argv) {
    int delay = 0, i = 1; const char *path = 0; char auto_path[16];
    while (i < argc) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) { delay = atoi(argv[i + 1]); i += 2; if (delay < 0 || delay > 600) { eprintf("shot: delay must be 0 to 600 seconds\n"); return 2; } }
        else if (argv[i][0] == '-' && argv[i][1]) { eprintf("usage: shot [-d SECONDS] [PATH]\n"); return 2; }
        else if (!path) path = argv[i++]; else { eprintf("usage: shot [-d SECONDS] [PATH]\n"); return 2; }
    }
    if (delay) sys_sleep((uint64_t)delay * 1000);
    int64_t sz = sys_window(CALDERA_WIN_SNAPSHOT, 0, 0, 0);
    if (sz == CALDERA_E_PERM) { eprintf("shot: this program may not read the screen\n"); return 3; }
    if (sz < 0) { eprintf("shot: no screen to capture (error %d)\n", (int)sz); return 1; }
    uint32_t w = (uint32_t)(sz >> 16), h = (uint32_t)(sz & 0xFFFF);
    if (w == 0 || w > 2048 || h == 0) { eprintf("shot: unusable screen size %ux%u\n", w, h); return 1; }
    if (!path) { for (int n = 1; n < 10000; ++n) { memcpy(auto_path, "/SHOT0000.PNG", 14); int v = n; for (int k = 8; k >= 5; --k) { auto_path[k] = (char)('0' + v % 10); v /= 10; } if (!exists(auto_path)) { path = auto_path; break; } } if (!path) { eprintf("shot: no free file name\n"); return 1; } }
    out_fd = (int)sys_open(path, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (out_fd < 0) { eprintf("shot: cannot create %s (error %d)\n", path, out_fd); return 1; }
    if (pngw_begin(&png, sink, 0, w, h)) { eprintf("shot: cannot write %s\n", path); return 1; }
    for (uint32_t y = 0; y < h; ++y) {
        if (sys_window(CALDERA_WIN_READ, y, 1, (uint64_t)row) != 1) { eprintf("shot: reading row %u failed\n", y); sys_close(out_fd); return 1; }
        if (pngw_row(&png, row)) { eprintf("shot: writing %s failed at row %u (disk full?)\n", path, y); sys_close(out_fd); return 1; }
    }
    if (pngw_end(&png)) { eprintf("shot: writing %s failed\n", path); sys_close(out_fd); return 1; }
    sys_close(out_fd);
    caldera_user_stat st; sys_stat(path, &st);
    printf("shot: wrote %s (%ux%u, %u bytes)\n", path, w, h, (unsigned)st.size);
    return 0;
}
