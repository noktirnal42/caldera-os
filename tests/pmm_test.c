#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../kernel/arch/aarch64/pmm.h"

#define REGION (256 * 4096ULL) /* 1 MiB: 1 bitmap page + 255 usable */

int main(void) {
    caldera_pmm p;
    char *mem = aligned_alloc(4096, REGION);
    assert(mem);
    UINT64 base = (UINT64)(UINTN)mem;

    assert(!caldera_pmm_init(0, base, base + REGION));
    assert(!caldera_pmm_init(&p, base + REGION, base));
    assert(!caldera_pmm_init(&p, base, base + 4096));           /* only metadata fits */
    assert(!caldera_pmm_init(&p, ~0ULL - 100, ~0ULL));          /* round-up overflow */
    assert(caldera_pmm_alloc(&p) == 0);                          /* failed init leaves it empty */
    assert(caldera_pmm_init(&p, base + 1, base + REGION - 1));   /* trims to 254 pages */
    assert(p.pages == 254 && p.base == base + 4096);
    assert(caldera_pmm_init(&p, base, base + REGION));
    assert(p.pages == 256 && p.bitmap_pages == 1 && caldera_pmm_free_count(&p) == 255);

    UINT64 pg[255];
    for (int i = 0; i < 255; ++i) {
        pg[i] = caldera_pmm_alloc(&p);
        assert(pg[i] == base + (UINT64)(i + 1) * 4096);          /* lowest-fit, metadata skipped */
    }
    assert(caldera_pmm_free_count(&p) == 0);
    assert(caldera_pmm_alloc(&p) == 0);                          /* exhausted */
    assert(caldera_pmm_alloc_contiguous(&p, 1) == 0);

    /* freed pages come back zeroed and lowest-first */
    *(volatile UINT64 *)(UINTN)pg[5] = 0xdeadbeef;
    assert(caldera_pmm_free(&p, pg[5]) && caldera_pmm_free_count(&p) == 1);
    assert(caldera_pmm_alloc(&p) == pg[5] && *(volatile UINT64 *)(UINTN)pg[5] == 0);

    /* rejected frees leave state untouched */
    assert(caldera_pmm_free(&p, pg[5]) && !caldera_pmm_free(&p, pg[5])); /* double free */
    UINT64 before = caldera_pmm_free_count(&p);
    assert(!caldera_pmm_free(&p, base));                         /* metadata page */
    assert(!caldera_pmm_free(&p, pg[0] + 1));                    /* unaligned */
    assert(!caldera_pmm_free(&p, base - 4096));                  /* below range */
    assert(!caldera_pmm_free(&p, base + REGION));                /* above range */
    assert(!caldera_pmm_free_range(&p, pg[0], 0));
    assert(!caldera_pmm_free_range(&p, pg[0], ~0ULL));
    assert(!caldera_pmm_free_range(&p, pg[253], 3));             /* runs past the end */
    assert(caldera_pmm_free_count(&p) == before);                /* none of the rejected frees counted */

    /* all-or-nothing range free across an already-free page */
    assert(caldera_pmm_free(&p, pg[11]));
    UINT64 c = caldera_pmm_free_count(&p);
    assert(!caldera_pmm_free_range(&p, pg[10], 3) && caldera_pmm_free_count(&p) == c);
    assert(caldera_pmm_alloc(&p) == pg[5] && caldera_pmm_alloc(&p) == pg[11]);

    /* contiguous allocation over a fragmented map */
    assert(caldera_pmm_free(&p, pg[10]));                        /* lone hole */
    assert(caldera_pmm_free_range(&p, pg[20], 3));               /* 3-page hole */
    assert(caldera_pmm_free_range(&p, pg[100], 2));              /* 2-page hole */
    assert(caldera_pmm_alloc_contiguous(&p, 4) == 0);            /* nothing big enough */
    assert(caldera_pmm_alloc_contiguous(&p, 3) == pg[20]);
    assert(caldera_pmm_alloc_contiguous(&p, 2) == pg[100]);
    assert(caldera_pmm_alloc_contiguous(&p, 2) == 0);            /* only one page left */
    assert(caldera_pmm_alloc_contiguous(&p, 0) == 0);
    assert(caldera_pmm_alloc(&p) == pg[10] && caldera_pmm_free_count(&p) == 0);

    /* clip to the per-range maximum without touching more than the bitmap */
    size_t big = (size_t)(CALDERA_PMM_MAX_PAGES + 64) * 4096;
    char *huge = aligned_alloc(4096, big);
    if (huge) {
        UINT64 hb = (UINT64)(UINTN)huge;
        assert(caldera_pmm_init(&p, hb, hb + big));
        assert(p.pages == CALDERA_PMM_MAX_PAGES && p.bitmap_pages == 8);
        assert(caldera_pmm_free_count(&p) == CALDERA_PMM_MAX_PAGES - 8);
        UINT64 run = caldera_pmm_alloc_contiguous(&p, 70);       /* crosses bitmap words */
        assert(run == hb + 8 * 4096 && caldera_pmm_alloc(&p) == run + 70 * 4096);
        free(huge);
    }
    free(mem);
    puts("ARM64 physical page allocator tests passed");
    return 0;
}
