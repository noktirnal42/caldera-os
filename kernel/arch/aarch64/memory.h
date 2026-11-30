#ifndef CALDERA_ARM64_MEMORY_H
#define CALDERA_ARM64_MEMORY_H
#include "../../../bootloader/uefi.h"

/* UEFI memory descriptor as laid out in the handoff map (the stride may be larger than this struct). */
typedef struct {
    UINT32 type, padding;
    UINT64 physical_start, virtual_start, pages, attributes;
} memory_descriptor;

/* Early bump allocator: firmware mappings must still identity-map selected RAM. */
typedef struct { UINT64 next, end; } early_pages;
int early_pages_init(early_pages *arena, const CALDERA_HANDOFF *handoff);
UINT64 early_page_alloc(early_pages *arena);
#endif
