#include "heap.h"

#define MAGIC 0xCA1D000000000000ULL
#define MAGIC_MASK 0xFFFF000000000000ULL
#define USED 1ULL
#define SIZE_MASK 0x0000FFFFFFFFFFF0ULL
#define HDR 16ULL
#define MIN_BLOCK 32ULL   /* header + the two free-list links */
#define CHUNK_HDR 32ULL
#define SENTINEL 16ULL    /* a used, header-only block that ends every chunk */
#define POISON 0xDDDDDDDDDDDDDDDDULL

typedef struct blk { UINT64 tag; UINT64 prev; } blk;      /* prev: size of the physically previous block, 0 if first */
typedef struct fnode { blk *next, *prev; } fnode;         /* lives in a free block's payload */
typedef struct chunk { struct chunk *next; UINT64 bytes; UINT64 pad0, pad1; } chunk;

static UINT64 bsize(const blk *b) { return b->tag & SIZE_MASK; }
static int bused(const blk *b) { return (int)(b->tag & USED); }
static int bvalid(const blk *b) { return (b->tag & MAGIC_MASK) == MAGIC; }
static void bset(blk *b, UINT64 size, int used) { b->tag = MAGIC | size | (used ? USED : 0); }
static blk *at(const void *base, UINT64 off) { return (blk *)((UINT8 *)(UINTN)base + off); }
static blk *before(const void *base, UINT64 off) { return (blk *)((UINT8 *)(UINTN)base - off); }
static blk *bnext(const blk *b) { return at(b, bsize(b)); }
static fnode *node(const blk *b) { return (fnode *)(b + 1); }

/* Volatile so the optimizer cannot turn these loops into a memset call we do not have. */
static void fill8(void *from, void *to, UINT64 value) {
    volatile UINT64 *p = (volatile UINT64 *)from, *e = (volatile UINT64 *)to;
    while (p < e) *p++ = value;
}

static void list_remove(caldera_heap *h, blk *b) {
    fnode *n = node(b);
    if (n->prev) node(n->prev)->next = n->next; else h->free_head = n->next;
    if (n->next) node(n->next)->prev = n->prev;
    n->next = n->prev = 0;
}

static void list_insert(caldera_heap *h, blk *b) {
    fnode *n = node(b);
    n->prev = 0;
    n->next = (blk *)h->free_head;
    if (h->free_head) node((blk *)h->free_head)->prev = b;
    h->free_head = b;
}

/* One block spanning the chunk, plus the sentinel. Free interior is poisoned. */
static int add_chunk(caldera_heap *h, UINT64 pages) {
    if (pages > h->max_pages - h->pages) return 0;
    UINT64 base = caldera_pmm_alloc_contiguous(h->pmm, pages);
    if (!base) return 0;
    chunk *c = (chunk *)(UINTN)base;
    c->bytes = pages * CALDERA_PAGE_SIZE;
    c->next = (chunk *)h->chunks;
    h->chunks = c;
    blk *b = at(c, CHUNK_HDR), *s = at(c, c->bytes - SENTINEL);
    UINT64 sz = c->bytes - CHUNK_HDR - SENTINEL;
    bset(b, sz, 0); b->prev = 0;
    bset(s, SENTINEL, 1); s->prev = sz;
    fill8((UINT8 *)b + MIN_BLOCK, s, POISON);
    list_insert(h, b);
    h->pages += pages;
    h->total_bytes += c->bytes;
    return 1;
}

int caldera_heap_init(caldera_heap *h, caldera_pmm *pmm, UINT64 initial_pages, UINT64 max_pages) {
    if (!h) return 0;
    caldera_lock_init(&h->lock);
    h->pmm = pmm; h->chunks = h->free_head = 0;
    h->pages = h->total_bytes = h->used_bytes = h->used_blocks = 0;
    h->max_pages = max_pages;
    if (!pmm || initial_pages == 0 || initial_pages > max_pages) return 0;
    return add_chunk(h, initial_pages);
}

/* Bytes to skip at the start of free block b so the payload lands on `align`; leftovers must hold a block. */
static UINT64 lead_gap(const blk *b, UINT64 align) {
    if (align <= 16) return 0;
    UINT64 p = (UINT64)(UINTN)b + HDR, a = (p + align - 1) & ~(align - 1), gap = a - p;
    if (gap && gap < MIN_BLOCK) gap += align;
    return gap;
}

