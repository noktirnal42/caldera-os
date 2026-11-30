#include "libc.h"
/* dirname PATH */
int main(int argc, char **argv) {
    if (argc != 2) { eprintf("usage: dirname PATH\n"); return 2; }
    size_t len = strlen(argv[1]);
    while (len > 1 && argv[1][len - 1] == '/') --len;
    while (len > 0 && argv[1][len - 1] != '/') --len;                  /* drop the last component */
    while (len > 1 && argv[1][len - 1] == '/') --len;
    if (len == 0) { printf(".\n"); return 0; }
    write_all(1, argv[1], len); write_all(1, "\n", 1);
    return 0;
}
