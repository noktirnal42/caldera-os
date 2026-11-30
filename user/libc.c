#include "libc.h"

size_t strlen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { ++a; ++b; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (size_t i = 0; i < n; ++i) { if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i]; if (!a[i]) return 0; } return 0; }
char *strchr(const char *s, int c) { for (;; ++s) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
void *memcpy(void *dst, const void *src, size_t n) { unsigned char *d = dst; const unsigned char *s = src; for (size_t i = 0; i < n; ++i) d[i] = s[i]; return dst; }
void *memmove(void *dst, const void *src, size_t n) { unsigned char *d = dst; const unsigned char *s = src; if (d < s) { for (size_t i = 0; i < n; ++i) d[i] = s[i]; } else { for (size_t i = n; i > 0; --i) d[i - 1] = s[i - 1]; } return dst; }
void *memset(void *dst, int c, size_t n) { unsigned char *d = dst; for (size_t i = 0; i < n; ++i) d[i] = (unsigned char)c; return dst; }
int memcmp(const void *a, const void *b, size_t n) { const unsigned char *x = a, *y = b; for (size_t i = 0; i < n; ++i) if (x[i] != y[i]) return x[i] - y[i]; return 0; }

int64_t atoi(const char *s) {
    int64_t sign = 1, v = 0;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '-') { sign = -1; ++s; } else if (*s == '+') ++s;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); ++s; }
    return sign * v;
}

int write_all(int fd, const void *buf, size_t n) {
    const char *p = buf;
    while (n) {
        int64_t w = sys_write(fd, p, n > 4096 ? 4096 : n);
        if (w < 0) return (int)w;
        if (w == 0) return -1;
        p += w; n -= (size_t)w;
    }
    return 0;
}

/* Output is collected in a small buffer and written in as few system calls as possible. */
typedef struct { int fd; char buf[256]; size_t n; int total, error; } out_t;
static void flush(out_t *o) { if (o->n && !o->error && write_all(o->fd, o->buf, o->n) != 0) o->error = 1; o->n = 0; }
static void put(out_t *o, char c) { if (o->n == sizeof o->buf) flush(o); o->buf[o->n++] = c; ++o->total; }

static void put_number(out_t *o, uint64_t v, unsigned base, int upper, int negative, int width, int left, int zero) {
    char digits[24]; int n = 0;
    do { unsigned d = (unsigned)(v % base); digits[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); v /= base; } while (v);
    int len = n + (negative ? 1 : 0), pad = width > len ? width - len : 0;
    if (!left && !zero) while (pad--) put(o, ' ');
    if (negative) put(o, '-');
    if (!left && zero) while (pad--) put(o, '0');
    while (n) put(o, digits[--n]);
    if (left) while (pad--) put(o, ' ');
}

int vfdprintf(int fd, const char *fmt, va_list ap) {
    out_t o; o.fd = fd; o.n = 0; o.total = 0; o.error = 0;
    for (; *fmt; ++fmt) {
        if (*fmt != '%') { put(&o, *fmt); continue; }
        ++fmt;
        int left = 0, zero = 0, width = 0, longs = 0;
        for (;; ++fmt) { if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else break; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); ++fmt; }
        while (*fmt == 'l' || *fmt == 'z') { ++longs; ++fmt; }
        switch (*fmt) {
        case 's': { const char *s = va_arg(ap, const char *); if (!s) s = "(null)"; int len = (int)strlen(s), pad = width > len ? width - len : 0; if (!left) while (pad--) put(&o, ' '); while (*s) put(&o, *s++); if (left) while (pad--) put(&o, ' '); break; }
        case 'c': put(&o, (char)va_arg(ap, int)); break;
        case 'd': case 'i': { int64_t v = longs ? va_arg(ap, int64_t) : (int64_t)va_arg(ap, int); put_number(&o, v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v, 10, 0, v < 0, width, left, zero); break; }
        case 'u': { uint64_t v = longs ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned); put_number(&o, v, 10, 0, 0, width, left, zero); break; }
        case 'x': case 'X': { uint64_t v = longs ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned); put_number(&o, v, 16, *fmt == 'X', 0, width, left, zero); break; }
        case 'p': { uint64_t v = (uint64_t)va_arg(ap, void *); put(&o, '0'); put(&o, 'x'); put_number(&o, v, 16, 0, 0, 0, 0, 0); break; }
        case '%': put(&o, '%'); break;
        case 0: --fmt; break;
        default: put(&o, '%'); put(&o, *fmt); break;
        }
    }
    flush(&o);
    return o.error ? -1 : o.total;
}
int fdprintf(int fd, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfdprintf(fd, fmt, ap); va_end(ap); return r; }
int printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfdprintf(1, fmt, ap); va_end(ap); return r; }
int eprintf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfdprintf(2, fmt, ap); va_end(ap); return r; }
