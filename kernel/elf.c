#include "elf.h"

static UINT32 u16(const UINT8 *p) { return (UINT32)(p[0] | p[1] << 8); }
static UINT32 u32(const UINT8 *p) { return (UINT32)p[0] | (UINT32)p[1] << 8 | (UINT32)p[2] << 16 | (UINT32)p[3] << 24; }
static UINT64 u64(const UINT8 *p) { return u32(p) | (UINT64)u32(p + 4) << 32; }

#define PT_LOAD 1u
#define PT_DYNAMIC 2u
#define PT_INTERP 3u
#define PAGE 4096ull

int caldera_elf_parse(const void *file, UINT64 size, UINT64 user_lo, UINT64 user_hi, caldera_elf_image *out) {
    if (!file || !out || user_lo >= user_hi || (user_lo & (PAGE - 1)) || (user_hi & (PAGE - 1))) return ELF_E_ARG;
    const UINT8 *f = file;
    UINT8 *z = (UINT8 *)out;
    for (UINT64 i = 0; i < sizeof *out; ++i) z[i] = 0;
    if (size < 64) return ELF_E_HEADER;
    if (f[0] != 0x7F || f[1] != 'E' || f[2] != 'L' || f[3] != 'F') return ELF_E_MAGIC;
    if (f[4] != 2 || f[5] != 1 || f[6] != 1) return ELF_E_CLASS;                    /* 64-bit, little-endian, version 1 */
    if (u16(f + 16) != 2) return ELF_E_TYPE;                                         /* ET_EXEC: fixed addresses, no relocation */
    if (u16(f + 18) != 183) return ELF_E_MACHINE;                                    /* EM_AARCH64 */
    UINT64 entry = u64(f + 24), phoff = u64(f + 32);
    UINT32 phentsize = u16(f + 54), phnum = u16(f + 56);
    if (phentsize != 56 || phnum == 0 || phnum > 64) return ELF_E_HEADER;
    if (phoff > size || (UINT64)phnum * phentsize > size - phoff) return ELF_E_HEADER;
    UINT32 count = 0;
    for (UINT32 i = 0; i < phnum; ++i) {
        const UINT8 *ph = f + phoff + (UINT64)i * phentsize;
        UINT32 type = u32(ph), flags = u32(ph + 4);
        UINT64 offset = u64(ph + 8), vaddr = u64(ph + 16), filesz = u64(ph + 32), memsz = u64(ph + 40);
        if (type == PT_INTERP || type == PT_DYNAMIC) return ELF_E_TYPE;              /* needs a dynamic linker we do not have */
        if (type != PT_LOAD) continue;
        if (memsz == 0) continue;
        if (count >= CALDERA_ELF_MAX_SEGMENTS) return ELF_E_TOO_MANY;
        if (filesz > memsz) return ELF_E_SEGMENT;
        if (offset > size || filesz > size - offset) return ELF_E_RANGE;             /* the file data must be inside the file */
        if ((vaddr & (PAGE - 1)) != (offset & (PAGE - 1))) return ELF_E_ALIGN;       /* congruent, as the format requires */
        if (vaddr & (PAGE - 1)) return ELF_E_ALIGN;                                  /* we map whole pages: no sharing a page between segments */
        if (vaddr < user_lo || vaddr >= user_hi) return ELF_E_RANGE;
        if (memsz > user_hi - vaddr) return ELF_E_RANGE;                              /* also catches wraparound */
        UINT64 end = (vaddr + memsz + PAGE - 1) & ~(PAGE - 1);
        if (end > user_hi) return ELF_E_RANGE;
        if ((flags & ELF_PF_W) && (flags & ELF_PF_X)) return ELF_E_WX;
        if (!(flags & (ELF_PF_R | ELF_PF_W | ELF_PF_X))) return ELF_E_SEGMENT;
        for (UINT32 k = 0; k < count; ++k) {                                          /* page ranges must not overlap */
            UINT64 a = out->segments[k].vaddr, b = (a + out->segments[k].memsz + PAGE - 1) & ~(PAGE - 1);
            if (vaddr < b && a < end) return ELF_E_OVERLAP;
        }
        caldera_elf_segment *s = &out->segments[count++];
        s->vaddr = vaddr; s->memsz = memsz; s->filesz = filesz; s->offset = offset; s->flags = flags;
    }
    if (count == 0) return ELF_E_SEGMENT;
    int entry_ok = 0;
    for (UINT32 k = 0; k < count; ++k)
        if ((out->segments[k].flags & ELF_PF_X) && entry >= out->segments[k].vaddr && entry < out->segments[k].vaddr + out->segments[k].memsz && !(entry & 3)) entry_ok = 1;
    if (!entry_ok) return ELF_E_ENTRY;
    out->entry = entry;
    out->segment_count = count;
    return ELF_OK;
}
