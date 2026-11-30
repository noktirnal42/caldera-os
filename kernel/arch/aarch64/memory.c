#include "memory.h"

int early_pages_init(early_pages *arena, const CALDERA_HANDOFF *handoff) {
    if (!arena || !handoff) return 0;
    arena->next = arena->end = 0;
    UINT64 stride = handoff->MemoryDescriptorSize;
    if (!handoff->MemoryMap || (handoff->MemoryMap & 7) ||
        stride < sizeof(memory_descriptor) || (stride & 7) ||
        handoff->MemoryMapSize % stride != 0 ||
        handoff->MemoryMap > ~0ULL - handoff->MemoryMapSize) return 0;

    for (UINT64 offset = 0; offset < handoff->MemoryMapSize; offset += stride) {
        const memory_descriptor *d = (const memory_descriptor *)(handoff->MemoryMap + offset);
        if (d->type != 7 || !d->pages || (d->physical_start & 4095) ||
            d->pages > (~0ULL - d->physical_start) / 4096) continue;
        UINT64 end = d->physical_start + d->pages * 4096;
        /* QEMU virt RAM for this proof; don't assume other physical ranges map. */
        UINT64 start = d->physical_start < 0x40000000 ? 0x40000000 : d->physical_start;
        if (end > 0x60000000) end = 0x60000000;
        if (end > start && end - start > arena->end - arena->next) {
            arena->next = start;
            arena->end = end;
        }
    }
    return arena->end > arena->next;
}

UINT64 early_page_alloc(early_pages *arena) {
    if (!arena || arena->next >= arena->end || arena->end - arena->next < 4096) return 0;
    UINT64 page = arena->next;
    arena->next += 4096;
    volatile UINT64 *words = (volatile UINT64 *)page;
    for (UINTN i = 0; i < 4096 / sizeof(UINT64); ++i) words[i] = 0;
    return page;
}
