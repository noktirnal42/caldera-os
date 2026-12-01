#include "pagetable.h"

#define DESC_BLOCK 1ULL
#define DESC_TABLE 3ULL
#define DESC_PAGE 3ULL
#define ADDR_MASK 0x0000FFFFFFFFF000ULL
#define BLOCK_MASK 0x0000FFFFFFE00000ULL

static volatile UINT64 *tbl(UINT64 phys) { return (volatile UINT64 *)(UINTN)phys; }

int caldera_tcr_decode(UINT64 tcr, UINT32 *start_level, UINT32 *root_entries) {
    UINT32 t0sz = (UINT32)(tcr & 63), tg0 = (UINT32)((tcr >> 14) & 3);
    if (!start_level || !root_entries || tg0 != 0 || (tcr & (1ULL << 7)) || t0sz < 16 || t0sz > 33) return 0;
    UINT32 va_bits = 64 - t0sz;
    if (t0sz <= 24) { *start_level = 0; *root_entries = 1U << (va_bits - 39); }
    else { *start_level = 1; *root_entries = 1U << (va_bits - 30); }
    return 1;
}

int caldera_mair_decode(UINT64 mair, caldera_mair_index *out) {
    if (!out) return 0;
    int normal = -1, device = -1, device_strict = -1, nc = -1;
    for (int i = 7; i >= 0; --i) { /* iterate downward so the lowest matching index wins */
        UINT8 b = (UINT8)(mair >> (i * 8));
        if (b == 0xFF) normal = i;
        else if (b == 0x04) device = i;
        else if (b == 0x00) device_strict = i;
        else if (b == 0x44) nc = i;
    }
    if (device < 0) device = device_strict;
    if (normal < 0 || device < 0) return 0;
    out->normal = (UINT8)normal;
    out->device = (UINT8)device;
    out->normal_nc = (UINT8)(nc < 0 ? normal : nc);
    return 1;
}

UINT64 caldera_pt_attrs(caldera_pt_kind kind, const caldera_mair_index *m) {
    UINT64 idx, sh, extra;
    switch (kind) {
    case CALDERA_PT_KERNEL_RX: idx = m->normal; sh = 3; extra = CALDERA_PT_AP_RO | CALDERA_PT_UXN; break;
    case CALDERA_PT_KERNEL_RO: idx = m->normal; sh = 3; extra = CALDERA_PT_AP_RO | CALDERA_PT_PXN | CALDERA_PT_UXN; break;
    case CALDERA_PT_KERNEL_RW: idx = m->normal; sh = 3; extra = CALDERA_PT_PXN | CALDERA_PT_UXN; break;
    case CALDERA_PT_DEVICE: idx = m->device; sh = 2; extra = CALDERA_PT_PXN | CALDERA_PT_UXN; break;
    case CALDERA_PT_USER_RX: idx = m->normal; sh = 3; extra = CALDERA_PT_AP_EL0 | CALDERA_PT_AP_RO | CALDERA_PT_PXN; break;
    case CALDERA_PT_USER_RO: idx = m->normal; sh = 3; extra = CALDERA_PT_AP_EL0 | CALDERA_PT_AP_RO | CALDERA_PT_PXN | CALDERA_PT_UXN; break;
    case CALDERA_PT_USER_RW: idx = m->normal; sh = 3; extra = CALDERA_PT_AP_EL0 | CALDERA_PT_PXN | CALDERA_PT_UXN; break;
    default: idx = m->normal_nc; sh = 2; extra = CALDERA_PT_PXN | CALDERA_PT_UXN; break;
    }
    return (idx << 2) | (sh << 8) | CALDERA_PT_AF | extra;
}

int caldera_pt_init(caldera_pt *pt, UINT32 start_level, UINT32 root_entries, caldera_pt_alloc_fn alloc, void *ctx) {
    if (!pt || !alloc || start_level > 1 || root_entries == 0 || root_entries > 512) return 0;
    pt->start_level = start_level;
    pt->root_entries = root_entries;
    pt->alloc = alloc;
    pt->ctx = ctx;
    pt->tables = 0;
    pt->root = alloc(ctx);
    if (!pt->root || (pt->root & (CALDERA_PT_PAGE - 1))) { pt->root = 0; return 0; }
    pt->tables = 1;
    return 1;
}

