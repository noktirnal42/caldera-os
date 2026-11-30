#include "libc.h"
/* diff FILE1 FILE2: line differences in the traditional "normal" format (NaM, NdM, NcM with < and > lines). Exit 0 if the files are
 * identical, 1 if they differ, 2 on trouble. Each file may hold at most 300 lines of at most 255 bytes; longer is reported, not guessed. */
#define MAXL 300
#define LEN 256
static char A[MAXL][LEN], B[MAXL][LEN];
static unsigned short T[MAXL + 1][MAXL + 1];
static int load(const char *path, char (*L)[LEN]) {
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) { eprintf("diff: %s: cannot open (error %d)\n", path, (int)fd); return -1; }
    int n = 0; size_t ll = 0; static char in[1024]; int64_t r;
    while ((r = sys_read((int)fd, in, sizeof in)) > 0) {
        for (int64_t i = 0; i < r; ++i) {
            if (in[i] == '\n') { L[n][ll] = 0; ll = 0; if (++n == MAXL) { eprintf("diff: %s: too many lines\n", path); sys_close(fd); return -1; } }
            else { if (ll >= LEN - 1) { eprintf("diff: %s: line too long\n", path); sys_close(fd); return -1; } L[n][ll++] = in[i]; }
        }
    }
    if (ll) { L[n][ll] = 0; ++n; }
    sys_close(fd);
    return r < 0 ? -1 : n;
}
static void range(int a, int b) { if (a == b) printf("%d", a); else printf("%d,%d", a, b); }
int main(int argc, char **argv) {
    if (argc != 3) { eprintf("usage: diff FILE1 FILE2\n"); return 2; }
    int n = load(argv[1], A), m = load(argv[2], B);
    if (n < 0 || m < 0) return 2;
    for (int i = n - 1; i >= 0; --i)                                    /* T[i][j] = LCS length of A[i..] and B[j..] */
        for (int j = m - 1; j >= 0; --j) T[i][j] = !strcmp(A[i], B[j]) ? T[i + 1][j + 1] + 1 : (T[i + 1][j] >= T[i][j + 1] ? T[i + 1][j] : T[i][j + 1]);
    int i = 0, j = 0, differ = 0;
    while (i < n || j < m) {
        if (i < n && j < m && !strcmp(A[i], B[j])) { ++i; ++j; continue; }
        int si = i, sj = j;                                              /* a hunk: walk the edit path until the files agree again */
        while ((i < n || j < m) && !(i < n && j < m && !strcmp(A[i], B[j]))) {
            if (j >= m || (i < n && T[i + 1][j] >= T[i][j + 1])) ++i; else ++j;
        }
        differ = 1;
        int del = i - si, add = j - sj;
        if (del && add) { range(si + 1, i); printf("c"); range(sj + 1, j); }
        else if (del) { range(si + 1, i); printf("d%d", j); }
        else { printf("%da", i); range(sj + 1, j); }
        printf("\n");
        for (int k = si; k < i; ++k) printf("< %s\n", A[k]);
        if (del && add) printf("---\n");
        for (int k = sj; k < j; ++k) printf("> %s\n", B[k]);
    }
    return differ;
}
