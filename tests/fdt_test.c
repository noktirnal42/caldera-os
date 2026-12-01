#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/fdt.h"
/* usage: fdt_test FILE.dtb EXPECTED_BASE EXPECTED_SIZE (expected values come from dtc's rendering of the same file) */
int main(int argc, char **argv) {
    assert(argc == 4);
    FILE *f = fopen(argv[1], "rb"); assert(f); static uint8_t blob[1 << 21]; size_t n = fread(blob, 1, sizeof blob, f); fclose(f);
    uint64_t b = 0, s = 0, wb = strtoull(argv[2], 0, 0), ws = strtoull(argv[3], 0, 0);
    assert(caldera_fdt_find_ecam(blob, n, &b, &s) == 1 && b == wb && s == ws);
    uint32_t total = (uint32_t)blob[4] << 24 | blob[5] << 16 | blob[6] << 8 | blob[7];
    assert(!caldera_fdt_find_ecam(blob, total - 1, &b, &s));                                     /* a blob cut short is refused */
    assert(!caldera_fdt_find_ecam(0, 100, &b, &s) && !caldera_fdt_find_ecam(blob, 10, &b, &s));
    srand(5); long accepted = 0;
    for (int i = 0; i < 20000; ++i) {                                                           /* corrupt the real tree: never a crash or out-of-range read (ASan) */
        size_t len = total; uint8_t *c = malloc(len); memcpy(c, blob, len);
        for (int k = 0, m = 1 + rand() % 8; k < m; ++k) c[rand() % (i % 2 ? len : 80)] = (uint8_t)rand();
        if (caldera_fdt_find_ecam(c, len, &b, &s)) ++accepted;
        free(c);
    }
    for (size_t cut = 0; cut < total; cut += 97) { uint8_t *c = malloc(cut ? cut : 1); memcpy(c, blob, cut); (void)caldera_fdt_find_ecam(c, cut, &b, &s); free(c); }
    printf("fdt: ecam %#llx size %#llx found as dtc reports; truncations and %ld/20000 corruptions handled\n", (unsigned long long)b, (unsigned long long)s, accepted);
    return 0;
}