/* Next-level table behind *entry, creating it if the entry is empty. 0 on exhaustion or if the entry
 * is a block or guard hole. */
static volatile UINT64 *descend(caldera_pt *pt, volatile UINT64 *entry) {
    UINT64 e = *entry;
    if (e == 0) {
        UINT64 t = pt->alloc(pt->ctx);
        if (!t || (t & (CALDERA_PT_PAGE - 1))) return 0;
        ++pt->tables;
        *entry = (t & ADDR_MASK) | DESC_TABLE;
        return tbl(t);
    }
    if ((e & 3) == DESC_TABLE) return tbl(e & ADDR_MASK);
    return 0;
}

static volatile UINT64 *l2_table(caldera_pt *pt, UINT64 va) {
    volatile UINT64 *t = tbl(pt->root);
    UINT64 idx;
    if (pt->start_level == 0) {
        idx = va >> 39;
        if (idx >= pt->root_entries) return 0;
        t = descend(pt, &t[idx]);
        if (!t) return 0;
        idx = (va >> 30) & 511;
    } else {
        idx = va >> 30;
        if (idx >= pt->root_entries) return 0;
    }
    return descend(pt, &t[idx]);
}

static int map_impl(caldera_pt *pt, UINT64 va, UINT64 pa, UINT64 size, UINT64 attrs, int hole) {
    if (!pt || !pt->root || size == 0 || ((va | pa | size) & (CALDERA_PT_PAGE - 1))) return 0;
    if (va + size < va || pa + size < pa) return 0;
    while (size) {
        volatile UINT64 *l2 = l2_table(pt, va);
        if (!l2) return 0;
        volatile UINT64 *e = &l2[(va >> 21) & 511];
        UINT64 chunk = CALDERA_PT_BLOCK - (va & (CALDERA_PT_BLOCK - 1));
        if (chunk > size) chunk = size;
        if (!hole && chunk == CALDERA_PT_BLOCK && !((va | pa) & (CALDERA_PT_BLOCK - 1)) && *e == 0) {
            *e = (pa & BLOCK_MASK) | attrs | DESC_BLOCK;
        } else if (*e == 0 || (*e & 3) == DESC_TABLE) {
            volatile UINT64 *l3 = descend(pt, e);
            if (!l3) return 0;
            for (UINT64 off = 0; off < chunk; off += CALDERA_PT_PAGE) {
                volatile UINT64 *p = &l3[((va + off) >> 12) & 511];
                if (*p == 0) *p = hole ? CALDERA_PT_SW_HOLE : (((pa + off) & ADDR_MASK) | attrs | DESC_PAGE);
            }
        } /* else: an existing 2 MiB block already covers this chunk and wins */
        va += chunk; pa += chunk; size -= chunk;
    }
    return 1;
}

int caldera_pt_map(caldera_pt *pt, UINT64 va, UINT64 pa, UINT64 size, UINT64 attrs) {
    return map_impl(pt, va, pa, size, attrs, 0);
}

int caldera_pt_reserve(caldera_pt *pt, UINT64 va, UINT64 size) {
    return map_impl(pt, va, va, size, 0, 1);
}

int caldera_pt_translate(const caldera_pt *pt, UINT64 va, UINT64 *pa, UINT64 *attrs) {
    if (!pt || !pt->root) return 0;
    volatile UINT64 *t = tbl(pt->root);
    UINT64 e, idx;
    if (pt->start_level == 0) {
        idx = va >> 39;
        if (idx >= pt->root_entries) return 0;
        e = t[idx];
        if ((e & 3) != DESC_TABLE) return 0;
        t = tbl(e & ADDR_MASK);
        idx = (va >> 30) & 511;
    } else {
        idx = va >> 30;
        if (idx >= pt->root_entries) return 0;
    }
    e = t[idx];
    if ((e & 3) != DESC_TABLE) return 0;
    t = tbl(e & ADDR_MASK);
    e = t[(va >> 21) & 511];
    if ((e & 3) == DESC_BLOCK) {
        if (pa) *pa = (e & BLOCK_MASK) | (va & (CALDERA_PT_BLOCK - 1));
        if (attrs) *attrs = e & ~(BLOCK_MASK | 3ULL);
        return 1;
    }
    if ((e & 3) != DESC_TABLE) return 0;
    t = tbl(e & ADDR_MASK);
    e = t[(va >> 12) & 511];
    if ((e & 3) != DESC_PAGE) return 0;
    if (pa) *pa = (e & ADDR_MASK) | (va & (CALDERA_PT_PAGE - 1));
    if (attrs) *attrs = e & ~(ADDR_MASK | 3ULL);
    return 1;
}

