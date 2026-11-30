#ifndef CALDERA_USER_MINI_H
#define CALDERA_USER_MINI_H
/* A very small userland library: just enough string and number handling for the first programs. Not a libc. */
#include "caldera.h"
static inline uint64_t m_strlen(const char *s) { uint64_t n = 0; while (s[n]) ++n; return n; }
/* Print "<label><decimal value>\n". */
static inline void print_num(const char *label, int64_t v) {
    char buf[96]; uint64_t n = 0;
    for (; label[n] && n < 60; ++n) buf[n] = label[n];
    uint64_t u = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
    char digits[24]; int d = 0;
    do { digits[d++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) buf[n++] = '-';
    while (d) buf[n++] = digits[--d];
    buf[n++] = '\n';
    sys_print(buf, n);
}
#endif
