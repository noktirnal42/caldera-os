#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/ipv6addr.h"
/* vectors from tools/gen_ipv6_vectors.py (Python's ipaddress): "fmt HEX32 COMPRESSED", "ok TEXT HEX32", "bad TEXT" */
int main(int argc, char **argv) {
    assert(argc == 2); FILE *f = fopen(argv[1], "r"); assert(f); char line[200]; int nf = 0, no = 0, nb = 0;
    while (fgets(line, sizeof line, f)) {
        char *t[4]; int n = 0; for (char *p = strtok(line, " \n"); p && n < 4; p = strtok(0, " \n")) t[n++] = p;
        if (n < 2) continue;
        uint8_t ip[16], want[16]; char out[40];
        if (!strcmp(t[0], "fmt")) { for (int i = 0; i < 16; ++i) { unsigned v; sscanf(t[1] + 2 * i, "%2x", &v); ip[i] = (uint8_t)v; } format_ipv6(ip, out); if (strcmp(out, t[2])) { fprintf(stderr, "format %s: got %s want %s\n", t[1], out, t[2]); return 1; } ++nf; }
        else if (!strcmp(t[0], "ok")) { for (int i = 0; i < 16; ++i) { unsigned v; sscanf(t[2] + 2 * i, "%2x", &v); want[i] = (uint8_t)v; } if (!parse_ipv6(t[1], ip) || memcmp(ip, want, 16)) { fprintf(stderr, "parse %s failed\n", t[1]); return 1; } ++no; }
        else if (!strcmp(t[0], "bad")) { if (parse_ipv6(t[1], ip)) { fprintf(stderr, "accepted bad %s\n", t[1]); return 1; } ++nb; }
    }
    assert(!parse_ipv6("", (uint8_t[16]){0}));
    printf("ipv6 text: %d formats, %d parses and %d refusals agree with Python's ipaddress\n", nf, no, nb); return 0;
}
