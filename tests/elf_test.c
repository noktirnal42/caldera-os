#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/elf.h"

#define LO 0x400000ull
#define HI 0x5FD000ull
static void p16(UINT8 *p, UINT32 v) { p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); }
static void p32(UINT8 *p, UINT32 v) { for (int i = 0; i < 4; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static void p64(UINT8 *p, UINT64 v) { for (int i = 0; i < 8; ++i) p[i] = (UINT8)(v >> (8 * i)); }

typedef struct { UINT32 type, flags; UINT64 offset, vaddr, filesz, memsz; } seg_t;

/* Build an ELF file: header, program headers, then 4 KiB-aligned file data for each segment. */
static UINT64 build(UINT8 *out, UINT64 entry, const seg_t *s, int n) {
    memset(out, 0, 16384);
    memcpy(out, "\x7f" "ELF", 4); out[4] = 2; out[5] = 1; out[6] = 1;
    p16(out + 16, 2); p16(out + 18, 183); p32(out + 20, 1);
    p64(out + 24, entry); p64(out + 32, 64); p16(out + 52, 64); p16(out + 54, 56); p16(out + 56, (UINT32)n);
    for (int i = 0; i < n; ++i) {
        UINT8 *ph = out + 64 + 56 * i;
        p32(ph, s[i].type); p32(ph + 4, s[i].flags); p64(ph + 8, s[i].offset); p64(ph + 16, s[i].vaddr); p64(ph + 24, s[i].vaddr);
        p64(ph + 32, s[i].filesz); p64(ph + 40, s[i].memsz); p64(ph + 48, 4096);
    }
    return 12288;                                  /* header and segment data fill 12 KiB */
}

static int check_invariants(const caldera_elf_image *e, UINT64 size) {
    int entry_ok = 0;
    for (UINT32 i = 0; i < e->segment_count; ++i) {
        const caldera_elf_segment *s = &e->segments[i];
        if (s->vaddr & 4095) return 0;
        if (s->vaddr < LO || s->vaddr >= HI || s->memsz > HI - s->vaddr) return 0;
        if (s->filesz > s->memsz || s->offset > size || s->filesz > size - s->offset) return 0;
        if ((s->flags & ELF_PF_W) && (s->flags & ELF_PF_X)) return 0;
        UINT64 end = (s->vaddr + s->memsz + 4095) & ~4095ull;
        if (end > HI) return 0;
        for (UINT32 k = 0; k < i; ++k) { UINT64 a = e->segments[k].vaddr, b = (a + e->segments[k].memsz + 4095) & ~4095ull; if (s->vaddr < b && a < end) return 0; }
        if ((s->flags & ELF_PF_X) && e->entry >= s->vaddr && e->entry < s->vaddr + s->memsz && !(e->entry & 3)) entry_ok = 1;
    }
    return entry_ok && e->segment_count >= 1 && e->segment_count <= CALDERA_ELF_MAX_SEGMENTS;
}

static UINT8 f[16384];
static caldera_elf_image img;
static seg_t text = { 1, ELF_PF_R | ELF_PF_X, 4096, LO, 100, 100 };
static seg_t data = { 1, ELF_PF_R | ELF_PF_W, 8192, LO + 0x1000, 50, 9000 };

static void test_valid(void) {
    seg_t two[2] = { text, data };
    UINT64 n = build(f, LO + 0x20, two, 2);
    { int rr = caldera_elf_parse(f, n, LO, HI, &img); if (rr != ELF_OK) { printf("first valid parse -> %d\n", rr); abort(); } assert(img.segment_count == 2 && img.entry == LO + 0x20); }
    assert(img.segments[0].flags == (ELF_PF_R | ELF_PF_X) && img.segments[1].memsz == 9000 && img.segments[1].filesz == 50);   /* bss = memsz - filesz */
    assert(check_invariants(&img, n));
    /* other header types are skipped */
    seg_t withnote[4] = { { 4, ELF_PF_R, 0, 0, 0, 0 }, text, { 0x6474e551, ELF_PF_R | ELF_PF_W, 0, 0, 0, 0 }, data };   /* NOTE, LOAD, GNU_STACK, LOAD */
    n = build(f, LO + 0x20, withnote, 4);
    assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_OK && img.segment_count == 2);
    seg_t empty_load[2] = { text, { 1, ELF_PF_R, 8192, LO + 0x2000, 0, 0 } };                  /* a zero-size LOAD is ignored */
    n = build(f, LO + 0x20, empty_load, 2);
    assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_OK && img.segment_count == 1);
    seg_t ro[2] = { text, { 1, ELF_PF_R, 8192, LO + 0x1000, 16, 16 } };                         /* read-only data */
    n = build(f, LO + 0x20, ro, 2);
    assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_OK);
    seg_t last_page[1] = { { 1, ELF_PF_R | ELF_PF_X, 4096, HI - 0x1000, 100, 4096 } };           /* fits exactly against the top of the window */
    n = build(f, HI - 0x1000, last_page, 1);
    assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_OK);
}

