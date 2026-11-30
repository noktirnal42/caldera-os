#ifndef CALDERA_USER_TETHERIO_H
#define CALDERA_USER_TETHERIO_H
#include "libc.h"
#include "tether.h"
/* Glue between the sans-I/O Tether machine (kernel/tether.c) and a blocking socket descriptor, shared by `tether` and `tetherd`. */
#define TIO_CLOSED_BY_TRANSPORT (-100)
typedef struct { int fd; uint8_t buf[1100]; size_t have, pos; } tio_t;

static int tio_flush(tether_t *t, int fd) {
    for (;;) {
        size_t n; const uint8_t *o = tether_out(t, &n);
        if (!n) return 0;
        int64_t w = sys_write(fd, o, n);
        if (w <= 0) return -1;
        tether_out_consume(t, (size_t)w);
    }
}
/* Give the machine more input (reading the socket when the local buffer is empty). Returns the machine's code, or TIO_CLOSED_BY_TRANSPORT. */
static int tio_feed(tether_t *t, tio_t *io) {
    if (io->pos == io->have) {
        int64_t n = sys_read(io->fd, io->buf, sizeof io->buf);
        if (n <= 0) return TIO_CLOSED_BY_TRANSPORT;
        io->have = (size_t)n; io->pos = 0;
    }
    size_t used; int rc = tether_input(t, io->buf + io->pos, io->have - io->pos, &used);
    io->pos += used;
    return rc;
}
/* Next application record: 1 with data (buf must hold TETHER_MAX_DATA), 0 when the peer closed cleanly, negative on error. */
static int tio_recv(tether_t *t, tio_t *io, uint8_t *buf, size_t *len) {
    for (;;) {
        if (tether_read(t, buf, TETHER_MAX_DATA, len) == 1) return 1;
        if (tio_flush(t, io->fd)) return -1;
        int rc = tio_feed(t, io);
        if (rc == TETHER_E_CLOSED) return 0;
        if (rc < 0 && rc != TETHER_E_BUSY) return rc;
    }
}
/* Is there already input the machine has not seen (so waiting in poll for the socket would be wrong)? */
static int tio_pending(const tether_t *t, const tio_t *io) { return io->pos < io->have || t->app_ready; }
static int tio_send(tether_t *t, int fd, const void *data, size_t len) { int rc = tether_write(t, data, len); if (rc) return rc; return tio_flush(t, fd); }

static int unhex(const char *s, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        int v = 0;
        for (int k = 0; k < 2; ++k) { char c = s[2 * i + k]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d < 0) return 0; v = v * 16 + d; }
        out[i] = (uint8_t)v;
    }
    return 1;
}
static void tohex(const uint8_t *p, size_t n, char *out) { static const char h[] = "0123456789abcdef"; for (size_t i = 0; i < n; ++i) { out[2 * i] = h[p[i] >> 4]; out[2 * i + 1] = h[p[i] & 15]; } out[2 * n] = 0; }
static int64_t tio_read_file(const char *path, void *buf, size_t cap) {
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) return fd;
    size_t have = 0; int64_t r;
    while (have < cap && (r = sys_read((int)fd, (char *)buf + have, cap - have)) > 0) have += (size_t)r;
    sys_close((int)fd);
    return (int64_t)have;
}
static int tio_write_file(const char *path, const void *data, size_t n, int append) {
    int64_t fd = sys_open(path, CALDERA_O_CREAT | CALDERA_O_WRONLY | (append ? CALDERA_O_APPEND : CALDERA_O_TRUNC));
    if (fd < 0) return -1;
    int rc = write_all((int)fd, data, n);
    sys_close((int)fd);
    return rc;
}
/* Strong random bytes or nothing: never the weak flag. */
static int tio_random(void *buf, size_t n) {
    uint8_t *p = buf; size_t have = 0;
    while (have < n) { int64_t r = sys_getrandom(p + have, n - have > 256 ? 256 : n - have, 0); if (r <= 0) return (int)r; have += (size_t)r; }
    return 0;
}
#define TETHER_DIR "/ETC/TETHER"
#define TETHER_HOST_KEY "/ETC/TETHER/HOST.KEY"
#define TETHER_USER_KEY "/ETC/TETHER/USER.KEY"
#define TETHER_AUTHORIZED "/ETC/TETHER/AUTHORIZED"
#define TETHER_KNOWN "/ETC/TETHER/KNOWN"
#endif
