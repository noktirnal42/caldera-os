#include "libc.h"
/* cut -d C -f N[,M...] : prints the chosen fields (1-based) of each line, joined by the delimiter. Without -d the delimiter is a tab.
 * Lines with no delimiter are printed whole, like POSIX cut. Lines longer than 4095 bytes are cut short. */
int main(int argc, char **argv) {
    char delim = '\t'; int fields[16], nf = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc && strlen(argv[i + 1]) == 1) delim = argv[++i][0];
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) {
            const char *p = argv[++i];
            while (*p) { if (*p < '0' || *p > '9' || nf >= 16) { eprintf("cut: bad field list\n"); return 2; } int v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); if (v < 1) { eprintf("cut: fields are numbered from 1\n"); return 2; } fields[nf++] = v; if (*p == ',') ++p; else if (*p) { eprintf("cut: bad field list\n"); return 2; } }
        } else { eprintf("usage: cut [-d C] -f N[,M...]\n"); return 2; }
    }
    if (!nf) { eprintf("usage: cut [-d C] -f N[,M...]\n"); return 2; }
    static char line[4096], in[2048]; size_t ll = 0, pos = 0, n = 0; int eof = 0;
    while (!eof) {
        int got_nl = 0;
        while (!got_nl) {
            if (pos == n) { int64_t r = sys_read(0, in, sizeof in); if (r <= 0) { eof = 1; break; } n = (size_t)r; pos = 0; }
            char c = in[pos++];
            if (c == '\n') got_nl = 1; else if (ll < sizeof line - 1) line[ll++] = c;
        }
        if (!got_nl && ll == 0) break;
        line[ll] = 0; ll = 0;
        if (!strchr(line, delim)) { printf("%s\n", line); continue; }
        int first = 1;
        for (int k = 0; k < nf; ++k) {
            const char *p = line; int f = 1;
            while (f < fields[k]) { p = strchr(p, delim); if (!p) break; ++p; ++f; }
            if (!p) continue;                                      /* the line has fewer fields */
            const char *e = strchr(p, delim); size_t len = e ? (size_t)(e - p) : strlen(p);
            if (!first) write_all(1, &delim, 1);
            write_all(1, p, len); first = 0;
        }
        write_all(1, "\n", 1);
    }
    return 0;
}
