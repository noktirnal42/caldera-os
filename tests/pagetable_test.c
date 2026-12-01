#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/pagetable.h"

static void *pool[64];
static unsigned used, limit;
static UINT64 alloc_page(void *ctx) {
    (void)ctx;
    if (used >= limit) return 0;
    void *p = aligned_alloc(4096, 4096);
    memset(p, 0, 4096);
    pool[used++] = p;
    return (UINT64)(UINTN)p;
}
static void release(void) { for (unsigned i = 0; i < used; ++i) free(pool[i]); used = 0; }

static const caldera_mair_index M = {5, 1, 3};

static void test_decoders(void) {
    UINT32 sl, n;
    assert(caldera_tcr_decode(16, &sl, &n) && sl == 0 && n == 512);
    assert(caldera_tcr_decode(24, &sl, &n) && sl == 0 && n == 2);
    assert(caldera_tcr_decode(25, &sl, &n) && sl == 1 && n == 512);
    assert(caldera_tcr_decode(33, &sl, &n) && sl == 1 && n == 2);
    assert(!caldera_tcr_decode(15, &sl, &n) && !caldera_tcr_decode(34, &sl, &n));
    assert(!caldera_tcr_decode(16 | (2ULL << 14), &sl, &n));   /* 16 KiB granule */
    assert(!caldera_tcr_decode(16 | (1ULL << 7), &sl, &n));    /* EPD0: walks disabled */
    assert(!caldera_tcr_decode(16, 0, &n));

    caldera_mair_index m;
    UINT64 edk2 = 0x04ULL << 8 | 0x0CULL << 16 | 0x44ULL << 24 | 0xBBULL << 32 | 0xFFULL << 40;
    assert(caldera_mair_decode(edk2, &m) && m.normal == 5 && m.device == 1 && m.normal_nc == 3);
    assert(caldera_mair_decode(0xFFULL << 8, &m) && m.normal == 1 && m.device == 0 && m.normal_nc == 1);
    assert(!caldera_mair_decode(0x04, &m));                    /* no Normal WB */
    assert(caldera_mair_decode(0xFF, &m) && m.normal == 0 && m.device == 1); /* falls back to nGnRnE (0x00) */
    assert(!caldera_mair_decode(~0ULL, &m));                   /* all Normal, no device type */
}

static void test_attrs(void) {
    for (int k = CALDERA_PT_KERNEL_RX; k <= CALDERA_PT_USER_RW; ++k) {
        UINT64 a = caldera_pt_attrs((caldera_pt_kind)k, &M);
        int user = k >= CALDERA_PT_USER_RX;
        assert(a & CALDERA_PT_AF);
        int writable = !(a & CALDERA_PT_AP_RO), el1_exec = !(a & CALDERA_PT_PXN), el0_exec = !(a & CALDERA_PT_UXN);
        assert(!(writable && (el1_exec || el0_exec)));         /* W^X for whoever can run the page */
        assert(user == !!(a & CALDERA_PT_AP_EL0));             /* only user kinds are EL0-accessible */
        if (user) assert(!el1_exec);                           /* the kernel never executes user pages */
        else assert(!el0_exec);                                /* EL0 never executes kernel pages */
    }
    UINT64 urx = caldera_pt_attrs(CALDERA_PT_USER_RX, &M), urw = caldera_pt_attrs(CALDERA_PT_USER_RW, &M);
    assert((urx & CALDERA_PT_AP_RO) && !(urx & CALDERA_PT_UXN));       /* user code: read/execute */
    assert(!(urw & CALDERA_PT_AP_RO) && (urw & CALDERA_PT_UXN));       /* user data: read/write, no execute */
    assert(!(caldera_pt_attrs(CALDERA_PT_KERNEL_RX, &M) & CALDERA_PT_PXN));
    assert(((caldera_pt_attrs(CALDERA_PT_DEVICE, &M) >> 2) & 7) == 1);
    assert(((caldera_pt_attrs(CALDERA_PT_NORMAL_NC, &M) >> 2) & 7) == 3);
    assert(((caldera_pt_attrs(CALDERA_PT_KERNEL_RW, &M) >> 2) & 7) == 5);
}

