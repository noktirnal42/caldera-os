#include "libc.h"
/* basename PATH [SUFFIX] */
int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) { eprintf("usage: basename PATH [SUFFIX]\n"); return 2; }
    size_t len = strlen(argv[1]);
    while (len > 1 && argv[1][len - 1] == '/') --len;
    size_t start = len; while (start > 0 && argv[1][start - 1] != '/') --start;
    size_t n = len - start;
    if (len == 1 && argv[1][0] == '/') { printf("/\n"); return 0; }
    if (argc == 3) { size_t sl = strlen(argv[2]); if (sl && sl < n && !memcmp(argv[1] + start + n - sl, argv[2], sl)) n -= sl; }
    write_all(1, argv[1] + start, n); write_all(1, "\n", 1);
    return 0;
}
