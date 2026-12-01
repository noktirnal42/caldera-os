#include "netutil.h"
#include "tls.h"
/* fetch [-i] [-o FILE] [-R IP] http(s)://HOST[:PORT]/PATH : an HTTP/1.1 GET. https uses TLS 1.3 (kernel/tls.c): the server certificate must chain to a root in /ETC/TRUST.BIN and match HOST;
 * dates are checked against /ETC/TIME (decimal seconds since 1970) and NOT checked, with a warning, when that file is absent (Caldera has no clock yet). -R IP connects to IP instead of resolving HOST (like curl --resolve). The body goes to standard output (or FILE); -i also prints the status line
 * to standard error. HOST is a dotted address or a name (looked up through QEMU's resolver). Understands Content-Length-less replies read to
 * the end of the connection and chunked bodies; no redirects, no compression. Exit: 0 for a 2xx status, 1 for any
 * other status or a failure, 2 usage, 3 no network permission. */
static int out_fd = 1;
/* ---- transport: a plain socket, or TLS 1.3 over it ---- */
static int use_tls, sock_fd, tls_closed_clean;
static tls_t T; static uint8_t io_buf[2048]; static size_t io_have, io_pos;
static uint8_t trust_data[262144];
static int tls_flush(void) { for (;;) { size_t n; const uint8_t *o = caldera_tls_out(&T, &n); if (!n) return 0; int64_t w = sys_write(sock_fd, o, n); if (w <= 0) return -1; caldera_tls_out_consume(&T, (size_t)w); } }
static int tls_error(int rc) {
    eprintf("fetch: TLS: %s", caldera_tls_error(rc));
    if (rc == TLS_E_CERT) eprintf(": %s", caldera_x509_error(caldera_tls_cert_error(&T)));
    if (rc == TLS_E_ALERT) eprintf(" (alert %d)", caldera_tls_alert(&T));
    eprintf("\n");
    return -1;
}
/* Run the TLS handshake on sock_fd. Returns 0 or -1 (message printed). */
static int tls_connect(const char *host) {
    int64_t tn = tio_read_file_simple("/ETC/TRUST.BIN", trust_data, sizeof trust_data);
    if (tn <= 0) { eprintf("fetch: no trust store (/ETC/TRUST.BIN): cannot verify any server, so https is refused\n"); return -1; }
    static caldera_trust_anchors ta; ta.data = trust_data; ta.len = (size_t)tn;
    int64_t now = 0;
    { caldera_clock_info ci; if (sys_clock_get(&ci) == 0 && ci.source) now = (int64_t)ci.seconds; }                       /* the kernel's wall clock (RTC or NTP) */
    if (!now) { char tb[24]; int64_t n = tio_read_file_simple("/ETC/TIME", tb, sizeof tb - 1); if (n > 0) { tb[n] = 0; now = atoi(tb); } }   /* else a manual /ETC/TIME */
    if (!now) eprintf("fetch: warning: the clock is not set (no RTC, no NTP, no /ETC/TIME), so certificate dates are NOT checked\n");
    static uint8_t rnd[96]; size_t have = 0;
    while (have < sizeof rnd) { int64_t r = sys_getrandom(rnd + have, sizeof rnd - have > 256 ? 256 : sizeof rnd - have, 0); if (r == CALDERA_E_NORANDOM) { eprintf("fetch: the kernel has no hardware random source: refusing to start TLS\n"); return -1; } if (r <= 0) return -1; have += (size_t)r; }
    caldera_tls_init(&T, rnd, host, &ta, now);
    for (size_t i = 0; i < sizeof rnd; ++i) rnd[i] = 0;
    int rc = caldera_tls_start(&T); if (rc) return tls_error(rc);
    while (!caldera_tls_is_connected(&T)) {
        if (tls_flush()) { eprintf("fetch: TLS: connection lost during the handshake\n"); return -1; }
        if (io_pos == io_have) { int64_t r = sys_read(sock_fd, io_buf, sizeof io_buf); if (r <= 0) { eprintf("fetch: TLS: the server closed the connection during the handshake\n"); return -1; } io_have = (size_t)r; io_pos = 0; }
        size_t used = 0; rc = caldera_tls_input(&T, io_buf + io_pos, io_have - io_pos, &used); io_pos += used;
        if (rc != TLS_OK && rc != TLS_E_BUSY) return tls_error(rc);
    }
    if (tls_flush()) return -1;
    return 0;
}
static int64_t conn_read(void *b, size_t cap) {
    if (!use_tls) return sys_read(sock_fd, b, cap);
    for (;;) {
        size_t n = caldera_tls_read(&T, b, cap); if (n) return (int64_t)n;
        if (tls_closed_clean) return 0;
        if (tls_flush()) return -1;
        if (io_pos == io_have) { int64_t r = sys_read(sock_fd, io_buf, sizeof io_buf); if (r <= 0) return r < 0 ? r : 0; io_have = (size_t)r; io_pos = 0; }
        size_t used = 0; int rc = caldera_tls_input(&T, io_buf + io_pos, io_have - io_pos, &used); io_pos += used;
        if (rc == TLS_E_CLOSED) { tls_closed_clean = 1; continue; }
        if (rc != TLS_OK && rc != TLS_E_BUSY) { tls_error(rc); return -1; }
    }
}
static int conn_write(const void *d, size_t n) {
    if (!use_tls) return write_all(sock_fd, d, n);
    const uint8_t *p = d;
    while (n) { size_t k = n > TLS_APP_MAX ? TLS_APP_MAX : n; if (caldera_tls_write(&T, p, k) || tls_flush()) return -1; p += k; n -= k; }
    return 0;
}
static int emit(const char *p, size_t n) { if (!n) return 0; int r = write_all(out_fd, p, n); if (r) eprintf("fetch: cannot write the output (error %d)\n", r); return r; }
static uint32_t resolve_override;
static char locbuf[2048];
int main(int argc, char **argv) {
    int show = 0, i = 1; const char *ofile = 0; int64_t timeout_s = 0;
    for (; i < argc && argv[i][0] == '-'; ++i) { if (!strcmp(argv[i], "-i")) show = 1; else if (!strcmp(argv[i], "-o") && i + 1 < argc) ofile = argv[++i]; else if (!strcmp(argv[i], "-R") && i + 1 < argc) { resolve_override = parse_ipv4(argv[++i]); if (!resolve_override) { eprintf("fetch: -R needs a dotted IPv4 address\n"); return 2; } } else if (!strcmp(argv[i], "-T") && i + 1 < argc) { timeout_s = atoi(argv[++i]); if (timeout_s < 1 || timeout_s > 600) { eprintf("fetch: -T takes 1 to 600 seconds\n"); return 2; } } else { eprintf("usage: fetch [-i] [-T SECONDS] [-o FILE] [-R IP] http(s)://HOST[:PORT]/PATH\n"); return 2; } }
    if (i + 1 != argc) { eprintf("usage: fetch [-i] [-T SECONDS] [-o FILE] http://HOST[:PORT]/PATH\n"); return 2; }
    const char *url = argv[i];
again:
    use_tls = 0; tls_closed_clean = 0; io_have = io_pos = 0;
    if (!strncmp(url, "https://", 8)) { use_tls = 1; url += 8; }
    else if (!strncmp(url, "http://", 7)) url += 7;
    else { eprintf("fetch: only http:// and https:// URLs are supported\n"); return 2; }
    static char host[96]; size_t hl = 0; int64_t port = use_tls ? 443 : 80;
    int literal6 = 0; uint8_t addr6[16];
    if (url[0] == '[') {                                                                       /* http://[fec0::2]:8080/path: an IPv6 address */
        size_t k = 1; while (url[k] && url[k] != ']') { if (k >= sizeof host - 3) { eprintf("fetch: host name too long\n"); return 2; } host[k - 1] = url[k]; ++k; }
        if (url[k] != ']') { eprintf("fetch: bad URL\n"); return 2; }
        host[k - 1] = 0; if (!parse_ipv6(host, addr6)) { eprintf("fetch: bad IPv6 address\n"); return 2; }
        if (use_tls) { eprintf("fetch: https to an IPv6 address is not supported (certificates are checked by name)\n"); return 2; }
        literal6 = 1; hl = k + 1;
    } else {
        while (url[hl] && url[hl] != '/' && url[hl] != ':') { if (hl >= sizeof host - 1) { eprintf("fetch: host name too long\n"); return 2; } host[hl] = url[hl]; ++hl; }
        host[hl] = 0;
    }
    const char *p = url + hl;
    if (*p == ':') { ++p; port = atoi(p); while (*p >= '0' && *p <= '9') ++p; if (port < 1 || port > 65535) { eprintf("fetch: bad port\n"); return 2; } }
    const char *path = *p ? p : "/";
    if (!host[0] || *path != '/') { eprintf("fetch: bad URL\n"); return 2; }
    if (strlen(path) > 2000) { eprintf("fetch: path too long\n"); return 2; }
    for (const char *c = path; *c; ++c) if ((unsigned char)*c <= ' ' || *c == 0x7F) { eprintf("fetch: the path may not contain spaces or control characters\n"); return 2; }
    uint32_t ip = literal6 ? 1 : resolve_override ? resolve_override : parse_ipv4(host); int use6 = literal6;
    if (!ip) {
        int r = resolve_name(host, 0x0A000203u, &ip);
        if (r == 3) { eprintf("fetch: this program may not use the network\n"); return 3; }
        if (r) { int r6 = resolve_aaaa(host, 0x0A000203u, 0, addr6); if (r6 == 0) use6 = 1; else { eprintf("fetch: cannot resolve %s\n", host); return 1; } }       /* no A record: try the AAAA one */
    }
    if (ofile && out_fd == 1) { int64_t f = sys_open(ofile, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f < 0) { eprintf("fetch: cannot create %s\n", ofile); return 1; } out_fd = (int)f; }
    int64_t fd = sys_socket(CALDERA_SOCK_TCP);
    if (fd == CALDERA_E_PERM) { eprintf("fetch: this program may not use the network\n"); return 3; }
    if (fd >= 0 && timeout_s) sys_socktimeout((int)fd, (uint64_t)timeout_s * 1000);
    caldera_sockaddr6 to6; memcpy(to6.ip, addr6, 16); to6.port = (uint32_t)port;
    if (fd < 0 || (use6 ? sys_connect6((int)fd, &to6) : sys_connect((int)fd, ip, (uint64_t)port)) < 0) { eprintf("fetch: cannot connect to %s\n", host); return 1; }
    static char req[2300];
    int redirect = 0;
    int rl = 0;
    { static const char a[] = "GET "; memcpy(req, a, 4); rl = 4; }
    size_t pl = strlen(path); memcpy(req + rl, path, pl); rl += (int)pl;
    { static const char b[] = " HTTP/1.1\r\nHost: "; memcpy(req + rl, b, sizeof b - 1); rl += (int)sizeof b - 1; }
    if (literal6) { size_t hn = strlen(host); req[rl++] = '['; memcpy(req + rl, host, hn); rl += (int)hn; req[rl++] = ']'; } else { memcpy(req + rl, host, hl); rl += (int)hl; }
    { static const char c[] = "\r\nUser-Agent: caldera-fetch\r\nAccept: */*\r\nConnection: close\r\n\r\n"; memcpy(req + rl, c, sizeof c - 1); rl += (int)sizeof c - 1; }
    sock_fd = (int)fd;
    if (use_tls && tls_connect(host)) return 1;
    if (conn_write(req, (size_t)rl)) { eprintf("fetch: send failed\n"); return 1; }

    /* A streaming parser: header bytes are collected until the blank line, then the body is passed on (decoding chunks if asked). */
    static char hdr[24576]; size_t hn = 0; int in_body = 0, chunked = 0, status = 0;
    int64_t content_length = -1, body_seen = 0;
    enum { C_SIZE, C_EXT, C_SIZE_LF, C_DATA, C_DATA_CR, C_DATA_LF, C_TRAILER, C_DONE } cs = C_SIZE;
    uint64_t csize = 0; int have_digit = 0;
    static char buf[1024];
    int64_t n;
    while ((n = conn_read(buf, sizeof buf)) > 0) {
        size_t k = 0;
        if (!in_body) {
            while (k < (size_t)n && !in_body) {
                if (hn >= sizeof hdr - 1) { eprintf("fetch: headers too large\n"); return 1; }
                hdr[hn++] = buf[k++];
                if (hn >= 4 && !memcmp(hdr + hn - 4, "\r\n\r\n", 4)) in_body = 1;
            }
            if (in_body) {
                hdr[hn] = 0;
                if (strncmp(hdr, "HTTP/1.", 7) || hn < 12) { eprintf("fetch: not an HTTP reply\n"); return 1; }
                status = (int)atoi(hdr + 9);
                if (show) { size_t e = 0; while (hdr[e] && hdr[e] != '\r') ++e; write_all(2, hdr, e); write_all(2, "\n", 1); }
                for (size_t h = 0; h < hn; ++h) {                       /* header names are case-insensitive */
                    if (h && hdr[h - 1] != '\n') continue;
                    const char *l = hdr + h;
                    #define LOW(c) ((c) >= 'A' && (c) <= 'Z' ? (c) + 32 : (c))
                    static const char te[] = "transfer-encoding:", cl[] = "content-length:", lo[] = "location:";
                    { int is_lo = 1; for (size_t t = 0; t < sizeof lo - 1; ++t) if (LOW(l[t]) != lo[t]) { is_lo = 0; break; }
                      if (is_lo) { const char *v = l + sizeof lo - 1; while (*v == ' ') ++v; size_t k = 0; while (v[k] && v[k] != '\r' && k < sizeof locbuf - 1) { locbuf[k] = v[k]; ++k; } locbuf[k] = 0; } }
                    int is_te = 1, is_cl = 1;
                    for (size_t t = 0; t < sizeof te - 1; ++t) if (LOW(l[t]) != te[t]) { is_te = 0; break; }
                    for (size_t t = 0; t < sizeof cl - 1; ++t) if (LOW(l[t]) != cl[t]) { is_cl = 0; break; }
                    if (is_te) { for (const char *v = l + sizeof te - 1; *v && *v != '\r'; ++v) if ((LOW(v[0]) == 'c') && !strncmp(v, "chunked", 7)) chunked = 1; }
                    if (is_cl) content_length = atoi(l + sizeof cl);
                    #undef LOW
                }
                if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && locbuf[0]) { redirect = 1; break; }
                if (status == 204 || status == 304 || (status >= 100 && status < 200)) content_length = 0;
            }
        }
        if (in_body) {
            if (!chunked) { if (emit(buf + k, (size_t)n - k)) return 1; body_seen += n - (int64_t)k; }
            else for (; k < (size_t)n && cs != C_DONE; ++k) {
                char c = buf[k];
                switch (cs) {
                case C_SIZE:
                    if (c >= '0' && c <= '9') { csize = csize * 16 + (uint64_t)(c - '0'); have_digit = 1; }
                    else if (c >= 'a' && c <= 'f') { csize = csize * 16 + (uint64_t)(c - 'a' + 10); have_digit = 1; }
                    else if (c >= 'A' && c <= 'F') { csize = csize * 16 + (uint64_t)(c - 'A' + 10); have_digit = 1; }
                    else if (c == ';' && have_digit) cs = C_EXT;
                    else if (c == '\r' && have_digit) cs = C_SIZE_LF;
                    else { eprintf("fetch: bad chunk header\n"); return 1; }
                    if (csize > 0x7FFFFFFF) { eprintf("fetch: chunk too large\n"); return 1; }
                    break;
                case C_EXT: if (c == '\r') cs = C_SIZE_LF; break;
                case C_SIZE_LF: if (c != '\n') { eprintf("fetch: bad chunk header\n"); return 1; } cs = csize ? C_DATA : C_TRAILER; hn = 0; break;
                case C_DATA: {
                    size_t take = (size_t)n - k; if (take > csize) take = (size_t)csize;
                    if (emit(buf + k, take)) return 1;
                    csize -= take; k += take - 1; body_seen += (int64_t)take;
                    if (!csize) cs = C_DATA_CR;
                    break;
                }
                case C_DATA_CR: if (c != '\r') { eprintf("fetch: bad chunk framing\n"); return 1; } cs = C_DATA_LF; break;
                case C_DATA_LF: if (c != '\n') { eprintf("fetch: bad chunk framing\n"); return 1; } cs = C_SIZE; csize = 0; have_digit = 0; break;
                case C_TRAILER:                                   /* trailer lines until an empty line */
                    if (c == '\n') { if (hn == 0 || (hn == 1 && hdr[0] == '\r')) cs = C_DONE; hn = 0; } else if (hn < sizeof hdr) hdr[hn++] = c;
                    break;
                case C_DONE: break;
                }
            }
            if (chunked && cs == C_DONE) break;
            if (!chunked && content_length >= 0 && body_seen >= content_length) break;
        }
    }
    sys_close((int)fd);
    if (redirect) {
        static char next[2048]; static int hops;
        if (++hops > 5) { eprintf("fetch: too many redirects\n"); return 1; }
        if (strncmp(locbuf, "https://", 8) && !(strncmp(locbuf, "http://", 7) == 0 && !use_tls)) { eprintf("fetch: refusing a redirect to %s (only https from https, http or https from http)\n", locbuf); return 1; }
        size_t ln = strlen(locbuf); memcpy(next, locbuf, ln + 1); url = next; locbuf[0] = 0; resolve_override = 0;     /* another host: resolve it normally */
        if (show) eprintf("fetch: redirected to %s\n", url);
        goto again;
    }
    if (use_tls && !tls_closed_clean && !chunked && content_length < 0) { eprintf("fetch: TLS: the connection ended without close_notify, so the body may be truncated\n"); return 1; }
    if (!in_body) { eprintf("fetch: connection closed before the headers ended\n"); return 1; }
    if (chunked && cs != C_DONE) { eprintf("fetch: the chunked body was cut short\n"); return 1; }
    if (!chunked && content_length >= 0 && body_seen < content_length) { eprintf("fetch: the body was cut short (%d of %d bytes)\n", (int)body_seen, (int)content_length); return 1; }
    if (out_fd != 1) sys_close(out_fd);
    if (status < 200 || status >= 300) { char first[48]; size_t k = 0; for (; k < sizeof first - 1 && hdr[k] && hdr[k] != '\r'; ++k) first[k] = hdr[k]; first[k] = 0; eprintf("fetch: the server answered %d [%s] (hn=%d)\n", status, first, (int)hn); }
    return status >= 200 && status < 300 ? 0 : 1;
}