static void test_rejects(void) {
    seg_t one[1] = { text };
    UINT64 n = build(f, LO + 0x20, one, 1);
    assert(caldera_elf_parse(0, n, LO, HI, &img) == ELF_E_ARG && caldera_elf_parse(f, n, LO, HI, 0) == ELF_E_ARG && caldera_elf_parse(f, n, HI, LO, &img) == ELF_E_ARG && caldera_elf_parse(f, n, LO + 1, HI, &img) == ELF_E_ARG);
    assert(caldera_elf_parse(f, 10, LO, HI, &img) == ELF_E_HEADER && caldera_elf_parse(f, 63, LO, HI, &img) == ELF_E_HEADER);
    for (UINT64 cut = 64; cut < 64 + 56; ++cut) assert(caldera_elf_parse(f, cut, LO, HI, &img) < 0);   /* program headers cut short */
#define MUT(stmt, expect) do { build(f, LO + 0x20, one, 1); stmt; assert(caldera_elf_parse(f, n, LO, HI, &img) == (expect)); } while (0)
    MUT(f[0] = 'X', ELF_E_MAGIC);
    MUT(f[4] = 1, ELF_E_CLASS);                       /* 32-bit */
    MUT(f[5] = 2, ELF_E_CLASS);                       /* big-endian */
    MUT(f[6] = 2, ELF_E_CLASS);
    MUT(p16(f + 16, 3), ELF_E_TYPE);                  /* ET_DYN (position independent): needs relocation */
    MUT(p16(f + 16, 1), ELF_E_TYPE);                  /* relocatable object */
    MUT(p16(f + 18, 62), ELF_E_MACHINE);              /* x86-64 */
    MUT(p16(f + 54, 32), ELF_E_HEADER);               /* wrong program header size */
    MUT(p16(f + 56, 0), ELF_E_HEADER);
    MUT(p16(f + 56, 65), ELF_E_HEADER);
    MUT(p64(f + 32, n), ELF_E_HEADER);                /* program headers start at the end of the file */
    MUT(p64(f + 32, ~0ull - 10), ELF_E_HEADER);       /* ... or past a wrap */
    MUT(p64(f + 24, LO + 0x2), ELF_E_ENTRY);          /* unaligned entry */
    MUT(p64(f + 24, LO + 0x1000), ELF_E_ENTRY);       /* beyond the executable segment */
    MUT(p64(f + 24, 0), ELF_E_ENTRY);
    MUT(p32(f + 64 + 4, ELF_PF_R | ELF_PF_W | ELF_PF_X), ELF_E_WX);
    MUT(p32(f + 64 + 4, ELF_PF_R | ELF_PF_W), ELF_E_ENTRY);          /* entry in a non-executable segment */
    MUT(p32(f + 64 + 4, 0), ELF_E_SEGMENT);                          /* no permissions at all */
    MUT(p64(f + 64 + 32, 200), ELF_E_SEGMENT);                       /* filesz > memsz */
    MUT(p64(f + 64 + 8, n), ELF_E_RANGE);                            /* file data past the end */
    MUT(p64(f + 64 + 32, n), ELF_E_SEGMENT);                         /* filesz > memsz first... */
    MUT({ p64(f + 64 + 40, 0x10000); p64(f + 64 + 32, n); }, ELF_E_RANGE);   /* ... and with room in memory, past the end of the file */
    MUT(p64(f + 64 + 16, LO + 4), ELF_E_ALIGN);                      /* not page aligned */
    MUT(p64(f + 64 + 16, LO - 0x1000), ELF_E_RANGE);                 /* aligned and congruent, but just below the window */
    MUT(p64(f + 64 + 8, 4097), ELF_E_ALIGN);                          /* file offset and address are not congruent mod the page size */
    MUT(p64(f + 64 + 16, 0x1000), ELF_E_RANGE);                      /* inside the kernel's world, not the user window */
    MUT(p64(f + 64 + 16, HI), ELF_E_RANGE);                          /* at the guard page */
    MUT(p64(f + 64 + 16, ~0ull & ~4095ull), ELF_E_RANGE);
    MUT(p64(f + 64 + 40, 0x300000), ELF_E_RANGE);                    /* memsz runs into the guard and stack */
    MUT(p64(f + 64 + 40, ~0ull), ELF_E_RANGE);                       /* memsz wraps the address space */
    MUT(p32(f + 64, 3), ELF_E_TYPE);                                 /* PT_INTERP: a dynamic linker is required */
    MUT(p32(f + 64, 2), ELF_E_TYPE);                                 /* PT_DYNAMIC */
    MUT(p32(f + 64, 4), ELF_E_SEGMENT);                              /* no PT_LOAD at all */
    seg_t overlap[2] = { text, { 1, ELF_PF_R | ELF_PF_W, 8192, LO, 10, 5000 } };
    n = build(f, LO + 0x20, overlap, 2); assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_E_OVERLAP);
    seg_t partial[2] = { { 1, ELF_PF_R | ELF_PF_X, 4096, LO, 100, 5000 }, { 1, ELF_PF_R | ELF_PF_W, 8192, LO + 0x1000, 10, 10 } };   /* the first one's second page */
    n = build(f, LO + 0x20, partial, 2); assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_E_OVERLAP);
    seg_t many[9]; for (int i = 0; i < 9; ++i) many[i] = (seg_t){ 1, ELF_PF_R | ELF_PF_X, 4096, LO + 0x1000ull * i, 16, 16 };
    n = build(f, LO, many, 9); assert(caldera_elf_parse(f, n, LO, HI, &img) == ELF_E_TOO_MANY);
    /* a failed parse leaves a cleared result */
    memset(&img, 0xAA, sizeof img); build(f, LO + 0x20, one, 1); f[0] = 0;
    assert(caldera_elf_parse(f, n, LO, HI, &img) < 0 && img.segment_count == 0 && img.entry == 0);
}

