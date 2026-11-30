#include "libc.h"
int main(int argc, char **argv) {
    int i = 1, newline = 1;
    if (argc > 1 && !strcmp(argv[1], "-n")) { newline = 0; i = 2; }
    for (; i < argc; ++i) { if (printf("%s", argv[i]) < 0) return 1; if (i + 1 < argc) printf(" "); }
    if (newline) printf("\n");
    return 0;
}
