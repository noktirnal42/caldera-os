#include "libc.h"
/* httpd [-q] PORT [ROOT]: a small static-file web server. Serves GET requests for files and directory listings under ROOT (default /),
 * one connection at a time, each closed after its reply. Exits after 20 s with no connection. With -q a request for /quit stops it.
 * Refuses paths with "..", backslashes or control characters (400), non-GET methods (405) and missing files (404). No keep-alive,
 * ranges, caching headers or HTTPS. Exit: 0 normally, 1 on setup failure, 3 without the network right. */
static const char *type_of(const char *p) {
    size_t n = strlen(p), d = n; while (d && p[d - 1] != '.' && p[d - 1] != '/') --d;
    const char *e = d && p[d - 1] == '.' ? p + d : "";
    if (!strcmp(e, "HTM") || !strcmp(e, "htm") || !strcmp(e, "html") || !strcmp(e, "HTML")) return "text/html";
    if (!strcmp(e, "TXT") || !strcmp(e, "txt") || !strcmp(e, "SH") || !strcmp(e, "sh") || !strcmp(e, "C") || !strcmp(e, "c") || !strcmp(e, "MD") || !strcmp(e, "md")) return "text/plain";
    return "application/octet-stream";
}
static void reply(int fd, int code, const char *reason, const char *type, const void *body, size_t len) {
    char h[256];
    char tmp[24]; int t = 0; size_t v = len; char d[24]; int dn = 0;
    do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (dn) tmp[t++] = d[--dn];
    tmp[t] = 0;
    int k = 0;
    const char *parts[] = { "HTTP/1.1 ", code == 200 ? "200" : code == 400 ? "400" : code == 404 ? "404" : "405", " ", reason, "\r\nContent-Type: ", type, "\r\nContent-Length: ", tmp, "\r\nConnection: close\r\n\r\n" };
    for (unsigned i = 0; i < sizeof parts / sizeof parts[0]; ++i) { size_t l = strlen(parts[i]); if ((size_t)k + l >= sizeof h) return; memcpy(h + k, parts[i], l); k += (int)l; }
    if (write_all(fd, h, (size_t)k)) return;
    if (len) write_all(fd, body, len);
}
int main(int argc, char **argv) {
    int quit_ok = 0, i = 1;
    if (i < argc && !strcmp(argv[i], "-q")) { quit_ok = 1; ++i; }
    if (i >= argc) { eprintf("usage: httpd [-q] PORT [ROOT]\n"); return 2; }
    int64_t port = atoi(argv[i++]);
    const char *root = i < argc ? argv[i] : "/";
    if (port < 1 || port > 65535 || root[0] != '/') { eprintf("httpd: bad port or root\n"); return 2; }
    size_t rl = strlen(root); if (rl > 1 && root[rl - 1] == '/') --rl;
    if (rl > 60) { eprintf("httpd: root too long\n"); return 2; }
    int64_t ls = sys_socket(CALDERA_SOCK_TCP);
    if (ls == CALDERA_E_PERM) { eprintf("httpd: this program may not use the network\n"); return 3; }
    if (ls < 0 || sys_listen((int)ls, (uint64_t)port) < 0) { eprintf("httpd: cannot listen on port %d\n", (int)port); return 1; }
    sys_socktimeout((int)ls, 20000);
    printf("httpd: listening on port %d, serving %s\n", (int)port, root);
    static char req[4096], path[256], full[CALDERA_PATH_MAX], buf[1024];
    for (;;) {
        int64_t c = sys_accept((int)ls);
        if (c == CALDERA_E_TIMEDOUT) { printf("httpd: idle, stopping\n"); break; }
        if (c < 0) { eprintf("httpd: accept failed (error %d)\n", (int)c); break; }
        sys_socktimeout((int)c, 5000);
        size_t n = 0; int have_end = 0;
        while (n < sizeof req - 1 && !have_end) {
            int64_t r = sys_read((int)c, req + n, sizeof req - 1 - n);
            if (r <= 0) break;
            n += (size_t)r;
            for (size_t k = 3; k < n && !have_end; ++k) if (req[k - 3] == '\r' && req[k - 2] == '\n' && req[k - 1] == '\r' && req[k] == '\n') have_end = 1;
        }
        req[n] = 0;
        int quit = 0;
        if (!have_end) { reply((int)c, 400, "Bad Request", "text/plain", "bad request\n", 12); printf("httpd: incomplete request -> 400\n"); sys_close((int)c); continue; }
        if (strncmp(req, "GET ", 4)) { reply((int)c, 405, "Method Not Allowed", "text/plain", "only GET\n", 9); printf("httpd: method not allowed -> 405\n"); sys_close((int)c); continue; }
        size_t pl = 0; const char *u = req + 4;
        while (u[pl] && u[pl] != ' ' && u[pl] != '?' && u[pl] != '\r' && pl < sizeof path - 1) { path[pl] = u[pl]; ++pl; }
        path[pl] = 0;
        int bad = path[0] != '/' || (u[pl] && u[pl] != ' ' && u[pl] != '?');
        for (size_t k = 0; k < pl && !bad; ++k) { if ((unsigned char)path[k] < 0x20 || path[k] == 0x7F || path[k] == '\\') bad = 1; if (path[k] == '.' && path[k + 1] == '.' && (k == 0 || path[k - 1] == '/') && (path[k + 2] == '/' || path[k + 2] == 0)) bad = 1; }
        if (bad || rl + pl + 1 >= sizeof full) { reply((int)c, 400, "Bad Request", "text/plain", "bad path\n", 9); printf("httpd: bad path -> 400\n"); sys_close((int)c); continue; }
        if (quit_ok && !strcmp(path, "/quit")) { reply((int)c, 200, "OK", "text/plain", "bye\n", 4); printf("httpd: quit requested\n"); sys_close((int)c); break; }
        memcpy(full, root, rl); memcpy(full + rl, path, pl + 1);
        if (full[0] == 0) { full[0] = '/'; full[1] = 0; }
        caldera_user_stat st;
        if (sys_stat(full, &st) < 0) { reply((int)c, 404, "Not Found", "text/plain", "not found\n", 10); printf("httpd: GET %s -> 404\n", path); sys_close((int)c); continue; }
        if (st.is_dir) {                                              /* a plain listing, built in memory (first 3 KB) */
            static char list[3072]; size_t ln = 0;
            int64_t d = sys_open(full, CALDERA_O_RDONLY); caldera_user_dirent e;
            while (d >= 0 && sys_readdir(d, &e) == 1) { size_t nl = strlen(e.name); if (ln + nl + 3 >= sizeof list) break; memcpy(list + ln, e.name, nl); ln += nl; if (e.is_dir) list[ln++] = '/'; list[ln++] = '\n'; }
            if (d >= 0) sys_close(d);
            reply((int)c, 200, "OK", "text/plain", list, ln);
            printf("httpd: GET %s -> 200 (listing, %d bytes)\n", path, (int)ln);
            sys_close((int)c); continue;
        }
        int64_t f = sys_open(full, CALDERA_O_RDONLY);
        if (f < 0) { reply((int)c, 404, "Not Found", "text/plain", "not found\n", 10); sys_close((int)c); continue; }
        char head[256]; size_t hk = 0;
        { char num[24]; int nd = 0; char dd[24]; uint64_t v = st.size; do { dd[nd++] = (char)('0' + v % 10); v /= 10; } while (v); int q = 0; while (nd) num[q++] = dd[--nd]; num[q] = 0;
          const char *parts[] = { "HTTP/1.1 200 OK\r\nContent-Type: ", type_of(full), "\r\nContent-Length: ", num, "\r\nConnection: close\r\n\r\n" };
          for (unsigned k = 0; k < 5; ++k) { size_t l = strlen(parts[k]); memcpy(head + hk, parts[k], l); hk += l; } }
        uint64_t sent = 0; int ok = write_all((int)c, head, hk) == 0;
        while (ok) { int64_t r = sys_read((int)f, buf, sizeof buf); if (r <= 0) break; if (write_all((int)c, buf, (size_t)r)) ok = 0; else sent += (uint64_t)r; }
        sys_close((int)f);
        printf("httpd: GET %s -> 200 (%d bytes%s)\n", path, (int)sent, ok && sent == st.size ? "" : ", INCOMPLETE");
        sys_close((int)c);
        (void)quit;
    }
    sys_close((int)ls);
    return 0;
}