/* Take `need` bytes from free block b (after skipping `gap` bytes, which stay free). */
static void *carve(caldera_heap *h, blk *b, UINT64 need, UINT64 gap) {
    list_remove(h, b);
    UINT64 sz = bsize(b);
    if (gap) {
        bset(b, gap, 0);               /* leading piece stays free, keeps its prev */
        list_insert(h, b);
        b = at(b, gap);
        b->prev = gap;
        sz -= gap;
    }
    UINT64 take = need;
    if (sz - need >= MIN_BLOCK) {
        blk *r = at(b, need);
        bset(r, sz - need, 0); r->prev = need;
        bnext(r)->prev = sz - need;
        list_insert(h, r);
    } else {
        take = sz;
    }
    bset(b, take, 1);
    bnext(b)->prev = take;
    h->used_bytes += take;
    ++h->used_blocks;
    return (UINT8 *)b + HDR;
}

static blk *best_fit(const caldera_heap *h, UINT64 need, UINT64 align, UINT64 *gap_out) {
    blk *best = 0;
    UINT64 best_size = ~0ULL, best_gap = 0;
    for (blk *b = (blk *)h->free_head; b; b = node(b)->next) {
        UINT64 sz = bsize(b), gap = lead_gap(b, align);
        if (sz >= gap + need && sz < best_size) { best = b; best_size = sz; best_gap = gap; }
    }
    *gap_out = best_gap;
    return best;
}

/* Caller holds the heap lock. */
static void *alloc_locked(caldera_heap *h, UINT64 size, UINT64 align) {
    UINT64 need = (size + HDR + 15) & ~15ULL, gap;
    if (need < MIN_BLOCK) need = MIN_BLOCK;
    blk *b = best_fit(h, need, align, &gap);
    if (!b) {
        UINT64 worst = need + (align > 16 ? align + MIN_BLOCK : 0);
        UINT64 pages = (CHUNK_HDR + worst + SENTINEL + CALDERA_PAGE_SIZE - 1) / CALDERA_PAGE_SIZE;
        if (pages < CALDERA_HEAP_MIN_GROW_PAGES) pages = CALDERA_HEAP_MIN_GROW_PAGES;
        if (!add_chunk(h, pages)) return 0;
        b = best_fit(h, need, align, &gap);
        if (!b) return 0; /* unreachable unless the heap is corrupt */
    }
    return carve(h, b, need, gap);
}

void *caldera_heap_alloc_aligned(caldera_heap *h, UINT64 size, UINT64 align) {
    if (!h || !h->pmm || size == 0 || size > CALDERA_HEAP_MAX_ALLOC || align < 16 || align > 4096 || (align & (align - 1))) return 0;
    caldera_irq_flags flags = caldera_lock_acquire(&h->lock);
    void *p = alloc_locked(h, size, align);
    caldera_lock_release(&h->lock, flags);
    return p;
}

void *caldera_heap_alloc(caldera_heap *h, UINT64 size) { return caldera_heap_alloc_aligned(h, size, 16); }

void *caldera_heap_calloc(caldera_heap *h, UINT64 count, UINT64 size) {
    if (count == 0 || size == 0 || count > CALDERA_HEAP_MAX_ALLOC / size) return 0;
    UINT64 total = count * size;
    void *p = caldera_heap_alloc(h, total);
    if (p) {
        volatile UINT8 *z = (volatile UINT8 *)p;
        for (UINT64 i = 0; i < total; ++i) z[i] = 0;
    }
    return p;
}

static const chunk *chunk_of(const caldera_heap *h, const blk *b) {
    UINT64 a = (UINT64)(UINTN)b;
    for (const chunk *c = (const chunk *)h->chunks; c; c = c->next) {
        UINT64 lo = (UINT64)(UINTN)c + CHUNK_HDR, hi = (UINT64)(UINTN)c + c->bytes - SENTINEL;
        if (a >= lo && a + MIN_BLOCK <= hi) return c;
    }
    return 0;
}