static void test_config(UINT32 start_level, UINT32 entries) {
    caldera_pt pt;
    UINT64 pa, at;
    limit = 64;
    assert(!caldera_pt_init(&pt, 2, 512, alloc_page, 0) && !caldera_pt_init(&pt, 0, 0, alloc_page, 0));
    assert(!caldera_pt_init(&pt, 0, 513, alloc_page, 0) && !caldera_pt_init(&pt, 0, 4, 0, 0));
    assert(caldera_pt_init(&pt, start_level, entries, alloc_page, 0) && pt.tables == 1);
    UINT64 RX = caldera_pt_attrs(CALDERA_PT_KERNEL_RX, &M), RW = caldera_pt_attrs(CALDERA_PT_KERNEL_RW, &M);

    /* aligned 4 MiB becomes two 2 MiB blocks: root (+L1 when level 0) + L2 */
    assert(caldera_pt_map(&pt, 0x40000000, 0x40000000, 0x400000, RW));
    assert(pt.tables == (start_level == 0 ? 3u : 2u));
    assert(caldera_pt_translate(&pt, 0x40123456, &pa, &at) && pa == 0x40123456 && at == RW);
    assert(caldera_pt_translate(&pt, 0x403fffff, &pa, &at) && pa == 0x403fffff);
    assert(!caldera_pt_translate(&pt, 0x40400000, &pa, &at));
    assert(!caldera_pt_translate(&pt, 0x3fffffff, &pa, &at));

    /* existing wins: pages mapped first survive a later block-sized map; the rest fills at 4 KiB */
    assert(caldera_pt_map(&pt, 0x50001000, 0x50001000, 0x1000, RW));
    assert(caldera_pt_map(&pt, 0x50000000, 0x50000000, 0x200000, RX));
    assert(caldera_pt_translate(&pt, 0x50001800, &pa, &at) && at == RW);
    assert(caldera_pt_translate(&pt, 0x50000000, &pa, &at) && at == RX);
    assert(caldera_pt_translate(&pt, 0x501ff000, &pa, &at) && at == RX);
    /* ...and an existing block survives a later page map */
    assert(caldera_pt_map(&pt, 0x40001000, 0x40001000, 0x1000, RX));
    assert(caldera_pt_translate(&pt, 0x40001000, &pa, &at) && at == RW);

    /* unmap: 4 KiB pages go, neighbours and blocks stay, nothing else is touched */
    assert(caldera_pt_map(&pt, 0x80000000, 0x90000000, 0x5000, RW) && caldera_pt_unmap(&pt, 0x80001000, 0x2000) == 2);
    assert(caldera_pt_translate(&pt, 0x80000fff, &pa, &at) && !caldera_pt_translate(&pt, 0x80001000, &pa, &at) && !caldera_pt_translate(&pt, 0x80002fff, &pa, &at) && caldera_pt_translate(&pt, 0x80003000, &pa, &at) && pa == 0x90003000);
    assert(caldera_pt_unmap(&pt, 0x80001000, 0x2000) == 0 && caldera_pt_unmap(&pt, 0x20000000, 0x1000) == 0 && caldera_pt_unmap(&pt, 0x80000001, 0x1000) == 0 && caldera_pt_unmap(&pt, 0x80000000, 0) == 0 && caldera_pt_unmap(0, 0, 0x1000) == 0);   /* already gone, never mapped, unaligned */
    assert(caldera_pt_unmap(&pt, 0x40000000, 0x2000) == 0 && caldera_pt_translate(&pt, 0x40000000, &pa, &at));                                                                                                            /* a 2 MiB block is not a 4 KiB page: untouched */
    assert(caldera_pt_unmap(&pt, 0x80000000, 0x5000) == 3 && !caldera_pt_translate(&pt, 0x80004000, &pa, &at));

    /* guard hole: stays unmapped, neighbors map, later maps do not fill it */
    assert(caldera_pt_reserve(&pt, 0x60005000, 0x1000));
    assert(caldera_pt_map(&pt, 0x60000000, 0x60000000, 0x200000, RW));
    assert(!caldera_pt_translate(&pt, 0x60005000, &pa, &at) && !caldera_pt_translate(&pt, 0x60005fff, &pa, &at));
    assert(caldera_pt_translate(&pt, 0x60004fff, &pa, &at) && caldera_pt_translate(&pt, 0x60006000, &pa, &at));

    /* non-identity mapping and unaligned region edges */
    assert(caldera_pt_map(&pt, 0x10000000, 0x80000000, 0x3000, RX));
    assert(caldera_pt_translate(&pt, 0x10002abc, &pa, &at) && pa == 0x80002abc);
    assert(!caldera_pt_translate(&pt, 0x10003000, &pa, &at));
    assert(caldera_pt_map(&pt, 0x70180000, 0x70180000, 0x100000, RW)); /* straddles a 2 MiB boundary */
    assert(caldera_pt_translate(&pt, 0x70180000, &pa, &at) && caldera_pt_translate(&pt, 0x7027f000, &pa, &at));
    assert(!caldera_pt_translate(&pt, 0x70280000, &pa, &at));

    /* argument validation */
    assert(!caldera_pt_map(&pt, 0x1001, 0x1000, 0x1000, RW) && !caldera_pt_map(&pt, 0x1000, 0x1000, 0x800, RW));
    assert(!caldera_pt_map(&pt, 0x1000, 0x1000, 0, RW));
    assert(!caldera_pt_map(&pt, ~0ULL - 0xfff, 0x1000, 0x2000, RW));  /* va overflow */
    assert(!caldera_pt_map(&pt, 0x1000, ~0ULL - 0xfff, 0x2000, RW));  /* pa overflow */
    UINT64 beyond = (UINT64)entries << (start_level == 0 ? 39 : 30);
    assert(!caldera_pt_map(&pt, beyond, beyond, 0x1000, RW));          /* past the configured VA range */
    assert(!caldera_pt_translate(&pt, beyond, &pa, &at));
    assert(!caldera_pt_translate(0, 0x1000, &pa, &at));
    release();

    /* table exhaustion is reported, not ignored */
    limit = 2;
    assert(caldera_pt_init(&pt, start_level, entries, alloc_page, 0));
    assert(!caldera_pt_map(&pt, 0x40000000, 0x40000000, 0x1000, RW));
    release();
    limit = 0;
    assert(!caldera_pt_init(&pt, start_level, entries, alloc_page, 0) && pt.root == 0);
    assert(!caldera_pt_map(&pt, 0x40000000, 0x40000000, 0x1000, RW)); /* refuses a failed root */
}

