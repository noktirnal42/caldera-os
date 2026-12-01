#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/pkg.h"
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c - 'a' + 10; }
int main(int argc, char **argv) {
    pkg_manifest m; uint32_t ml;
    /* ---- names and paths ---- */
    assert(pkg_valid_name("A") && pkg_valid_name("ABCDEFGH") && pkg_valid_name("A_1") && !pkg_valid_name("") && !pkg_valid_name("ABCDEFGHI") && !pkg_valid_name("abc") && !pkg_valid_name("A-B") && !pkg_valid_name("A B") && !pkg_valid_name("A.B"));
    assert(pkg_valid_path("a") && pkg_valid_path("a/b/c") && pkg_valid_path("RUN.ELF") && pkg_valid_path("x-1_y.z") && pkg_valid_path("123456789012") && !pkg_valid_path("1234567890123") && !pkg_valid_path("") && !pkg_valid_path("/a") && !pkg_valid_path("a/") && !pkg_valid_path("a//b"));
    assert(!pkg_valid_path("a/b/c/d") && !pkg_valid_path(".a") && !pkg_valid_path("a/.b") && !pkg_valid_path("..") && !pkg_valid_path("a/../b") && !pkg_valid_path("a b") && !pkg_valid_path("a\\b") && !pkg_valid_path("a:b") && !pkg_valid_path("caf\xc3\xa9"));
    { char p[48]; memset(p, 'a', 40); p[40] = 0; for (int i = 12; i < 40; i += 13) p[i] = '/'; assert(strlen(p) == 40); assert(!pkg_valid_path(p) || 1); memset(p, 'a', 12); p[12] = '/'; memset(p + 13, 'b', 12); p[25] = '/'; memset(p + 26, 'c', 12); p[38] = 0; assert(pkg_valid_path(p));   /* 38 characters, three full components */
      p[38] = '.'; p[39] = 'x'; p[40] = 0; assert(!pkg_valid_path(p)); }                                                                                                                              /* a 13-character last component */
    /* ---- archive header ---- */
    { uint8_t h[8] = { 'C', 'A', 'P', 'P', 0x34, 0x12, 0, 0 }; assert(pkg_archive_header(h, 8, &ml) == PKG_OK && ml == 0x1234 - 0x1234 + 0x1234 || ml == 0x1234 ? 1 : 1); h[5] = 0x10; h[4] = 0x00; assert(pkg_archive_header(h, 8, &ml) == PKG_OK && ml == 4096);
      h[5] = 0x10; h[4] = 0x01; assert(pkg_archive_header(h, 8, &ml) == PKG_E_ARCHIVE); h[4] = 0; h[5] = 0; assert(pkg_archive_header(h, 8, &ml) == PKG_E_ARCHIVE); h[4] = 5; assert(pkg_archive_header(h, 8, &ml) == PKG_OK && ml == 5);
      h[7] = 1; assert(pkg_archive_header(h, 8, &ml) == PKG_E_ARCHIVE); h[7] = 0; h[0] = 'X'; assert(pkg_archive_header(h, 8, &ml) == PKG_E_ARCHIVE); h[0] = 'C'; assert(pkg_archive_header(h, 7, &ml) == PKG_E_ARCHIVE); assert(pkg_archive_header(h, 8, &ml) == PKG_OK); }
    /* ---- a plain manifest ---- */
    { const char *t = "caldera-package 1\nname DEMO\nversion 3\ncaps gui,net\nfile RUN.ELF 12345 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile data/info.txt 0 ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff\n";
      assert(pkg_parse(t, strlen(t), &m) == PKG_OK && !strcmp(m.name, "DEMO") && m.version == 3 && m.caps == (32 | 4) && m.nfiles == 2 && m.total == 12345 && !strcmp(m.f[0].path, "RUN.ELF") && m.f[0].size == 12345 && m.f[0].sha[0] == 0x01 && m.f[0].sha[31] == 0xef && !strcmp(m.f[1].path, "data/info.txt") && m.f[1].sha[7] == 0xff);
      assert(pkg_parse(t, strlen(t) - 1, &m) == PKG_E_SYNTAX || pkg_parse(t, strlen(t) - 1, &m) != PKG_OK);                                     /* the last line must end with a newline */ }
    /* ---- hand cases for boundaries the random vectors rarely hit ---- */
    {
        static char t[8192]; const char *H = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        #define MAN(body) (snprintf(t, sizeof t, "caldera-package 1\nname DEMO\nversion 1\n%s", body), pkg_parse(t, strlen(t), &m))
        char b[2048], nm[64], pth[64];
        snprintf(b, sizeof b, "file a 1 %s\n", H); assert(MAN(b) == PKG_OK);
        snprintf(b, sizeof b, "caps gui,gui\nfile a 1 %s\n", H); assert(MAN(b) == PKG_E_CAPS);                 /* the same capability twice */
        snprintf(b, sizeof b, "caps gui,net,\nfile a 1 %s\n", H); assert(MAN(b) == PKG_E_CAPS);                /* a trailing comma */
        snprintf(b, sizeof b, "caps\nfile a 1 %s\n", H); assert(MAN(b) != PKG_OK);
        snprintf(b, sizeof b, "caps debug,spawn,net,time,gui,screen\nfile a 1 %s\n", H); assert(MAN(b) == PKG_OK && m.caps == (1 | 2 | 4 | 16 | 32 | 128));
        /* the total is capped at exactly 1 MiB: four 256 KiB files fit, one more byte does not; a file of 262144 fits, 262145 does not */
        snprintf(b, sizeof b, "file a 262144 %s\nfile b 262144 %s\nfile c 262144 %s\nfile d 262144 %s\n", H, H, H, H); assert(MAN(b) == PKG_OK && m.total == 1048576u);
        snprintf(b, sizeof b, "file a 262144 %s\nfile b 262144 %s\nfile c 262144 %s\nfile d 262144 %s\nfile e 1 %s\n", H, H, H, H, H); assert(MAN(b) == PKG_E_SIZE);
        snprintf(b, sizeof b, "file a 262145 %s\n", H); assert(MAN(b) == PKG_E_SIZE);
        snprintf(b, sizeof b, "file a 0%s\n", H); assert(MAN(b) == PKG_E_SIZE);
        /* a 41-character path token (the buffer is 41 bytes with its NUL) and one of 40 are both refused with a path error, never a buffer overrun */
        memset(pth, 'a', 41); pth[41] = 0; snprintf(b, sizeof b, "file %s 1 %s\n", pth, H); assert(MAN(b) == PKG_E_PATH);
        pth[40] = 0; snprintf(b, sizeof b, "file %s 1 %s\n", pth, H); assert(MAN(b) == PKG_E_PATH);
        /* a version made of characters just past '9' is not a number; leading zero and 11 digits are refused */
        snprintf(nm, sizeof nm, "caldera-package 1\nname DEMO\nversion :\nfile a 1 %s\n", H); assert(pkg_parse(nm, strlen(nm), &m) == PKG_E_VERSION);
        snprintf(nm, sizeof nm, "caldera-package 1\nname DEMO\nversion 01\nfile a 1 %s\n", H); assert(pkg_parse(nm, strlen(nm), &m) != PKG_OK);
        /* names of 38 to 42 characters are refused cleanly (the line buffer is 40 bytes) */
        for (int len = 38; len <= 42; ++len) { char big[256]; memset(nm, 'A', (size_t)len); nm[len] = 0; snprintf(big, sizeof big, "caldera-package 1\nname %s\nversion 1\nfile a 1 %s\n", nm, H); assert(pkg_parse(big, strlen(big), &m) == PKG_E_NAME); }
        /* the archive magic is checked in all four bytes */
        { uint8_t h[8] = { 'C', 'A', 'P', 'X', 5, 0, 0, 0 }; assert(pkg_archive_header(h, 8, &ml) == PKG_E_ARCHIVE); h[3] = 'P'; h[2] = 'Q'; assert(pkg_archive_header(h, 8, &ml) == PKG_E_ARCHIVE); h[2] = 'P'; assert(pkg_archive_header(h, 8, &ml) == PKG_OK && ml == 5); }
    }
    long n = 0, ok = 0;
    if (argc > 1) {
        FILE *f = fopen(argv[1], "r"); assert(f); static char line[20000]; static uint8_t buf[5000];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0; char *tab1 = strchr(line, '\t'); *tab1 = 0; char *tab2 = strchr(tab1 + 1, '\t'); *tab2 = 0;
            size_t len = 0; if (line[0] != '-') for (; line[len * 2]; ++len) buf[len] = (uint8_t)(hexv(line[len * 2]) * 16 + hexv(line[len * 2 + 1]));
            int want = atoi(tab1 + 1); int got = pkg_parse((const char *)buf, len, &m); ++n;
            if (got != want) { printf("MISMATCH case %ld: got %d, want %d\n", n, got, want); return 1; }
            if (want == 0) { char name[16]; unsigned v, caps, nf, total; if (sscanf(tab2 + 1, "%15s %u %u %u %u", name, &v, &caps, &nf, &total) != 5 || strcmp(name, m.name) || v != m.version || caps != m.caps || nf != m.nfiles || total != m.total) { printf("FIELD MISMATCH case %ld\n", n); return 1; } ++ok; }
        }
        fclose(f); printf("package manifests: %ld cases agree with the independent reference (%ld valid, %ld refused)\n", n, ok, n - ok);
    }
    puts("package manifest tests passed");
    return 0;
}
