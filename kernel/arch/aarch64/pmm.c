#include "pmm.h"

/* Volatile loops: freestanding builds have no memset, and the optimizer must not invent one. */
static void zero_page(UINT64 page) {
    volatile UINT64 *w = (volatile UINT64 *)(UINTN)page;
    for (UINTN i = 0; i < CALDERA_PAGE_SIZE / sizeof(UINT64); ++i) w[i] = 0;
}

static int bit_get(const caldera_pmm *p, UINT64 i) { return (int)((p->bitmap[i >> 6] >> (i & 63)) & 1); }
static void bit_set(caldera_pmm *p, UINT64 i) { p->bitmap[i >> 6] |= 1ULL << (i & 63); }
static void bit_clear(caldera_pmm *p, UINT64 i) { p->bitmap[i >> 6] &= ~(1ULL << (i & 63)); }

int caldera_pmm_init(caldera_pmm *pmm, UINT64 start, UINT64 end) {
    if (!pmm) return 0;
    caldera_lock_init(&pmm->lock);
    pmm->pages = pmm->free_pages = pmm->hint = pmm->bitmap_pages = 0;
    pmm->bitmap = 0;
    if (start > ~0ULL - (CALDERA_PAGE_SIZE - 1)) return 0;
    start = (start + CALDERA_PAGE_SIZE - 1) & ~(CALDERA_PAGE_SIZE - 1);
    end &= ~(CALDERA_PAGE_SIZE - 1);
    if (end <= start) return 0;
    UINT64 pages = (end - start) / CALDERA_PAGE_SIZE;
    if (pages > CALDERA_PMM_MAX_PAGES) pages = CALDERA_PMM_MAX_PAGES;
    UINT64 words = (pages + 63) / 64;
    UINT64 meta = (words * 8 + CALDERA_PAGE_SIZE - 1) / CALDERA_PAGE_SIZE;
    if (pages <= meta) return 0;
    pmm->base = start;
    pmm->pages = pages;
    pmm->bitmap = (volatile UINT64 *)(UINTN)start;
    pmm->bitmap_pages = meta;
    for (UINT64 i = 0; i < words; ++i) pmm->bitmap[i] = 0;
    for (UINT64 i = 0; i < meta; ++i) bit_set(pmm, i);
    pmm->free_pages = pages - meta;
    pmm->hint = meta;
    return 1;
}

/* Caller holds the lock. Claims the pages but leaves their contents alone. */
static UINT64 claim_locked(caldera_pmm *pmm, UINT64 n) {
    if (n > pmm->free_pages) return 0;
    UINT64 i = pmm->hint, run = 0, run_start = 0;
    while (i < pmm->pages) {
        if (run == 0 && (i & 63) == 0 && pmm->bitmap[i >> 6] == ~0ULL) { i += 64; continue; }
        if (bit_get(pmm, i)) { run = 0; ++i; continue; }
        if (run == 0) run_start = i;
        if (++run == n) {
            for (UINT64 k = run_start; k < run_start + n; ++k) bit_set(pmm, k);
            pmm->free_pages -= n;
            if (run_start == pmm->hint) pmm->hint = run_start + n;
            return pmm->base + run_start * CALDERA_PAGE_SIZE;
        }
        ++i;
    }
    return 0;
}

UINT64 caldera_pmm_alloc_contiguous(caldera_pmm *pmm, UINT64 n) {
    if (!pmm || !pmm->bitmap || n == 0) return 0;
    caldera_irq_flags flags = caldera_lock_acquire(&pmm->lock);
    UINT64 addr = claim_locked(pmm, n);
    caldera_lock_release(&pmm->lock, flags);
    /* The pages are ours alone now, so the (long) zeroing runs with interrupts enabled. */
    if (addr) for (UINT64 k = 0; k < n; ++k) zero_page(addr + k * CALDERA_PAGE_SIZE);
    return addr;
}

UINT64 caldera_pmm_alloc(caldera_pmm *pmm) { return caldera_pmm_alloc_contiguous(pmm, 1); }

static int free_locked(caldera_pmm *pmm, UINT64 page, UINT64 n) {
    if (n > pmm->pages) return 0;
    if ((page & (CALDERA_PAGE_SIZE - 1)) || page < pmm->base) return 0;
    UINT64 first = (page - pmm->base) / CALDERA_PAGE_SIZE;
    if (first < pmm->bitmap_pages || first >= pmm->pages || n > pmm->pages - first) return 0;
    for (UINT64 k = first; k < first + n; ++k)
        if (!bit_get(pmm, k)) return 0; /* double free: refuse before changing anything */
    for (UINT64 k = first; k < first + n; ++k) bit_clear(pmm, k);
    pmm->free_pages += n;
    if (first < pmm->hint) pmm->hint = first;
    return 1;
}

int caldera_pmm_free_range(caldera_pmm *pmm, UINT64 page, UINT64 n) {
    if (!pmm || !pmm->bitmap || n == 0) return 0;
    caldera_irq_flags flags = caldera_lock_acquire(&pmm->lock);
    int ok = free_locked(pmm, page, n);
    caldera_lock_release(&pmm->lock, flags);
    return ok;
}

int caldera_pmm_free(caldera_pmm *pmm, UINT64 page) { return caldera_pmm_free_range(pmm, page, 1); }

UINT64 caldera_pmm_free_count(const caldera_pmm *pmm) {
    if (!pmm) return 0;
    caldera_pmm *m = (caldera_pmm *)pmm; /* the lock is logically mutable */
    caldera_irq_flags flags = caldera_lock_acquire(&m->lock);
    UINT64 n = m->free_pages;
    caldera_lock_release(&m->lock, flags);
    return n;
}
