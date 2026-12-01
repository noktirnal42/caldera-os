#ifndef CALDERA_USER_NETUTIL_H
#define CALDERA_USER_NETUTIL_H
#include "libc.h"
/* "a.b.c.d" -> host-order IPv4 integer; 0 on a malformed address (0.0.0.0 is not a usable peer). */
static inline uint32_t parse_ipv4(const char *s) {
    uint32_t ip = 0; int parts = 0;
    for (;;) {
        if (*s < '0' || *s > '9') return 0;
        uint32_t v = 0; int digits = 0;
        while (*s >= '0' && *s <= '9') { v = v * 10 + (uint32_t)(*s++ - '0'); if (++digits > 3 || v > 255) return 0; }
        ip = (ip << 8) | v; ++parts;
        if (!*s) break;
        if (*s++ != '.') return 0;
    }
    return parts == 4 ? ip : 0;
}

#include "ipv6addr.h"

/* ---- DNS (A records) over UDP ---- */
static inline int put_name(uint8_t *q, int cap, const char *name) {
    int n = 0;
    while (*name) {
        const char *dot = name; int len = 0;
        while (dot[len] && dot[len] != '.') ++len;
        if (len < 1 || len > 63 || n + len + 2 > cap) return -1;
        q[n++] = (uint8_t)len; memcpy(q + n, name, (size_t)len); n += len;
        name += len; if (*name == '.') ++name;
    }
    if (n + 1 > cap) return -1;
    q[n++] = 0;
    return n;
}
static inline int skip_name(const uint8_t *m, int n, int pos) {
    while (pos < n) {
        if (m[pos] == 0) return pos + 1;
        if ((m[pos] & 0xC0) == 0xC0) return pos + 2 <= n ? pos + 2 : -1;
        pos += 1 + m[pos];
    }
    return -1;
}

/* Look up `name`; returns 0 with *ip set, 1 if the server said no / had no address, 2 on no reply or a send failure, 3 if sockets are not allowed,
 * 4 for a malformed name. */
static inline int resolve_name6(const char *name, const uint8_t server[16], uint32_t *ip);
static inline int resolve_name(const char *name, uint32_t server, uint32_t *ip) {
    int64_t fd = sys_socket(CALDERA_SOCK_UDP);
    if (fd == CALDERA_E_PERM) return 3;
    if (fd < 0) return 2;
    sys_socktimeout((int)fd, 2000);
    uint8_t q[300], r[600];
    uint16_t id = 0xCA1D;
    memset(q, 0, 12); q[0] = (uint8_t)(id >> 8); q[1] = (uint8_t)id; q[2] = 1; q[5] = 1;
    int n = put_name(q + 12, (int)sizeof q - 12 - 4, name);
    if (n < 0) { sys_close((int)fd); return 4; }
    int qlen = 12 + n; q[qlen++] = 0; q[qlen++] = 1; q[qlen++] = 0; q[qlen++] = 1;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (sys_sendto((int)fd, q, (uint64_t)qlen, server, 53) < 0) { sys_close((int)fd); return 2; }
        int64_t got = sys_recvfrom((int)fd, r, sizeof r, 0);
        if (got == CALDERA_E_TIMEDOUT) continue;
        if (got < 12) { sys_close((int)fd); return 2; }
        if (r[0] != (uint8_t)(id >> 8) || r[1] != (uint8_t)id || !(r[2] & 0x80)) continue;
        sys_close((int)fd);
        if ((r[3] & 15) != 0) return 1;
        int pos = skip_name(r, (int)got, 12);
        if (pos < 0) return 1;
        pos += 4;
        int an = (r[6] << 8) | r[7];
        for (int i = 0; i < an && pos < got; ++i) {
            pos = skip_name(r, (int)got, pos);
            if (pos < 0 || pos + 10 > got) break;
            int type = (r[pos] << 8) | r[pos + 1], rdlen = (r[pos + 8] << 8) | r[pos + 9];
            pos += 10;
            if (type == 1 && rdlen == 4 && pos + 4 <= got) { *ip = ((uint32_t)r[pos] << 24) | ((uint32_t)r[pos + 1] << 16) | ((uint32_t)r[pos + 2] << 8) | r[pos + 3]; return 0; }
            pos += rdlen;
        }
        return 1;
    }
    sys_close((int)fd);
    return 2;
}
static inline int resolve_name6(const char *name, const uint8_t server[16], uint32_t *ip) {
    int64_t fd = sys_socket(CALDERA_SOCK_UDP6);
    if (fd == CALDERA_E_PERM) return 3;
    if (fd < 0) return 2;
    sys_socktimeout((int)fd, 2000);
    uint8_t q[300], r[600];
    uint16_t id = 0xCA1D;
    memset(q, 0, 12); q[0] = (uint8_t)(id >> 8); q[1] = (uint8_t)id; q[2] = 1; q[5] = 1;
    int n = put_name(q + 12, (int)sizeof q - 12 - 4, name);
    if (n < 0) { sys_close((int)fd); return 4; }
    int qlen = 12 + n; q[qlen++] = 0; q[qlen++] = 1; q[qlen++] = 0; q[qlen++] = 1;
    for (int attempt = 0; attempt < 2; ++attempt) {
        caldera_sockaddr6 sv; memcpy(sv.ip, server, 16); sv.port = 53;
        if (sys_sendto6((int)fd, q, (uint64_t)qlen, &sv) < 0) { sys_close((int)fd); return 2; }
        int64_t got = sys_recvfrom6((int)fd, r, sizeof r, 0);
        if (got == CALDERA_E_TIMEDOUT) continue;
        if (got < 12) { sys_close((int)fd); return 2; }
        if (r[0] != (uint8_t)(id >> 8) || r[1] != (uint8_t)id || !(r[2] & 0x80)) continue;
        sys_close((int)fd);
        if ((r[3] & 15) != 0) return 1;
        int pos = skip_name(r, (int)got, 12);
        if (pos < 0) return 1;
        pos += 4;
        int an = (r[6] << 8) | r[7];
        for (int i = 0; i < an && pos < got; ++i) {
            pos = skip_name(r, (int)got, pos);
            if (pos < 0 || pos + 10 > got) break;
            int type = (r[pos] << 8) | r[pos + 1], rdlen = (r[pos + 8] << 8) | r[pos + 9];
            pos += 10;
            if (type == 1 && rdlen == 4 && pos + 4 <= got) { *ip = ((uint32_t)r[pos] << 24) | ((uint32_t)r[pos + 1] << 16) | ((uint32_t)r[pos + 2] << 8) | r[pos + 3]; return 0; }
            pos += rdlen;
        }
        return 1;
    }
    sys_close((int)fd);
    return 2;
}
/* Read up to cap bytes of a small file; returns the byte count, or a negative error. */
static inline int64_t tio_read_file_simple(const char *path, void *buf, size_t cap) {
    int64_t fd = sys_open(path, CALDERA_O_RDONLY); if (fd < 0) return fd;
    size_t have = 0; int64_t r; while (have < cap && (r = sys_read((int)fd, (char *)buf + have, cap - have)) > 0) have += (size_t)r;
    sys_close((int)fd); return (int64_t)have;
}
#endif
