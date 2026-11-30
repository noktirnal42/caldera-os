#ifndef CALDERA_ARM64_PMM_H
#define CALDERA_ARM64_PMM_H
#include "../../../bootloader/uefi.h"
#include "../../lock.h"

/* Bitmap physical page allocator. One bit per 4 KiB page (1 = used). The bitmap is stored in the
 * first pages of the managed range, which are marked used. Single CPU. The range must
 * be memory the kernel can already read and write (identity-mapped by firmware for now).
 * Safe against preemption and interrupts: every operation but init runs under the allocator's lock
 * (IRQs masked). Page zeroing happens after the pages are claimed, outside the lock. */
#define CALDERA_PAGE_SIZE 4096ULL
#define CALDERA_PMM_MAX_PAGES 262144ULL /* 1 GiB per range */

typedef struct {
    UINT64 base;          /* first managed page, page-aligned */
    UINT64 pages;         /* pages covered by the bitmap (includes metadata pages) */
    UINT64 free_pages;
    UINT64 hint;          /* every page index below this is known to be used */
    UINT64 bitmap_pages;  /* metadata pages at the start of the range */
    volatile UINT64 *bitmap;
    caldera_lock lock;
} caldera_pmm;

/* Manage [start, end). Start rounds up, end rounds down, and the range is clipped to
 * CALDERA_PMM_MAX_PAGES. Returns 1 on success, 0 on bad arguments or a range too small.
 * Call before the allocator is shared with other tasks. */
int caldera_pmm_init(caldera_pmm *pmm, UINT64 start, UINT64 end);
/* One zeroed page, or 0 when exhausted. */
UINT64 caldera_pmm_alloc(caldera_pmm *pmm);
/* n physically contiguous zeroed pages (lowest fit), or 0. */
UINT64 caldera_pmm_alloc_contiguous(caldera_pmm *pmm, UINT64 n);
/* Free n pages starting at page. All-or-nothing: returns 0 and changes nothing if any page is
 * out of range, unaligned, metadata, or not currently allocated (so double frees are caught). */
int caldera_pmm_free_range(caldera_pmm *pmm, UINT64 page, UINT64 n);
int caldera_pmm_free(caldera_pmm *pmm, UINT64 page);
UINT64 caldera_pmm_free_count(const caldera_pmm *pmm);
#endif
