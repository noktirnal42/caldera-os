#ifndef CALDERA_USER_IPV6ADDR_H
#define CALDERA_USER_IPV6ADDR_H
#include <stdint.h>
/* IPv6 address text: parsing ("2001:db8::1", "::", "fe80::1:2") and RFC 5952 formatting (longest run of zero groups compressed, lower case, no leading zeros). Pure; host-tested against Python's ipaddress. */
/* "2001:db8::1" -> 16 bytes; 1 on success, 0 on a malformed address (no zone ids, no embedded IPv4). */
static inline int parse_ipv6(const char *s, uint8_t out[16]) {
    uint16_t head[8], tail[8]; int nh = 0, nt = 0, gap = 0, *n = &nh; uint16_t *dst = head;
    if (s[0] == ':' && s[1] == ':') { gap = 1; s += 2; n = &nt; dst = tail; if (!*s) goto done; } else if (s[0] == ':') return 0;
    for (;;) {
        uint32_t v = 0; int digits = 0;
        while ((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f') || (*s >= 'A' && *s <= 'F')) { v = v * 16 + (uint32_t)(*s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10); ++s; if (++digits > 4) return 0; }
        if (!digits || *n + (gap ? nh : 0) >= 8) return 0;
        dst[(*n)++] = (uint16_t)v;
        if (!*s) break;
        if (*s++ != ':') return 0;
        if (*s == ':') { if (gap) return 0; gap = 1; ++s; n = &nt; dst = tail; if (!*s) break; }
        else if (!*s) return 0;
    }
done:
    if (gap ? nh + nt > 7 : nh != 8) return 0;
    uint16_t all[8] = {0}; for (int i = 0; i < nh; ++i) all[i] = head[i]; for (int i = 0; i < nt; ++i) all[8 - nt + i] = tail[i];
    for (int i = 0; i < 8; ++i) { out[2 * i] = (uint8_t)(all[i] >> 8); out[2 * i + 1] = (uint8_t)all[i]; }
    return 1;
}
/* Print 16 bytes as 8 hexadecimal groups with the longest run of zero groups compressed ("fec0::2"). `out` needs 40 bytes. */
static inline void format_ipv6(const uint8_t ip[16], char out[40]) {
    int best = -1, blen = 0; for (int i = 0; i < 8;) { int j = i; while (j < 8 && !ip[2 * j] && !ip[2 * j + 1]) ++j; if (j - i > blen && j - i >= 2) { best = i; blen = j - i; } i = j > i ? j : i + 1; }
    int n = 0; static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 8; ++i) {
        if (i == best) { out[n++] = ':'; if (i == 0) out[n++] = ':'; i += blen - 1; continue; }
        uint16_t g = (uint16_t)((ip[2 * i] << 8) | ip[2 * i + 1]); int started = 0;
        for (int sh = 12; sh >= 0; sh -= 4) { int d = (g >> sh) & 15; if (d || started || sh == 0) { out[n++] = hx[d]; started = 1; } }
        if (i < 7) out[n++] = ':';
    }
    out[n] = 0;
}

#endif
