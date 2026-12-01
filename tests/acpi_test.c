#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/acpi.h"
/* a small physical memory: RSDP at 0x100, XSDT at 0x200, MCFG at 0x400; reads outside it fail like an unmapped address */
static uint8_t mem[0x1000];
static const uint8_t *rd(void *ctx, uint64_t p, uint64_t n) { (void)ctx; return p + n <= sizeof mem && p + n >= p ? mem + p : 0; }
static void fix(uint8_t *t, uint32_t len, uint32_t sumoff) { t[sumoff] = 0; uint8_t s = 0; for (uint32_t i = 0; i < len; ++i) s = (uint8_t)(s + t[i]); t[sumoff] = (uint8_t)-s; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (8 * i)); }
static void build(uint64_t ecam, uint8_t sb, uint8_t eb, int seg) {
    memset(mem, 0, sizeof mem);
    memcpy(mem + 0x100, "RSD PTR ", 8); mem[0x100 + 15] = 2; put32(mem + 0x100 + 20, 36); put64(mem + 0x100 + 24, 0x200); fix(mem + 0x100, 20, 8); fix(mem + 0x100, 36, 32);
    memcpy(mem + 0x200, "XSDT", 4); put32(mem + 0x204, 36 + 16); put64(mem + 0x200 + 36, 0x300); put64(mem + 0x200 + 44, 0x400); fix(mem + 0x200, 52, 9);
    memcpy(mem + 0x300, "FACP", 4); put32(mem + 0x304, 36); fix(mem + 0x300, 36, 9);
    memcpy(mem + 0x400, "MCFG", 4); put32(mem + 0x404, 44 + 16); put64(mem + 0x400 + 44, ecam); mem[0x400 + 52] = (uint8_t)seg; mem[0x400 + 54] = sb; mem[0x400 + 55] = eb; fix(mem + 0x400, 60, 9);
}
int main(void) {
    uint64_t b = 0, s = 0;
    build(0x4010000000ULL, 0, 255, 0); assert(caldera_acpi_find_ecam(0x100, rd, 0, &b, &s) && b == 0x4010000000ULL && s == 0x10000000ULL);
    build(0x3f000000ULL, 0, 15, 0); assert(caldera_acpi_find_ecam(0x100, rd, 0, &b, &s) && b == 0x3f000000ULL && s == 0x1000000ULL);
    build(0x3f000000ULL, 4, 7, 0); assert(caldera_acpi_find_ecam(0x100, rd, 0, &b, &s) && s == 4 * 0x100000ULL);
    build(0x3f000000ULL, 0, 15, 1); assert(!caldera_acpi_find_ecam(0x100, rd, 0, &b, &s));            /* only segment 0 */
    build(0x3f000000ULL, 9, 3, 0); assert(!caldera_acpi_find_ecam(0x100, rd, 0, &b, &s));            /* end bus before start bus */
    build(0x3f000000ULL, 0, 15, 0); assert(!caldera_acpi_find_ecam(0x9000, rd, 0, &b, &s) && !caldera_acpi_find_ecam(0xFFF0, rd, 0, &b, &s));
    /* damage anything: a bad signature, checksum, length or pointer is refused, never read out of range */
    srand(2); long refused = 0;
    for (int i = 0; i < 100000; ++i) { build(0x3f000000ULL, 0, 15, 0); int k = 1 + rand() % 3; while (k--) mem[(rand() % 2 ? 0x100 : rand() % 2 ? 0x200 : 0x400) + rand() % 64] ^= (uint8_t)(1 + rand() % 255); if (!caldera_acpi_find_ecam(0x100, rd, 0, &b, &s)) ++refused; }
    assert(refused > 50000);
    build(0x3f000000ULL, 0, 15, 0); mem[0x100 + 15] = 0; fix(mem + 0x100, 20, 8); assert(!caldera_acpi_find_ecam(0x100, rd, 0, &b, &s));      /* ACPI 1.0 RSDP has no XSDT */
    printf("acpi: MCFG found through RSDP and XSDT; %ld/100000 corrupted tables refused\n", refused);
    return 0;
}