/* Caller holds the heap lock. */
static int free_locked(caldera_heap *h, void *ptr) {
    blk *b = before(ptr, HDR);
    const chunk *c = chunk_of(h, b);
    if (!c) return 0;
    UINT8 *first = (UINT8 *)(UINTN)c + CHUNK_HDR, *sentinel = (UINT8 *)(UINTN)c + c->bytes - SENTINEL;
    if (!bvalid(b) || !bused(b)) return 0;                 /* foreign pointer or double free */
    UINT64 sz = bsize(b);
    if (sz < MIN_BLOCK || (UINT8 *)b + sz > sentinel) return 0;
    blk *nx = bnext(b);
    if (!bvalid(nx) || nx->prev != sz) return 0;           /* size or neighbour disagree: corrupt */
    blk *pb = 0;
    if (b->prev) {
        if (b->prev < MIN_BLOCK || (UINT8 *)b < first + b->prev) return 0;
        pb = before(b, b->prev);
        if (!bvalid(pb) || bsize(pb) != b->prev) return 0;
    } else if ((UINT8 *)b != first) {
        return 0;
    }
    h->used_bytes -= sz;
    --h->used_blocks;
    if (!bused(nx)) { list_remove(h, nx); sz += bsize(nx); }
    if (pb && !bused(pb)) { list_remove(h, pb); sz += bsize(pb); b = pb; }
    bset(b, sz, 0);
    bnext(b)->prev = sz;
    fill8((UINT8 *)b + MIN_BLOCK, (UINT8 *)b + sz, POISON); /* also covers merged-away headers */
    list_insert(h, b);
    return 1;
}

int caldera_heap_free(caldera_heap *h, void *ptr) {
    if (!h || !ptr || ((UINT64)(UINTN)ptr & 15)) return 0;
    caldera_irq_flags flags = caldera_lock_acquire(&h->lock);
    int ok = free_locked(h, ptr);
    caldera_lock_release(&h->lock, flags);
    return ok;
}

static int verify_locked(const caldera_heap *h) {
    UINT64 free_blocks = 0, used_blocks = 0, used_bytes = 0, total = 0, pages = 0;
    for (const chunk *c = (const chunk *)h->chunks; c; c = c->next) {
        total += c->bytes; pages += c->bytes / CALDERA_PAGE_SIZE;
        UINT8 *end = (UINT8 *)(UINTN)c + c->bytes, *sentinel = end - SENTINEL;
        blk *b = at(c, CHUNK_HDR);
        UINT64 prev = 0;
        int prev_free = 0;
        for (;;) {
            if ((UINT8 *)b > sentinel || !bvalid(b) || b->prev != prev) return 0;
            UINT64 sz = bsize(b);
            if ((UINT8 *)b == sentinel) { if (sz != SENTINEL || !bused(b)) return 0; break; }
            if (sz < MIN_BLOCK || (sz & 15) || (UINT8 *)b + sz > sentinel) return 0;
            if (bused(b)) { ++used_blocks; used_bytes += sz; prev_free = 0; }
            else {
                if (prev_free) return 0;                     /* two adjacent free blocks: missed coalescing */
                prev_free = 1; ++free_blocks;
                for (volatile UINT64 *p = (volatile UINT64 *)((UINT8 *)b + MIN_BLOCK); p < (volatile UINT64 *)((UINT8 *)b + sz); ++p)
                    if (*p != POISON) return 0;              /* write to freed memory */
            }
            prev = sz;
            b = bnext(b);
        }
    }
    UINT64 n = 0;
    const blk *back = 0;
    for (const blk *b = (const blk *)h->free_head; b; b = node(b)->next) {
        if (++n > free_blocks || !chunk_of(h, b) || !bvalid(b) || bused(b) || node(b)->prev != back) return 0;
        back = b;
    }
    return n == free_blocks && used_blocks == h->used_blocks && used_bytes == h->used_bytes &&
           total == h->total_bytes && pages == h->pages;
}

int caldera_heap_verify(const caldera_heap *h) {
    if (!h) return 0;
    caldera_heap *m = (caldera_heap *)h; /* the lock is logically mutable */
    caldera_irq_flags flags = caldera_lock_acquire(&m->lock);
    int ok = verify_locked(h);
    caldera_lock_release(&m->lock, flags);
    return ok;
}

UINT64 caldera_heap_largest_free(const caldera_heap *h) {
    UINT64 best = 0;
    if (!h) return 0;
    caldera_heap *m = (caldera_heap *)h;
    caldera_irq_flags flags = caldera_lock_acquire(&m->lock);
    for (const blk *b = (const blk *)h->free_head; b; b = node(b)->next)
        if (bsize(b) > best) best = bsize(b);
    caldera_lock_release(&m->lock, flags);
    return best > HDR ? best - HDR : 0;
}