static UINT64 rng = 0x9E3779B97F4A7C15ull;
static UINT64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

/* Property: for ANY input, an accepted file satisfies every invariant the loader relies on. */
static void test_fuzz(void) {
    seg_t two[2] = { text, data };
    UINT64 n = build(f, LO + 0x20, two, 2);
    static UINT8 base[16384]; memcpy(base, f, sizeof base);
    UINT64 accepted = 0;
    for (int iter = 0; iter < 400000; ++iter) {
        memcpy(f, base, sizeof base);
        UINT64 size = n;
        int mode = (int)(rnd() % 4);
        if (mode == 0) { for (UINT64 k = 0, m = 1 + rnd() % 6; k < m; ++k) f[rnd() % 64 + (rnd() % 2 ? 64 : 0)] ^= (UINT8)(1u << (rnd() % 8)); }
        else if (mode == 1) { for (UINT64 k = 0, m = 1 + rnd() % 4; k < m; ++k) f[rnd() % 176] = (UINT8)rnd(); }
        else if (mode == 2) { size = rnd() % (n + 1); f[rnd() % 176] = (UINT8)rnd(); }
        else { for (int i = 0; i < 176; ++i) if (rnd() % 6 == 0) f[i] = (UINT8)rnd(); }
        int r = caldera_elf_parse(f, size, LO, HI, &img);
        if (r == ELF_OK) { ++accepted; assert(check_invariants(&img, size)); }
    }
    assert(accepted > 1000);                                                                  /* the mutations did reach accepted files */
}

int main(void) {
    test_valid();
    test_rejects();
    test_fuzz();
    puts("ELF loader tests passed");
    return 0;
}
