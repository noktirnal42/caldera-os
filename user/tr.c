#include "libc.h"
/* tr SET1 SET2 | tr -d SET: translates or deletes bytes on standard input. Sets accept ranges (a-z) and \n \t \\ escapes.
 * With SET2 shorter than SET1 its last byte repeats. */
static int expand(const char *s, unsigned char *out, int cap) {
    int n = 0;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\\' && s[i + 1]) { ++i; c = s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : (unsigned char)s[i]; }
        if (s[i + 1] == '-' && s[i + 2] && (unsigned char)s[i + 2] >= c) { for (int k = c; k <= (unsigned char)s[i + 2]; ++k) { if (n >= cap) return -1; out[n++] = (unsigned char)k; } i += 2; continue; }
        if (n >= cap) return -1;
        out[n++] = c;
    }
    return n;
}
int main(int argc, char **argv) {
    int del = argc > 1 && !strcmp(argv[1], "-d");
    int a = del ? 2 : 1;
    if (argc - a != (del ? 1 : 2)) { eprintf("usage: tr SET1 SET2 | tr -d SET\n"); return 2; }
    unsigned char s1[256], s2[256], map[256]; unsigned char drop[256] = {0};
    int n1 = expand(argv[a], s1, 256), n2 = del ? 0 : expand(argv[a + 1], s2, 256);
    if (n1 < 0 || n2 < 0 || (!del && n2 == 0)) { eprintf("tr: bad set\n"); return 2; }
    for (int i = 0; i < 256; ++i) map[i] = (unsigned char)i;
    for (int i = 0; i < n1; ++i) { if (del) drop[s1[i]] = 1; else map[s1[i]] = s2[i < n2 ? i : n2 - 1]; }
    static unsigned char buf[2048];
    for (;;) {
        int64_t n = sys_read(0, buf, sizeof buf);
        if (n < 0) return 1;
        if (n == 0) return 0;
        int64_t k = 0;
        for (int64_t i = 0; i < n; ++i) if (!drop[buf[i]]) buf[k++] = map[buf[i]];
        if (k && write_all(1, buf, (size_t)k)) return 1;
    }
}
