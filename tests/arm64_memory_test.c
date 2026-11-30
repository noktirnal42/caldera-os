#include <assert.h>
#include <stdio.h>
#include "../kernel/arch/aarch64/memory.h"

typedef struct { UINT32 type, padding; UINT64 start, virtual_start, pages, attributes, extra; } descriptor;

int main(void) {
    descriptor map[] = {
        {4, 0, 0x41000000, 0, 0x1000, 0, 0}, /* reserved loader memory */
        {7, 0, 0x43000000, 0, 4, 0, 0},
        {7, 0, 0x44000000, 0, 8, 0, 0},
        {7, 0, 0x50000001, 0, 0x1000, 0, 0}, /* unaligned */
        {7, 0, 0xfffffffffffff000ULL, 0, 2, 0, 0}, /* overflow */
        {7, 0, 0x5ffff000, 0, 4, 0, 0}, /* clipped at RAM limit */
    };
    CALDERA_HANDOFF handoff = {0};
    handoff.MemoryMap = (UINT64)(UINTN)map;
    handoff.MemoryMapSize = sizeof(map);
    handoff.MemoryDescriptorSize = sizeof(descriptor);
    early_pages arena;
    assert(early_pages_init(&arena, &handoff));
    assert(arena.next == 0x44000000 && arena.end == 0x44008000);
    handoff.MemoryMapSize--;
    assert(!early_pages_init(&arena, &handoff));
    handoff.MemoryMapSize++;
    handoff.MemoryDescriptorSize = 41;
    assert(!early_pages_init(&arena, &handoff));
    handoff.MemoryDescriptorSize = sizeof(descriptor);
    handoff.MemoryMap++;
    assert(!early_pages_init(&arena, &handoff));
    assert(early_page_alloc(0) == 0);
    arena.next = arena.end = 0x44000000;
    assert(early_page_alloc(&arena) == 0);
    puts("ARM64 early memory map tests passed");
    return 0;
}
