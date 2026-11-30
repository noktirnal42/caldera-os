#ifndef CALDERA_USER_LIBC_H
#define CALDERA_USER_LIBC_H
/* A very small C library for the first programs: strings, memory, number parsing, printf. Not complete, not POSIX. */
#include <stdarg.h>
#include "caldera.h"
typedef uint64_t size_t;
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strchr(const char *s, int c);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
int64_t atoi(const char *s);                          /* optional sign, decimal digits; stops at the first other character */
/* printf-style output to a descriptor: %s %c %d %i %u %x %X %p %% with optional width, '-' and '0' flags and l/ll/z length modifiers. */
int vfdprintf(int fd, const char *fmt, va_list ap);
int fdprintf(int fd, const char *fmt, ...);
int printf(const char *fmt, ...);                      /* to descriptor 1 */
int eprintf(const char *fmt, ...);                     /* to descriptor 2 */
int write_all(int fd, const void *buf, size_t n);      /* keeps writing until everything is accepted; 0 on success, negative on error */
#endif
