#include "netutil.h"
/* fetch [-i] [-o FILE] http://HOST[:PORT]/PATH : an HTTP/1.1 GET. The body goes to standard output (or FILE); -i also prints the status line
 * to standard error. HOST is a dotted address or a name (looked up through QEMU's resolver). Understands Content-Length-less replies read to
 * the end of the connection and chunked bodies; no redirects, no TLS (https is refused), no compression. Exit: 0 for a 2xx status, 1 for any
 * other status or a failure, 2 usage, 3 no network permission. */
static int out_fd = 1;
static int emit(const char *p, size_t n) { return n ? write_all(out_fd, p, n) : 0; }
int main(int argc, char **argv) {
    int show = 0, i = 1; const char *ofile = 0; int64_t timeout_s = 0;
    for (; i < argc && argv[i][0] == '-'; ++i) { if (!strcmp(argv[i], "-i")) show = 1; else if (!strcmp(argv[i], "-o") && i + 1 < argc) ofile = argv[++i]; else if (!strcmp(argv[i], "-T") && i + 1 < argc) { timeout_s = atoi(argv[++i]); if (timeout_s < 1 || timeout_s > 600) { eprintf("fetch: -T takes 1 to 600 seconds\n"); return 2; } } else { eprintf("usage: fetch [-i] [-T SECONDS] [-o FILE] http://HOST[:PORT]/PATH\n"); return 2; } }
    if (i + 1 != argc) { eprintf("usage: fetch [-i] [-T SECONDS] [-o FILE] http://HOST[:PORT]/PATH\n"); return 2; }
    const char *url = argv[i];
    if (!strncmp(url, "https://", 8)) { eprintf("fetch: https needs TLS, which Caldera does not have yet\n"); return 2; }
    if (strncmp(url, "http://", 7)) { eprintf("fetch: only http:// URLs are supported\n"); return 2; }
    url += 7;
    char host[96]; size_t hl = 0; int64_t port = 80;
    while (url[hl] && url[hl] != '/' && url[hl] != ':') { if (hl >= sizeof host - 1) { eprintf("fetch: host name too long\n"); return 2; } host[hl] = url[hl]; ++hl; }
    host[hl] = 0;
    const char *p = url + hl;
    if (*p == ':') { ++p; port = atoi(p); while (*p >= '0' && *p <= '9') ++p; if (port < 1 || port > 65535) { eprintf("fetch: bad port\n"); return 2; } }
    const char *path = *p ? p : "/";
    if (!host[0] || *path != '/') { eprintf("fetch: bad URL\n"); return 2; }
    if (strlen(path) > 500) { eprintf("fetch: path too long\n"); return 2; }
    for (const char *c = path; *c; ++c) if ((unsigned char)*c <= ' ' || *c == 0x7F) { eprintf("fetch: the path may not contain spaces or control characters\n"); return 2; }
    uint32_t ip = parse_ipv4(host);
    if (!ip) {
        int r = resolve_name(host, 0x0A000203u, &ip);
        if (r == 3) { eprintf("fetch: this program may not use the network\n"); return 3; }
        if (r) { eprintf("fetch: cannot resolve %s\n", host); return 1; }
    }
    if (ofile) { int64_t f = sys_open(ofile, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f < 0) { eprintf("fetch: cannot create %s\n", ofile); return 1; } out_fd = (int)f; }
    int64_t fd = sys_socket(CALDERA_SOCK_TCP);
    if (fd == CALDERA_E_PERM) { eprintf("fetch: this program may not use the network\n"); return 3; }
    if (fd >= 0 && timeout_s) sys_socktimeout((int)fd, (uint64_t)timeout_s * 1000);
    if (fd < 0 || sys_connect((int)fd, ip, (uint64_t)port) < 0) { eprintf("fetch: cannot connect to %s\n", host); return 1; }
    char req[800];
    int rl = 0;
    { static const char a[] = "GET "; memcpy(req, a, 4); rl = 4; }
    size_t pl = strlen(path); memcpy(req + rl, path, pl); rl += (int)pl;
    { static const char b[] = " HTTP/1.1\r\nHost: "; memcpy(req + rl, b, sizeof b - 1); rl += (int)sizeof b - 1; }
    memcpy(req + rl, host, hl); rl += (int)hl;
    { static const char c[] = "\r\nUser-Agent: caldera-fetch\r\nAccept: */*\r\nConnection: close\r\n\r\n"; memcpy(req + rl, c, sizeof c - 1); rl += (int)sizeof c - 1; }
    if (write_all((int)fd, req, (size_t)rl)) { eprintf("fetch: send failed\n"); return 1; }

    /* A streaming parser: header bytes are collected until the blank line, then the body is passed on (decoding chunks if asked). */
    static char hdr[4096]; size_t hn = 0; int in_body = 0, chunked = 0, status = 0;
    int64_t content_length = -1, body_seen = 0;
    enum { C_SIZE, C_EXT, C_SIZE_LF, C_DATA, C_DATA_CR, C_DATA_LF, C_TRAILER, C_DONE } cs = C_SIZE;
    uint64_t csize = 0; int have_digit = 0;
    static char buf[1024];
    int64_t n;
    while ((n = sys_read((int)fd, buf, sizeof buf)) > 0) {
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
                    static const char te[] = "transfer-encoding:", cl[] = "content-length:";
                    int is_te = 1, is_cl = 1;
                    for (size_t t = 0; t < sizeof te - 1; ++t) if (LOW(l[t]) != te[t]) { is_te = 0; break; }
                    for (size_t t = 0; t < sizeof cl - 1; ++t) if (LOW(l[t]) != cl[t]) { is_cl = 0; break; }
                    if (is_te) { for (const char *v = l + sizeof te - 1; *v && *v != '\r'; ++v) if ((LOW(v[0]) == 'c') && !strncmp(v, "chunked", 7)) chunked = 1; }
                    if (is_cl) content_length = atoi(l + sizeof cl);
                    #undef LOW
                }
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
    if (!in_body) { eprintf("fetch: connection closed before the headers ended\n"); return 1; }
    if (chunked && cs != C_DONE) { eprintf("fetch: the chunked body was cut short\n"); return 1; }
    if (!chunked && content_length >= 0 && body_seen < content_length) { eprintf("fetch: the body was cut short (%d of %d bytes)\n", (int)body_seen, (int)content_length); return 1; }
    if (out_fd != 1) sys_close(out_fd);
    return status >= 200 && status < 300 ? 0 : 1;
}
