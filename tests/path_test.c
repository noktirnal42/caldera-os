#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/path.h"

static void eq(const char *cwd, const char *in, const char *want) {
    char out[64];
    int r = caldera_path_resolve(cwd, in, out, sizeof out);
    if (r != PATH_OK || strcmp(out, want)) { fprintf(stderr, "resolve(%s, %s) -> %d \"%s\", want \"%s\"\n", cwd ? cwd : "(null)", in, r, out, want); abort(); }
}

int main(void) {
    /* absolute paths */
    eq("/", "/", "/"); eq("/", "/a", "/a"); eq("/", "/a/b", "/a/b"); eq("/x/y", "/a/b", "/a/b");
    eq("/", "//a///b//", "/a/b");                       /* repeated and trailing slashes collapse */
    eq("/", "/a/./b/.", "/a/b");
    eq("/", "/a/b/..", "/a"); eq("/", "/a/b/../c", "/a/c"); eq("/", "/a/../../..", "/");   /* ".." stops at the root */
    eq("/", "/..", "/"); eq("/", "/../a", "/a"); eq("/", "/a/b/../../..", "/");
    eq("/", "/a/b/c/../../d", "/a/d");
    /* relative paths resolve against the working directory */
    eq("/", "a", "/a"); eq("/", "a/b", "/a/b"); eq("/usr/lib", "x", "/usr/lib/x"); eq("/usr/lib", "./x", "/usr/lib/x");
    eq("/usr/lib", "..", "/usr"); eq("/usr/lib", "../bin", "/usr/bin"); eq("/usr/lib", "../../..", "/");
    eq("/usr/lib", "../../etc/./passwd", "/etc/passwd"); eq("/usr/lib", ".", "/usr/lib"); eq("/usr/lib/", "x", "/usr/lib/x");
    eq(0, "a", "/a"); eq("/a", "b/", "/a/b");
    eq("/a/b", "/c", "/c");                             /* an absolute path ignores the working directory */
    eq("/a//b/./c/..", "d", "/a/b/d");                  /* an untidy working directory is normalised too */
    /* names that merely look special are ordinary names */
    eq("/", "...", "/..."); eq("/", ".a", "/.a"); eq("/", "a.", "/a."); eq("/", "..a", "/..a"); eq("/", "a/.../b", "/a/.../b");
    /* errors */
    char out[16];
    assert(caldera_path_resolve("/", "", out, sizeof out) == PATH_E_ARG && caldera_path_resolve("/", 0, out, sizeof out) == PATH_E_ARG);
    assert(caldera_path_resolve("/", "a", 0, 8) == PATH_E_ARG && caldera_path_resolve("/", "a", out, 1) == PATH_E_ARG && caldera_path_resolve("/", "a", out, 0) == PATH_E_ARG);
    assert(caldera_path_resolve("relative", "a", out, sizeof out) == PATH_E_ARG);      /* the working directory must be absolute */
    assert(caldera_path_resolve("/", "/abcdefg", out, 9) == PATH_OK && !strcmp(out, "/abcdefg"));   /* exactly fits */
    assert(caldera_path_resolve("/", "/abcdefgh", out, 9) == PATH_E_TOO_LONG);          /* one too many */
    assert(caldera_path_resolve("/abc", "defg", out, 9) == PATH_E_TOO_LONG);
    assert(caldera_path_resolve("/", "/", out, 2) == PATH_OK && !strcmp(out, "/"));
    /* every capacity: the result is either complete and terminated, or an error, and never overruns */
    for (UINT32 cap = 2; cap < 40; ++cap) {
        char buf[48]; memset(buf, 0x55, sizeof buf);
        int r = caldera_path_resolve("/usr/local", "../lib/./x/y/../z", buf, cap);
        assert(buf[cap] == 0x55 || cap >= sizeof buf);                                   /* nothing written past the capacity */
        if (r == PATH_OK) { assert(!strcmp(buf, "/usr/lib/x/z") && strlen(buf) < cap); } else assert(r == PATH_E_TOO_LONG);
    }
    /* property: the result is always absolute, has no "." or ".." component, no double slash, and no trailing slash (except the root) */
    srand(7);
    static const char *atoms[] = { "a", "bb", "..", ".", "ccc", "/", "//", "..." , ".x" };
    for (int iter = 0; iter < 200000; ++iter) {
        char in[96] = "", cwd[96] = "/";
        for (int k = rand() % 6; k > 0; --k) { strcat(cwd, atoms[rand() % 9]); strcat(cwd, "/"); }
        for (int k = 1 + rand() % 7; k > 0; --k) { strcat(in, atoms[rand() % 9]); if (rand() % 2) strcat(in, "/"); }
        char res[128];
        int r = caldera_path_resolve(cwd, in, res, sizeof res);
        if (r != PATH_OK) continue;
        assert(res[0] == '/');
        size_t n = strlen(res);
        assert(n == 1 || res[n - 1] != '/');
        assert(!strstr(res, "//"));
        for (char *c = res; *c; ) { char *e = strchr(c + 1, '/'); size_t m = e ? (size_t)(e - c) - 1 : strlen(c + 1); assert(!(m == 1 && c[1] == '.') && !(m == 2 && c[1] == '.' && c[2] == '.')); if (!e) break; c = e; }
        char again[128];                                                                  /* resolving an already-resolved path changes nothing */
        assert(caldera_path_resolve("/zzz", res, again, sizeof again) == PATH_OK && !strcmp(again, res));
    }
    puts("path resolution tests passed");
    return 0;
}
