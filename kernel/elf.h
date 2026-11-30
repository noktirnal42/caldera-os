#ifndef CALDERA_ELF_H
#define CALDERA_ELF_H
#include "../bootloader/uefi.h"

/* ELF64 little-endian AArch64 executable (ET_EXEC) loader front end. It only validates and describes: it never touches
 * memory outside the input file. The file is untrusted, so every offset, size and address is range-checked, and the segment
 * layout is held to the rules the kernel can enforce (W^X, page-aligned, inside the user window, no overlap). */
#define CALDERA_ELF_MAX_SEGMENTS 8u
enum { ELF_OK = 0, ELF_E_ARG = -1, ELF_E_MAGIC = -2, ELF_E_CLASS = -3, ELF_E_MACHINE = -4, ELF_E_TYPE = -5, ELF_E_HEADER = -6,
       ELF_E_SEGMENT = -7, ELF_E_RANGE = -8, ELF_E_WX = -9, ELF_E_OVERLAP = -10, ELF_E_ENTRY = -11, ELF_E_TOO_MANY = -12, ELF_E_ALIGN = -13 };
#define ELF_PF_X 1u
#define ELF_PF_W 2u
#define ELF_PF_R 4u

typedef struct {
    UINT64 vaddr, memsz, filesz, offset;     /* vaddr is page-aligned; memsz covers filesz plus zero fill */
    UINT32 flags;                            /* ELF_PF_* */
} caldera_elf_segment;

typedef struct {
    UINT64 entry;
    UINT32 segment_count;
    caldera_elf_segment segments[CALDERA_ELF_MAX_SEGMENTS];
} caldera_elf_image;

/* Check `file` (length `size`) and describe how to load it into [user_lo, user_hi). PT_LOAD segments must be page-aligned,
 * non-overlapping, never both writable and executable, entirely inside the window, with filesz <= memsz and the file data
 * inside the file. Other program header types (notes, TLS, GNU stack) are ignored; PT_INTERP and PT_DYNAMIC are refused
 * because there is no dynamic linker. The entry point must lie in an executable segment. */
int caldera_elf_parse(const void *file, UINT64 size, UINT64 user_lo, UINT64 user_hi, caldera_elf_image *out);
#endif
