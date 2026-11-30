#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/heap.h"

#define REGION_PAGES 512ULL /* 2 MiB of "physical" memory */

static char *mem;
static caldera_pmm pmm;
static caldera_heap heap;

static void fresh(UINT64 initial, UINT64 max) {
    free(mem);
    mem = aligned_alloc(4096, REGION_PAGES * 4096);
    assert(mem);
    UINT64 base = (UINT64)(UINTN)mem;
    assert(caldera_pmm_init(&pmm, base, base + REGION_PAGES * 4096));
    assert(caldera_heap_init(&heap, &pmm, initial, max));
    assert(caldera_heap_verify(&heap));
}

static void pattern(void *p, UINT64 n, UINT8 seed) { for (UINT64 i = 0; i < n; ++i) ((volatile UINT8 *)p)[i] = (UINT8)(seed + i * 7); }
static int check(const void *p, UINT64 n, UINT8 seed) { for (UINT64 i = 0; i < n; ++i) if (((volatile UINT8 *)p)[i] != (UINT8)(seed + i * 7)) return 0; return 1; }
static UINT64 addr(const void *p) { return (UINT64)(UINTN)p; }

static void test_init(void) {
    caldera_heap h;
    fresh(1, 8);
    assert(!caldera_heap_init(0, &pmm, 1, 8) && !caldera_heap_init(&h, 0, 1, 8));
    assert(!caldera_heap_init(&h, &pmm, 0, 8) && !caldera_heap_init(&h, &pmm, 9, 8));
    assert(!caldera_heap_verify(0));
    assert(heap.pages == 1 && heap.total_bytes == 4096 && heap.used_blocks == 0);
    assert(caldera_heap_largest_free(&heap) == 4096 - 32 - 16 - 16);
}

static void test_basic(void) {
    fresh(1, 8);
    assert(caldera_heap_alloc(&heap, 0) == 0 && caldera_heap_alloc(0, 8) == 0);
    assert(caldera_heap_alloc(&heap, CALDERA_HEAP_MAX_ALLOC + 1) == 0);
    void *a = caldera_heap_alloc(&heap, 1), *b = caldera_heap_alloc(&heap, 100), *c = caldera_heap_alloc(&heap, 17);
    assert(a && b && c && !(addr(a) & 15) && !(addr(b) & 15) && !(addr(c) & 15));
    assert(addr(b) == addr(a) + 32 && addr(c) > addr(b));       /* 1 byte -> 32-byte block (min) */
    pattern(a, 1, 1); pattern(b, 100, 2); pattern(c, 17, 3);
    assert(caldera_heap_verify(&heap) && heap.used_blocks == 3);
    assert(check(a, 1, 1) && check(b, 100, 2) && check(c, 17, 3)); /* no overlap */

    /* coalescing: free out of order, expect one block spanning the chunk again */
    assert(caldera_heap_free(&heap, b) && caldera_heap_verify(&heap));
    assert(caldera_heap_free(&heap, a) && caldera_heap_verify(&heap));
    assert(caldera_heap_free(&heap, c) && caldera_heap_verify(&heap));
    assert(heap.used_blocks == 0 && heap.used_bytes == 0);
    assert(caldera_heap_largest_free(&heap) == 4096 - 32 - 16 - 16);

    /* calloc zeroes poisoned memory and checks overflow */
    UINT64 *z = caldera_heap_calloc(&heap, 10, 8);
    assert(z);
    for (int i = 0; i < 10; ++i) assert(z[i] == 0);
    assert(caldera_heap_calloc(&heap, ~0ULL, 2) == 0 && caldera_heap_calloc(&heap, 0, 8) == 0 && caldera_heap_calloc(&heap, 8, 0) == 0);
    assert(caldera_heap_free(&heap, z) && caldera_heap_verify(&heap));
}

static void test_bad_frees(void) {
    fresh(1, 8);
    char *a = caldera_heap_alloc(&heap, 64), *b = caldera_heap_alloc(&heap, 64);
    assert(a && b);
    UINT64 before = heap.used_bytes;
    assert(!caldera_heap_free(&heap, 0) && !caldera_heap_free(0, a));
    assert(!caldera_heap_free(&heap, a + 1));                    /* misaligned */
    assert(!caldera_heap_free(&heap, a + 16));                   /* inside a block: no header there */
    assert(!caldera_heap_free(&heap, (void *)(UINTN)(mem + 100000 * 0 + 4096 * 200 + 16))); /* in PMM region, not in heap */
    int local; assert(!caldera_heap_free(&heap, &local));        /* not heap memory at all */
    assert(heap.used_bytes == before && caldera_heap_verify(&heap));
    assert(caldera_heap_free(&heap, a));
    assert(!caldera_heap_free(&heap, a));                        /* double free */
    assert(caldera_heap_verify(&heap));
    /* overwritten header (e.g. a buffer overflow from the previous block) is refused */
    ((volatile UINT64 *)b)[-2] = 0x4141414141414141ULL;
    assert(!caldera_heap_free(&heap, b));
    assert(!caldera_heap_verify(&heap));                         /* and verify notices */
}

static void test_use_after_free(void) {
    fresh(1, 8);
    char *a = caldera_heap_alloc(&heap, 256), *b = caldera_heap_alloc(&heap, 64);
    assert(a && b);
    assert(caldera_heap_free(&heap, a) && caldera_heap_verify(&heap));
    a[100] = 1;                                                  /* write through a dangling pointer */
    assert(!caldera_heap_verify(&heap));
    a[100] = (char)0xDD;
    assert(caldera_heap_verify(&heap));
    /* an overflow past the end of a live block corrupts the next header */
    ((volatile UINT64 *)(b + 64))[0] = 0;                        /* next block's tag */
    assert(!caldera_heap_verify(&heap));
}

