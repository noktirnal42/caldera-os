#include "libc.h"
/* sed [-n] SCRIPT [FILE...]: a small stream editor. SCRIPT is one command, optionally with an address:
 *   [ADDR]s/RE/REPL/[g]   substitute (REPL: & is the match, \& a literal &)    [ADDR]d   delete   [ADDR]p   print
 * ADDR is N, N,M, $ (last line) or /RE/. RE supports literals, ., *, ^, $, [set], [^set] and \ escapes. Lines up to 4095 bytes. */
static const char *match_here(const char *re, const char *text, const char *start, const char **end);
static const char *class_end(const char *re) { const char *p = re + 1; if (*p == '^') ++p; if (*p == ']') ++p; while (*p && *p != ']') ++p; return *p ? p + 1 : re + 1; }
static int class_has(const char *re, char c) {                      /* re points at '[' */
    const char *p = re + 1; int neg = 0, hit = 0;
    if (*p == '^') { neg = 1; ++p; }
    for (int first = 1; *p && (*p != ']' || first); ++p, first = 0) {
        if (p[1] == '-' && p[2] && p[2] != ']') { if (c >= *p && c <= p[2]) hit = 1; p += 2; }
        else if (*p == c) hit = 1;
    }
    return neg ? !hit : hit;
}
static int one(const char *re, char c, const char **next) {         /* does the single-char atom at re match c? */
    if (*re == '[') { const char *e = class_end(re); if (e == re + 1) { *next = re + 1; return c == '['; } *next = e; return class_has(re, c); }
    if (*re == '\\' && re[1]) { *next = re + 2; return c == re[1]; }
    *next = re + 1;
    return *re == '.' ? c != 0 : *re == c;
}
static const char *match_here(const char *re, const char *text, const char *start, const char **end) {
    (void)start;
    if (!*re) { *end = text; return text; }
    if (*re == '$' && !re[1]) { if (*text) return 0; *end = text; return text; }
    const char *next; int ok = 0;
    (void)one(re, 'x', &next);
    if (*next == '*') {                                                  /* greedy star: try the longest run first */
        const char *rest = next + 1; const char *t = text; int n = 0;
        while (*t && one(re, *t, &next)) { ++t; ++n; }
        for (; n >= 0; --n, --t) { const char *r = match_here(rest, t, start, end); if (r) return r; if (n == 0) break; }
        return 0;
    }
    if (*text) ok = one(re, *text, &next);
    return ok ? match_here(next, text + 1, start, end) : 0;
}
/* Find the leftmost match in line at or after `from`; returns its start, sets *mend. */
static const char *search(const char *re, const char *line, const char *from, const char **mend) {
    if (*re == '^') { if (from != line) return 0; return match_here(re + 1, line, line, mend) ? line : 0; }
    for (const char *t = from; ; ++t) { const char *r = match_here(re, t, line, mend); if (r) return t; if (!*t) return 0; }
}
static const char *script; static int quiet;
static char re[256], repl[256], addr_re[256]; static int cmd, global, has_addr, a1, a2, a_last, a_re;     /* a1/a2 line numbers; a2 == -1: just one line */
static int parse(void) {
    const char *p = script;
    if (*p == '/') { ++p; size_t n = 0; while (*p && *p != '/') { if (n + 1 >= sizeof addr_re) return -1; addr_re[n++] = *p++; } if (*p != '/') return -1; addr_re[n] = 0; ++p; has_addr = a_re = 1; }
    else if (*p == '$') { a_last = has_addr = 1; ++p; }
    else if (*p >= '0' && *p <= '9') { a1 = 0; while (*p >= '0' && *p <= '9') a1 = a1 * 10 + (*p++ - '0'); a2 = -1; has_addr = 1; if (*p == ',') { ++p; if (*p == '$') { a2 = 1 << 30; ++p; } else { a2 = 0; if (*p < '0' || *p > '9') return -1; while (*p >= '0' && *p <= '9') a2 = a2 * 10 + (*p++ - '0'); } } }
    if (*p == 'd' && !p[1]) { cmd = 'd'; return 0; }
    if (*p == 'p' && !p[1]) { cmd = 'p'; return 0; }
    if (*p == 's' && p[1] && p[1] != '\\' && p[1] != '\n') {
        char d = p[1]; p += 2; size_t n = 0;
        while (*p && *p != d) { if (*p == '\\' && p[1] == d) ++p; if (n + 1 >= sizeof re) return -1; re[n++] = *p++; } if (*p != d) return -1; re[n] = 0; ++p; n = 0;
        while (*p && *p != d) { if (*p == '\\' && p[1] == d) ++p; else if (*p == '\\' && p[1]) { if (n + 2 >= sizeof repl) return -1; repl[n++] = *p++; } if (n + 1 >= sizeof repl) return -1; repl[n++] = *p++; } if (*p != d) return -1; repl[n] = 0; ++p;
        if (*p == 'g') { global = 1; ++p; }
        if (*p) return -1;
        cmd = 's'; return 0;
    }
    return -1;
}
static int selected(int lineno, const char *line, int is_last) {
    if (!has_addr) return 1;
    if (a_last) return is_last;
    if (a_re) { const char *e; return search(addr_re, line, line, &e) != 0; }
    if (a2 == -1) return lineno == a1;
    return lineno >= a1 && lineno <= a2;
}
static int substitute(const char *line, char *out, size_t cap) {       /* returns 1 if anything was replaced */
    size_t o = 0; const char *p = line; int did = 0; const char *prev_end = 0;
    for (;;) {
        const char *e; const char *m = search(re, line, p, &e);
        if (!m || (did && !global)) break;
        if (e == m && m == prev_end) {                                   /* no empty match right after a match */
            if (!*m) break;
            if (o + 1 >= cap) break; out[o++] = *m; p = m + 1; prev_end = 0; continue;
        }
        size_t pre = (size_t)(m - p);
        if (o + pre >= cap) break; memcpy(out + o, p, pre); o += pre;
        for (const char *r = repl; *r; ++r) {
            if (*r == '&') { size_t ml = (size_t)(e - m); if (o + ml >= cap) return did; memcpy(out + o, m, ml); o += ml; }
            else { if (*r == '\\' && r[1]) { ++r; if (*r == 'n') { out[o++] = '\n'; continue; } } if (o + 1 >= cap) return did; out[o++] = *r; }
        }
        did = 1; prev_end = e;
        if (e == m) { if (!*m) { p = m; break; } if (o + 1 >= cap) break; out[o++] = *m; p = m + 1; } else p = e;
        if (!global) break;
    }
    size_t rest = strlen(p); if (o + rest >= cap) rest = cap - 1 - o;
    memcpy(out + o, p, rest); out[o + rest] = 0;
    return did;
}
static int sed_stream(int fd, int *lineno) {
    static char line[4096], out[8192], in[2048], pending[4096]; size_t ll = 0, pos = 0, n = 0; int eof = 0, have_pending = 0;
    for (;;) {
        /* read one line, remembering whether there is a next one so that $ works */
        char cur[4096]; int have = 0;
        if (have_pending) { memcpy(cur, pending, strlen(pending) + 1); have = 1; have_pending = 0; }
        else {
            int got = 0;
            while (!got) { if (pos == n) { int64_t r = sys_read(fd, in, sizeof in); if (r <= 0) { eof = 1; break; } n = (size_t)r; pos = 0; } char c = in[pos++]; if (c == '\n') got = 1; else if (ll < sizeof line - 1) line[ll++] = c; }
            if (got || ll) { line[ll] = 0; ll = 0; memcpy(cur, line, strlen(line) + 1); have = 1; }
        }
        if (!have) return 0;
        /* peek: is there another line? */
        int is_last = 0;
        { int got = 0; ll = 0;
          while (!got) { if (pos == n) { int64_t r = sys_read(fd, in, sizeof in); if (r <= 0) { eof = 1; break; } n = (size_t)r; pos = 0; } char c = in[pos++]; if (c == '\n') got = 1; else if (ll < sizeof line - 1) line[ll++] = c; }
          if (got || ll) { line[ll] = 0; ll = 0; memcpy(pending, line, strlen(line) + 1); have_pending = 1; } else is_last = 1; }
        ++*lineno;
        int sel = selected(*lineno, cur, is_last);
        const char *emit = cur;
        if (sel && cmd == 'd') { if (is_last) return 0; continue; }
        if (sel && cmd == 's' && substitute(cur, out, sizeof out)) emit = out;
        if (!quiet || (sel && cmd == 'p')) { printf("%s\n", emit); if (sel && cmd == 'p' && !quiet) printf("%s\n", emit); }
        if (is_last) return 0;
        (void)eof;
    }
}
int main(int argc, char **argv) {
    int i = 1;
    if (i < argc && !strcmp(argv[i], "-n")) { quiet = 1; ++i; }
    if (i >= argc) { eprintf("usage: sed [-n] SCRIPT [FILE...]\n"); return 2; }
    script = argv[i++];
    if (parse() != 0) { eprintf("sed: unsupported or malformed script: %s\n", script); return 2; }
    int lineno = 0;
    if (i >= argc) return sed_stream(0, &lineno);
    for (; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_RDONLY);
        if (fd < 0) { eprintf("sed: %s: cannot open (error %d)\n", argv[i], (int)fd); return 1; }
        sed_stream((int)fd, &lineno); sys_close(fd);
    }
    return 0;
}
