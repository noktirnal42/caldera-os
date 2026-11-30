#ifndef CALDERA_ARM64_HEAP_H
#define CALDERA_ARM64_HEAP_H
#include "pmm.h"

/* Kernel heap: boundary-tag allocator on top of the physical page allocator.
 * - Memory comes in chunks of contiguous pages from the PMM, added on demand up to max_pages.
 *   Chunks are never returned to the PMM, and free blocks only coalesce within a chunk.
 * - Best-fit over one free list; blocks split on allocation and coalesce on free.
 * - Payloads are 16-byte aligned (more on request, up to 4096). Per-block overhead is 16 bytes.
 * - Every header carries a magic tag, so a wild or stale pointer or a double free is refused
 *   (returns 0) instead of corrupting the heap. This is best-effort detection, not a guarantee.
 * - Free memory is poisoned with 0xDD; caldera_heap_verify() catches writes to freed memory.
 * Safe against preemption: every operation but init runs under the heap lock (IRQs masked; the page
 * allocator's lock nests inside it). Do not call from interrupt handlers or while holding another lock
 * that the heap's callers might need. Interrupt latency is bounded by the work inside one operation
 * (poisoning a freed block, adding a chunk), so keep blocks and chunks modest. */
#define CALDERA_HEAP_MAX_ALLOC (1ULL << 30)
#define CALDERA_HEAP_MIN_GROW_PAGES 4ULL

typedef struct {
    caldera_pmm *pmm;
    void *chunks;            /* singly linked list of chunks, newest first */
    void *free_head;         /* doubly linked free list */
    UINT64 pages, max_pages; /* pages taken from the PMM / cap on that */
    UINT64 total_bytes;      /* bytes across chunks */
    UINT64 used_bytes;       /* bytes in allocated blocks, headers included */
    UINT64 used_blocks;
    caldera_lock lock;
} caldera_heap;

/* Start an empty heap that may take up to max_pages pages from pmm, and reserve one initial
 * chunk of initial_pages (>= 1) so early failures show up at init. Returns 1 on success. */
int caldera_heap_init(caldera_heap *heap, caldera_pmm *pmm, UINT64 initial_pages, UINT64 max_pages);
/* size > 0 or returns 0. Contents are unspecified (poison). Also returns 0 when the cap or the
 * PMM is exhausted. */
void *caldera_heap_alloc(caldera_heap *heap, UINT64 size);
void *caldera_heap_calloc(caldera_heap *heap, UINT64 count, UINT64 size); /* zeroed; overflow-checked */
/* align must be a power of two in [16, 4096]. */
void *caldera_heap_alloc_aligned(caldera_heap *heap, UINT64 size, UINT64 align);
/* Returns 1 if freed, 0 (and no change) for null, foreign, misaligned, corrupt or already freed pointers. */
int caldera_heap_free(caldera_heap *heap, void *ptr);
/* Walk every chunk and the free list; 1 if all invariants hold (tags, links, poison, coalescing, accounting). */
int caldera_heap_verify(const caldera_heap *heap);
UINT64 caldera_heap_largest_free(const caldera_heap *heap); /* usable payload bytes of the biggest free block */
#endif