static void test_alignment(void) {
    fresh(1, 64);
    void *keep[12];
    int n = 0;
    for (UINT64 align = 16; align <= 4096; align <<= 1) {
        void *p = caldera_heap_alloc_aligned(&heap, 40, align);
        assert(p && !(addr(p) & (align - 1)));
        pattern(p, 40, (UINT8)align);
        assert(caldera_heap_verify(&heap));
        keep[n++] = p;
        void *q = caldera_heap_alloc(&heap, 24);                 /* interleave unaligned neighbours */
        assert(q);
        assert(caldera_heap_free(&heap, q));
    }
    UINT64 align = 16;
    for (int i = 0; i < n; ++i, align <<= 1) { assert(check(keep[i], 40, (UINT8)align)); assert(caldera_heap_free(&heap, keep[i])); assert(caldera_heap_verify(&heap)); }
    assert(heap.used_blocks == 0);
    assert(!caldera_heap_alloc_aligned(&heap, 8, 8) && !caldera_heap_alloc_aligned(&heap, 8, 48) && !caldera_heap_alloc_aligned(&heap, 8, 8192));
    /* page-aligned request larger than a page forces growth with slack for alignment */
    void *big = caldera_heap_alloc_aligned(&heap, 5000, 4096);
    assert(big && !(addr(big) & 4095) && caldera_heap_verify(&heap));
    assert(caldera_heap_free(&heap, big) && caldera_heap_verify(&heap));
}

static void test_growth_and_limits(void) {
    fresh(1, 6);
    void *a = caldera_heap_alloc(&heap, 3000);                   /* fits chunk 1 */
    void *b = caldera_heap_alloc(&heap, 3000);                   /* does not: grows by min 4 pages */
    assert(a && b && heap.pages == 5 && caldera_heap_verify(&heap));
    UINT64 pmm_free = caldera_pmm_free_count(&pmm);
    assert(caldera_heap_alloc(&heap, 20000) == 0);               /* needs 6 pages, only 1 left under cap */
    assert(caldera_pmm_free_count(&pmm) == pmm_free && heap.pages == 5 && caldera_heap_verify(&heap)); /* failure leaks nothing */
    void *c = caldera_heap_alloc(&heap, 8000);                   /* uses spare in chunk 2 */
    assert(c && caldera_heap_verify(&heap));
    assert(caldera_heap_free(&heap, a) && caldera_heap_free(&heap, b) && caldera_heap_free(&heap, c));
    assert(caldera_heap_verify(&heap) && heap.used_blocks == 0);
    /* freed blocks in different chunks do not coalesce but both stay allocatable */
    void *d = caldera_heap_alloc(&heap, 2000), *e = caldera_heap_alloc(&heap, 12000);
    assert(d && e && caldera_heap_verify(&heap));

    /* PMM exhaustion is an error return, not a crash */
    fresh(1, REGION_PAGES * 2);
    int n = 0;
    while (caldera_heap_alloc(&heap, 4000)) ++n;
    assert(n > 400 && caldera_pmm_free_count(&pmm) < 8 && caldera_heap_verify(&heap));
}

static UINT64 rng = 0x9E3779B97F4A7C15ULL;
static UINT64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static void test_stress(void) {
    enum { SLOTS = 300 };
    fresh(4, 400);
    void *ptr[SLOTS] = {0};
    UINT64 len[SLOTS] = {0};
    UINT8 seed[SLOTS] = {0};
    for (int iter = 0; iter < 40000; ++iter) {
        int i = (int)(rnd() % SLOTS);
        if (ptr[i]) {
            assert(check(ptr[i], len[i], seed[i]));               /* nobody scribbled on a live block */
            assert(caldera_heap_free(&heap, ptr[i]));
            ptr[i] = 0;
        } else {
            UINT64 size = 1 + rnd() % (rnd() % 8 == 0 ? 6000 : 300);
            UINT64 align = (rnd() % 6 == 0) ? 16ULL << (rnd() % 9) : 16;
            ptr[i] = caldera_heap_alloc_aligned(&heap, size, align);
            if (ptr[i]) {
                assert(!(addr(ptr[i]) & (align - 1)));
                len[i] = size; seed[i] = (UINT8)rnd();
                pattern(ptr[i], size, seed[i]);
            }
        }
        if (iter % 997 == 0) assert(caldera_heap_verify(&heap));
    }
    assert(caldera_heap_verify(&heap));
    assert(heap.pages > 4 && heap.used_blocks > 50);              /* the run really grew the heap and held live blocks */
    for (int i = 0; i < SLOTS; ++i) if (ptr[i]) { assert(check(ptr[i], len[i], seed[i])); assert(caldera_heap_free(&heap, ptr[i])); }
    assert(caldera_heap_verify(&heap) && heap.used_blocks == 0 && heap.used_bytes == 0);
    /* with everything freed each chunk is one block again */
    UINT64 chunks = 0;
    for (const UINT64 *c = (const UINT64 *)heap.chunks; c; c = (const UINT64 *)*c) ++chunks;
    UINT64 blocks = 0;
    for (const UINT64 *b = (const UINT64 *)heap.free_head; b; b = (const UINT64 *)((const UINT64 *)b)[2]) ++blocks;
    assert(blocks == chunks);
}

int main(void) {
    test_init();
    test_basic();
    test_bad_frees();
    test_use_after_free();
    test_alignment();
    test_growth_and_limits();
    test_stress();
    free(mem);
    puts("ARM64 kernel heap tests passed");
    return 0;
}