static UINT64 digest(UINT64 table) {
    const UINT64 *t = (const UINT64 *)(UINTN)table;
    UINT64 h = 1469598103934665603ULL;
    for (int i = 0; i < 512; ++i) h = (h ^ t[i]) * 1099511628211ULL;
    return h;
}

/* Private copy of the path to a user window: later maps never reach the source tree. */
static void test_fork(UINT32 start_level, UINT32 entries) {
    caldera_pt kernel, proc, proc2;
    UINT64 pa, at;
    limit = 64;
    assert(caldera_pt_init(&kernel, start_level, entries, alloc_page, 0));
    UINT64 RW = caldera_pt_attrs(CALDERA_PT_KERNEL_RW, &M), URW = caldera_pt_attrs(CALDERA_PT_USER_RW, &M);
    assert(caldera_pt_map(&kernel, 0x08000000, 0x08000000, 0x1000, RW));     /* shares the first 1 GiB's L2 with the window */
    assert(caldera_pt_map(&kernel, 0x40000000, 0x40000000, 0x200000, RW));
    UINT64 before_root = digest(kernel.root);
    unsigned tables_before = used;

    assert(caldera_pt_fork(&kernel, &proc, alloc_page, 0, 0x400000));
    assert(proc.root != kernel.root && proc.start_level == start_level);
    assert(proc.tables == (start_level == 0 ? 3u : 2u));                      /* root, (L1), L2 copied */
    assert(caldera_pt_map(&proc, 0x400000, 0x70000000, 0x2000, URW));          /* user page backed by other memory */
    assert(caldera_pt_translate(&proc, 0x401abc, &pa, &at) && pa == 0x70001abc && at == URW);
    assert(caldera_pt_translate(&proc, 0x08000000, &pa, &at) && pa == 0x08000000);     /* kernel mappings still visible */
    assert(caldera_pt_translate(&proc, 0x40000100, &pa, &at) && !(at & CALDERA_PT_AP_EL0));
    /* the source never sees the user mapping, and its tables are bit-for-bit unchanged */
    assert(!caldera_pt_translate(&kernel, 0x400000, &pa, &at));
    assert(digest(kernel.root) == before_root);
    assert(used > tables_before);

    /* two processes: same virtual address, different memory */
    assert(caldera_pt_fork(&kernel, &proc2, alloc_page, 0, 0x400000));
    assert(caldera_pt_map(&proc2, 0x400000, 0x71000000, 0x1000, URW));
    UINT64 pa1, pa2;
    assert(caldera_pt_translate(&proc, 0x400000, &pa1, &at) && caldera_pt_translate(&proc2, 0x400000, &pa2, &at) && pa1 != pa2);
    assert(!caldera_pt_translate(&proc2, 0x401000, &pa, &at));                  /* proc's second page is not in proc2 */

    /* refuses: misaligned window, occupied window, null arguments, allocation failure */
    assert(!caldera_pt_fork(&kernel, &proc2, alloc_page, 0, 0x401000) && !caldera_pt_fork(0, &proc2, alloc_page, 0, 0x400000));
    assert(!caldera_pt_fork(&kernel, 0, alloc_page, 0, 0x400000) && !caldera_pt_fork(&kernel, &proc2, 0, 0, 0x400000));
    assert(caldera_pt_map(&kernel, 0x800000, 0x800000, 0x1000, RW));
    assert(!caldera_pt_fork(&kernel, &proc2, alloc_page, 0, 0x800000));          /* window not empty in the source */
    UINT64 beyond = (UINT64)entries << (start_level == 0 ? 39 : 30);
    assert(!caldera_pt_fork(&kernel, &proc2, alloc_page, 0, beyond));
    limit = used + 1;                                                           /* root copy succeeds, the next page does not */
    assert(!caldera_pt_fork(&kernel, &proc2, alloc_page, 0, 0x400000));
    release();
}

int main(void) {
    test_decoders();
    test_attrs();
    test_config(0, 512);  /* T0SZ 16 style: 48-bit VA, walk starts at level 0 */
    test_config(1, 4);    /* T0SZ 32 style: 32-bit VA, walk starts at level 1 */
    test_fork(0, 512);
    test_fork(1, 4);
    puts("ARM64 page table tests passed");
    return 0;
}