UINT64 caldera_pt_unmap(caldera_pt *pt, UINT64 va, UINT64 size) {
    if (!pt || !pt->root || size == 0 || ((va | size) & (CALDERA_PT_PAGE - 1)) || va + size < va) return 0;
    UINT64 n = 0;
    for (UINT64 off = 0; off < size; off += CALDERA_PT_PAGE) {
        UINT64 a = va + off; volatile UINT64 *t = tbl(pt->root); UINT64 e, idx;
        if (pt->start_level == 0) { idx = a >> 39; if (idx >= pt->root_entries) continue; e = t[idx]; if ((e & 3) != DESC_TABLE) continue; t = tbl(e & ADDR_MASK); idx = (a >> 30) & 511; }
        else { idx = a >> 30; if (idx >= pt->root_entries) continue; }
        e = t[idx]; if ((e & 3) != DESC_TABLE) continue; t = tbl(e & ADDR_MASK);
        e = t[(a >> 21) & 511]; if ((e & 3) != DESC_TABLE) continue; t = tbl(e & ADDR_MASK);
        if ((t[(a >> 12) & 511] & 3) == DESC_PAGE) { t[(a >> 12) & 511] = 0; ++n; }
    }
    return n;
}

static UINT64 copy_table(caldera_pt *dst, const volatile UINT64 *from) {
    UINT64 page = dst->alloc(dst->ctx);
    if (!page || (page & (CALDERA_PT_PAGE - 1))) return 0;
    ++dst->tables;
    volatile UINT64 *to = tbl(page);
    for (UINT64 i = 0; i < 512; ++i) to[i] = from[i];
    return page;
}

int caldera_pt_fork(const caldera_pt *src, caldera_pt *dst, caldera_pt_alloc_fn alloc, void *ctx, UINT64 va) {
    if (!src || !dst || !alloc || !src->root || (va & (CALDERA_PT_BLOCK - 1))) return 0;
    dst->start_level = src->start_level;
    dst->root_entries = src->root_entries;
    dst->alloc = alloc;
    dst->ctx = ctx;
    dst->tables = 0;
    dst->root = 0;
    UINT64 root = copy_table(dst, tbl(src->root));
    if (!root) return 0;
    dst->root = root;
    volatile UINT64 *t = tbl(root);
    UINT64 idx = (src->start_level == 0) ? va >> 39 : va >> 30;
    if (idx >= src->root_entries) return 0;
    if (src->start_level == 0) {                   /* level 0 entry -> level 1 table, copy it too */
        UINT64 e = t[idx];
        if (e == 0) return 1;                      /* nothing shared on this path: maps will build fresh tables */
        if ((e & 3) != DESC_TABLE) return 0;
        UINT64 child = copy_table(dst, tbl(e & ADDR_MASK));
        if (!child) return 0;
        t[idx] = (child & ADDR_MASK) | DESC_TABLE;
        t = tbl(child);
        idx = (va >> 30) & 511;
    }
    UINT64 e = t[idx];                             /* level 1 entry -> level 2 table */
    if (e == 0) return 1;
    if ((e & 3) != DESC_TABLE) return 0;
    UINT64 l2 = copy_table(dst, tbl(e & ADDR_MASK));
    if (!l2) return 0;
    t[idx] = (l2 & ADDR_MASK) | DESC_TABLE;
    return tbl(l2)[(va >> 21) & 511] == 0;         /* the window must be free in the source */
}
