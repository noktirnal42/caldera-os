#include "libc.h"
/* The first program loaded from disk: greets, and exits with its numeric argument plus one so a parent can check it ran. */
int main(int argc, char **argv) {
    int64_t n = argc > 1 ? atoi(argv[1]) : 0;
    printf("hello from the disk: argument %d\n", (int)n);
    return (int)(n + 1);
}
