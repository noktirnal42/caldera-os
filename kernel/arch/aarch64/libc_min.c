/* The few C library routines the compiler may emit calls to even in freestanding code (struct copies, zero
 * initialisers). Compiled with -fno-builtin so the loops below are not turned back into calls to themselves. */
#include "../../../bootloader/uefi.h"

void *memset(void *dst, int value, UINTN n) {
    UINT8 *d = dst;
    for (UINTN i = 0; i < n; ++i) d[i] = (UINT8)value;
    return dst;
}

void *memcpy(void *restrict dst, const void *restrict src, UINTN n) {
    UINT8 *d = dst;
    const UINT8 *s = src;
    for (UINTN i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void *memmove(void *dst, const void *src, UINTN n) {
    UINT8 *d = dst;
    const UINT8 *s = src;
    if (d < s) { for (UINTN i = 0; i < n; ++i) d[i] = s[i]; }
    else { for (UINTN i = n; i > 0; --i) d[i - 1] = s[i - 1]; }
    return dst;
}

int memcmp(const void *a, const void *b, UINTN n) {
    const UINT8 *x = a, *y = b;
    for (UINTN i = 0; i < n; ++i) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
