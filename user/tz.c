#include "libc.h"
/* tz [-s | -l | NAME]: the system time zone. Zones are TZif files (the tz database's compiled format) under /ETC/ZONEINFO, one per name such as America/New_York.
 *   (nothing)  show the current zone's name (from /ETC/TZ) and its offset now
 *   NAME       switch to that zone and remember it in /ETC/TZ (needs the TIME right)
 *   -s         apply /ETC/TZ to the kernel (init runs this at boot; silent when there is no /ETC/TZ)
 *   -l         list the zones installed
 * Exit: 0 ok, 1 unknown or refused zone, 2 usage, 3 not allowed. */
#define ZDIR "/ETC/ZONEINFO"
static char blob[CALDERA_ZONE_MAX + 1];
static int valid_name(const char *n) { if (!n[0] || strlen(n) > 60 || n[0] == '/') return 0; for (const char *p = n; *p; ++p) { if (p[0] == '.' && p[1] == '.') return 0; if (!(*p == '/' || *p == '_' || *p == '-' || *p == '+' || *p == '.' || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) return 0; } return 1; }
static int load(const char *name, int quiet) {
    char path[96]; int n = 0; const char *d = ZDIR "/"; while (*d) path[n++] = *d++; for (const char *p = name; *p && n < 94; ++p) path[n++] = *p; path[n] = 0;
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) { if (!quiet) eprintf("tz: no such zone: %s\n", name); return 1; }
    int64_t len = 0, r;
    while (len < (int64_t)sizeof blob && (r = sys_read(fd, blob + len, (uint64_t)(sizeof blob - (size_t)len))) > 0) len += r;
    sys_close(fd);
    if (len <= 0 || len > CALDERA_ZONE_MAX) { eprintf("tz: %s is not a usable zone file\n", name); return 1; }
    r = sys_clock_setzone(blob, (uint64_t)len);
    if (r == CALDERA_E_PERM) { eprintf("tz: this program may not set the time zone\n"); return 3; }
    if (r < 0) { eprintf("tz: the kernel refused %s (corrupt or unsupported zone file)\n", name); return 1; }
    return 0;
}
static int list_dir(const char *dir, const char *prefix) {
    int64_t fd = sys_open(dir, CALDERA_O_RDONLY); if (fd < 0) return 1;
    caldera_user_dirent e;
    while (sys_readdir(fd, &e) == 1) {
        if (e.name[0] == '.') continue;
        char sub[128], shown[96]; int a = 0, b = 0;
        for (const char *p = dir; *p && a < 100; ++p) sub[a++] = *p; sub[a++] = '/'; for (const char *p = e.name; *p && a < 126; ++p) sub[a++] = *p; sub[a] = 0;
        for (const char *p = prefix; *p && b < 60; ++p) shown[b++] = *p; for (const char *p = e.name; *p && b < 94; ++p) shown[b++] = *p;
        if (e.is_dir) { if (b < 90) { shown[b++] = '/'; shown[b] = 0; } list_dir(sub, shown); } else { shown[b] = 0; printf("%s\n", shown); }
    }
    sys_close(fd); return 0;
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "-l")) { list_dir(ZDIR, ""); return 0; }
    if (argc == 2 && !strcmp(argv[1], "-s")) {
        int64_t fd = sys_open("/ETC/TZ", CALDERA_O_RDONLY); if (fd < 0) return 0;
        char name[64]; int64_t n = sys_read(fd, name, sizeof name - 1); sys_close(fd); if (n <= 0) return 0;
        while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == ' ')) --n; name[n] = 0;
        if (!valid_name(name)) { eprintf("tz: /ETC/TZ holds an invalid zone name\n"); return 1; }
        return load(name, 0);
    }
    if (argc == 2 && argv[1][0] != '-') {
        if (!valid_name(argv[1])) { eprintf("tz: invalid zone name\n"); return 2; }
        int rc = load(argv[1], 0);
        if (rc) return rc;
        int64_t fd = sys_open("/ETC/TZ", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
        if (fd < 0) { eprintf("tz: switched, but cannot remember it in /ETC/TZ (error %d)\n", (int)fd); return 1; }
        sys_write(fd, argv[1], strlen(argv[1])); sys_write(fd, "\n", 1); sys_close(fd);
        return 0;
    }
    if (argc != 1) { eprintf("usage: tz [-s | -l | NAME]\n"); return 2; }
    char name[64] = "UTC"; int64_t fd = sys_open("/ETC/TZ", CALDERA_O_RDONLY);
    if (fd >= 0) { int64_t n = sys_read(fd, name, sizeof name - 1); sys_close(fd); if (n > 0) { while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == ' ')) --n; name[n] = 0; } }
    caldera_time_info ti; if (sys_clock_info(&ti) < 0) return 1;
    int a = ti.utoff < 0 ? -ti.utoff : ti.utoff;
    printf("%s (%s, UTC%c%02d:%02d%s)\n", name, ti.abbr, ti.utoff < 0 ? '-' : '+', a / 3600, a % 3600 / 60, ti.isdst ? ", daylight saving time" : "");
    return 0;
}
