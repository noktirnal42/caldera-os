#include "libc.h"
/* uniq [-c]: collapses adjacent identical lines from standard input (-c prefixes each with its count). Lines over 1023 bytes are cut. */
int main(int argc, char **argv) {
    int count_flag = argc > 1 && !strcmp(argv[1], "-c");
    static char prev[1024], cur[1024], in[2048];
    size_t cl = 0; int have = 0; uint64_t run = 0;
    int eof = 0; size_t pos = 0, n = 0;
    while (!eof) {
        int done = 0;
        while (!done) {
            if (pos == n) { int64_t r = sys_read(0, in, sizeof in); if (r <= 0) { eof = 1; break; } n = (size_t)r; pos = 0; }
            char c = in[pos++];
            if (c == '\n') done = 1; else if (cl < sizeof cur - 1) cur[cl++] = c;
        }
        if (!done && cl == 0) break;                      /* end of input with nothing pending */
        cur[cl] = 0; cl = 0;
        if (have && !strcmp(prev, cur)) { ++run; continue; }
        if (have) { if (count_flag) printf("%7u ", (unsigned)run); printf("%s\n", prev); }
        memcpy(prev, cur, strlen(cur) + 1); have = 1; run = 1;
    }
    if (have) { if (count_flag) printf("%7u ", (unsigned)run); printf("%s\n", prev); }
    return 0;
}
