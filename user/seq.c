#include "libc.h"
/* seq [FIRST] LAST | seq FIRST STEP LAST: prints integers, one per line. */
int main(int argc, char **argv) {
    int64_t first = 1, step = 1, last;
    if (argc == 2) last = atoi(argv[1]);
    else if (argc == 3) { first = atoi(argv[1]); last = atoi(argv[2]); }
    else if (argc == 4) { first = atoi(argv[1]); step = atoi(argv[2]); last = atoi(argv[3]); }
    else { eprintf("usage: seq [FIRST [STEP]] LAST\n"); return 2; }
    if (step == 0) { eprintf("seq: step must not be zero\n"); return 2; }
    for (int64_t v = first; step > 0 ? v <= last : v >= last; v += step) printf("%d\n", (int)v);
    return 0;
}
