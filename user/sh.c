#include "libc.h"
/* sh: the Caldera shell. Reads commands from a script file (sh FILE [ARGS...]) or from standard input (sh [-i]).
 *   words, 'single' and "double" quotes, backslash escapes, # comments
 *   $NAME ${NAME} $? $# $0..$9 expansion, NAME=value assignment (shell variables only: children get no environment)
 *   pipelines  a | b | c        lists  a ; b   a && b   a || b
 *   redirection  < file   > file   >> file   2> file   2>&1
 *   builtins  cd  exit  true  false  :  help  test/[  let  break  continue   other commands are programs: NAME runs /BIN/NAME.ELF, a path runs that file
 *   control flow  if/then/elif/else/fi   while/do/done   for NAME in WORDS; do ... done   (newlines or ';' between parts, nesting allowed)
 *   let NAME=EXPR does integer arithmetic (+ - * / %, no parentheses); variables are expanded when each command runs, so loops see updates.
 * Not supported (yet): background jobs (&), functions, globbing, command substitution, here-documents, case. */
#define MAX_TOKENS 96
#define POOL_BYTES 4096
#define MAX_ARGS 31
#define MAX_VARS 32
typedef enum { T_WORD, T_PIPE, T_SEMI, T_AND, T_OR, T_LT, T_GT, T_GTGT, T_ERRGT, T_ERRDUP } tok_t;
typedef struct { tok_t type; char *text; int glob; } token;

static char pool[POOL_BYTES]; static size_t pool_used;
static token toks[MAX_TOKENS]; static int ntok;
static struct { char name[24]; char value[160]; int used; } vars[MAX_VARS];
static int last_status, exit_requested, exit_code, interactive;

static void fmt_int(char *out, int64_t v) { int n = 0; char d[24]; uint64_t u = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v; do { d[n++] = (char)('0' + u % 10); u /= 10; } while (u); int k = 0; if (v < 0) out[k++] = '-'; while (n) out[k++] = d[--n]; out[k] = 0; }

static const char *var_get(const char *name, size_t len) {
    static char num[24];
    if (len == 1 && name[0] == '?') { fmt_int(num, last_status); return num; }
    for (int i = 0; i < MAX_VARS; ++i) if (vars[i].used && strlen(vars[i].name) == len && !memcmp(vars[i].name, name, len)) return vars[i].value;
    return "";
}
static int var_set(const char *name, const char *value) {
    int free_slot = -1;
    for (int i = 0; i < MAX_VARS; ++i) {
        if (vars[i].used && !strcmp(vars[i].name, name)) { size_t n = strlen(value); if (n >= sizeof vars[i].value) return -1; memcpy(vars[i].value, value, n + 1); return 0; }
        if (!vars[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0 || strlen(name) >= sizeof vars[0].name || strlen(value) >= sizeof vars[0].value) return -1;
    vars[free_slot].used = 1;
    memcpy(vars[free_slot].name, name, strlen(name) + 1); memcpy(vars[free_slot].value, value, strlen(value) + 1);
    return 0;
}

static int is_name_char(char c, int first) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (!first && c >= '0' && c <= '9'); }

static int pool_put(char c) { if (pool_used >= POOL_BYTES) return -1; pool[pool_used++] = c; return 0; }

/* Append the expansion of the variable reference at s (just after the '$'); returns characters consumed, or -1 on overflow. */
static int expand(const char *s) {
    const char *name = s; size_t len = 0; int consumed;
    if (*s == '{') { ++s; name = s; while (s[len] && s[len] != '}') ++len; if (s[len] != '}') return -1; consumed = (int)len + 2; }
    else if (*s == '?' || *s == '#' || (*s >= '0' && *s <= '9')) { len = 1; consumed = 1; }
    else if (is_name_char(*s, 1)) { while (is_name_char(s[len], 0)) ++len; consumed = (int)len; }
    else { return pool_put('$') ? -1 : 0; }                       /* a lone $ is an ordinary character */
    const char *v = var_get(name, len);
    for (; *v; ++v) if (pool_put(*v)) return -1;
    return consumed;
}

/* Split a line into tokens. Returns 0, or -1 after printing why not. */
static int lex(const char *line) {
    pool_used = 0; ntok = 0;
    size_t i = 0;
    while (line[i]) {
        char c = line[i];
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '#') break;
        if (ntok >= MAX_TOKENS - 1) { eprintf("sh: line too complex\n"); return -1; }
        token *t = &toks[ntok];
        t->text = 0; t->glob = 0;
        if (c == '|') { if (line[i + 1] == '|') { t->type = T_OR; i += 2; } else { t->type = T_PIPE; ++i; } ++ntok; continue; }
        if (c == '&') { if (line[i + 1] == '&') { t->type = T_AND; i += 2; ++ntok; continue; } eprintf("sh: background jobs (&) are not supported\n"); return -1; }
        if (c == ';') { t->type = T_SEMI; ++i; ++ntok; continue; }
        if (c == '<') { t->type = T_LT; ++i; ++ntok; continue; }
        if (c == '>') { if (line[i + 1] == '>') { t->type = T_GTGT; i += 2; } else { t->type = T_GT; ++i; } ++ntok; continue; }
        if (c == '2' && line[i + 1] == '>') {
            if (line[i + 2] == '&' && line[i + 3] == '1') { t->type = T_ERRDUP; i += 4; } else { t->type = T_ERRGT; i += 2; }
            ++ntok; continue;
        }
        /* a word */
        size_t start = pool_used; int quoted = 0, hasglob = 0;
        while (line[i] && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '|' && line[i] != '&' && line[i] != ';' && line[i] != '<' && line[i] != '>') {
            char d = line[i];
            if (d == '\'') { quoted = 1; ++i; while (line[i] && line[i] != '\'') { if (pool_put(line[i++])) goto overflow; } if (!line[i]) { eprintf("sh: unterminated quote\n"); return -1; } ++i; }
            else if (d == '"') {
                quoted = 1; ++i;
                while (line[i] && line[i] != '"') {
                    if (line[i] == '\\' && (line[i + 1] == '"' || line[i + 1] == '\\' || line[i + 1] == '$')) { if (pool_put(line[i + 1])) goto overflow; i += 2; }
                    else if (line[i] == '$') { int k = expand(line + i + 1); if (k < 0) goto overflow; i += 1 + (size_t)k; }
                    else if (pool_put(line[i++])) goto overflow;
                }
                if (!line[i]) { eprintf("sh: unterminated quote\n"); return -1; }
                ++i;
            }
            else if (d == '\\' && line[i + 1]) { quoted = 1; if (pool_put(line[i + 1])) goto overflow; i += 2; }
            else if (d == '$') { int k = expand(line + i + 1); if (k < 0) goto overflow; i += 1 + (size_t)k; }
            else { if (d == '*' || d == '?') hasglob = 1; if (pool_put(d)) goto overflow; ++i; }
        }
        if (pool_used == start && !quoted) continue;                    /* an unquoted expansion that came out empty disappears */
        if (pool_put(0)) goto overflow;
        t->type = T_WORD; t->text = pool + start; t->glob = hasglob; ++ntok;
    }
    return 0;
overflow:
    eprintf("sh: line too long\n");
    return -1;
}

static char gpool[2048]; static size_t gused;
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int glob_match(const char *p, const char *s) {
    for (; *p; ++p, ++s) {
        if (*p == '*') { while (p[1] == '*') ++p; for (;; ++s) { if (glob_match(p + 1, s)) return 1; if (!*s) return 0; } }
        if (!*s || (*p != '?' && lc(*p) != lc(*s))) return 0;
    }
    return !*s;
}
typedef struct { char *argv[MAX_ARGS + 1]; int argc; const char *in_file, *out_file, *err_file; int append, err_to_out; } command;

/* Expand a word with an unquoted * or ? in its last path component against the directory. Matches are sorted; with no match the word is kept as typed. */
static int expand_glob(command *c, const char *word) {
    size_t wl = strlen(word); const char *slash = 0;
    for (const char *p = word; *p; ++p) if (*p == '/') slash = p;
    char dir[CALDERA_PATH_MAX]; const char *pat = slash ? slash + 1 : word; size_t dl = slash ? (size_t)(slash - word) + 1 : 0;
    if (dl >= sizeof dir) goto literal;
    if (dl) { memcpy(dir, word, dl); dir[dl] = 0; } else { dir[0] = '.'; dir[1] = 0; }
    for (const char *p = word; p < pat; ++p) if (*p == '*' || *p == '?') goto literal;      /* only the last component is expanded */
    int64_t fd = sys_open(dir, CALDERA_O_RDONLY);
    if (fd < 0) goto literal;
    char *found[MAX_ARGS]; int nf = 0; caldera_user_dirent e;
    while (sys_readdir(fd, &e) == 1) {
        if (!strcmp(e.name, ".") || !strcmp(e.name, "..")) continue;
        if (e.name[0] == '.' && pat[0] != '.') continue;
        if (!glob_match(pat, e.name)) continue;
        size_t nl = strlen(e.name), need = dl + nl + 1;
        if (nf >= MAX_ARGS - c->argc || gused + need > sizeof gpool) { sys_close(fd); eprintf("sh: too many matches for %s\n", word); return -1; }
        char *dst = gpool + gused; gused += need;
        memcpy(dst, word, dl); memcpy(dst + dl, e.name, nl + 1);
        int k = nf++;
        while (k > 0 && strcmp(found[k - 1], dst) > 0) { found[k] = found[k - 1]; --k; }       /* insertion sort */
        found[k] = dst;
    }
    sys_close(fd);
    if (nf == 0) goto literal;
    for (int k = 0; k < nf; ++k) c->argv[c->argc++] = found[k];
    return 0;
literal:
    (void)wl;
    c->argv[c->argc++] = (char *)word;
    return 0;
}

/* Fill `c` from tokens [a, b). Returns 0, or -1 after printing a syntax error. */
static int parse_command(int a, int b, command *c) {
    memset(c, 0, sizeof *c);
    for (int i = a; i < b; ++i) {
        tok_t t = toks[i].type;
        if (t == T_WORD) {
            if (c->argc >= MAX_ARGS) { eprintf("sh: too many arguments\n"); return -1; }
            if (toks[i].glob) { if (expand_glob(c, toks[i].text) != 0) return -1; } else c->argv[c->argc++] = toks[i].text;
            continue;
        }
        if (t == T_ERRDUP) { c->err_to_out = 1; continue; }
        if (i + 1 >= b || toks[i + 1].type != T_WORD) { eprintf("sh: syntax error: a redirection needs a file name\n"); return -1; }
        const char *f = toks[++i].text;
        if (t == T_LT) c->in_file = f; else if (t == T_GT) { c->out_file = f; c->append = 0; } else if (t == T_GTGT) { c->out_file = f; c->append = 1; } else if (t == T_ERRGT) c->err_file = f;
        else { eprintf("sh: syntax error\n"); return -1; }
    }
    c->argv[c->argc] = 0;
    return 0;
}

static int64_t spawn_redirect(const char *path, char *const argv[], int in, int out, int err) {
    sys_dup2(0, 12); sys_dup2(1, 13); sys_dup2(2, 14);
    if (in >= 0) sys_dup2(in, 0);
    if (out >= 0) sys_dup2(out, 1);
    if (err >= 0) sys_dup2(err, 2);
    int64_t pid = sys_spawn(path, argv, CALDERA_CAP_NET | CALDERA_CAP_SPAWN | CALDERA_CAP_SCREEN);      /* programs may use the network and start programs if the shell may (the kernel masks this by the shell's own rights) */
    sys_dup2(12, 0); sys_dup2(13, 1); sys_dup2(14, 2);
    sys_close(12); sys_close(13); sys_close(14);
    return pid;
}

static int wait_status(int64_t pid) {
    int64_t st = 0;
    sys_setfg(0, (uint64_t)pid);                                        /* Ctrl-C on a pty ends this command, not the shell (harmless when stdin is not a pty) */
    int64_t r = sys_wait(pid, &st);
    sys_setfg(0, 0);
    if (r == 0) return (int)(st & 0xFF);
    return r == 1 ? (st == 0 ? 130 : 139) : 255;                                          /* killed by a fault: the conventional "segmentation fault" status */
}

static int brk, cont;                                                   /* pending break/continue levels */
static int is_builtin(const char *n) { return !strcmp(n, "cd") || !strcmp(n, "exit") || !strcmp(n, "true") || !strcmp(n, "false") || !strcmp(n, ":") || !strcmp(n, "help") ||
                                              !strcmp(n, "test") || !strcmp(n, "[") || !strcmp(n, "let") || !strcmp(n, "break") || !strcmp(n, "continue"); }

static int int_arg(const char *a, int64_t *v) {                          /* optional sign then digits only */
    const char *p = a; if (*p == '-' || *p == '+') ++p;
    if (!*p) return 0;
    for (const char *q = p; *q; ++q) if (*q < '0' || *q > '9') return 0;
    *v = atoi(a); return 1;
}
static int builtin_test(command *c) {
    int n = c->argc - 1; char **a = c->argv + 1;
    if (!strcmp(c->argv[0], "[")) { if (n < 1 || strcmp(a[n - 1], "]")) { eprintf("sh: [: missing ]\n"); return 2; } --n; }
    int neg = 0;
    if (n >= 1 && !strcmp(a[0], "!")) { neg = 1; ++a; --n; }
    int r;                                                               /* 1 = true */
    if (n == 0) r = 0;
    else if (n == 1) r = a[0][0] != 0;
    else if (n == 2) {
        caldera_user_stat st; int have;
        if (!strcmp(a[0], "-z")) r = a[1][0] == 0;
        else if (!strcmp(a[0], "-n")) r = a[1][0] != 0;
        else if (!strcmp(a[0], "-e")) r = sys_stat(a[1], &st) >= 0;
        else if (!strcmp(a[0], "-f")) { have = sys_stat(a[1], &st) >= 0; r = have && !st.is_dir; }
        else if (!strcmp(a[0], "-d")) { have = sys_stat(a[1], &st) >= 0; r = have && st.is_dir; }
        else { eprintf("sh: test: unknown operator %s\n", a[0]); return 2; }
    } else if (n == 3) {
        int64_t x, y;
        if (!strcmp(a[1], "=")) r = !strcmp(a[0], a[2]);
        else if (!strcmp(a[1], "!=")) r = strcmp(a[0], a[2]) != 0;
        else if (!strcmp(a[1], "-eq") || !strcmp(a[1], "-ne") || !strcmp(a[1], "-lt") || !strcmp(a[1], "-le") || !strcmp(a[1], "-gt") || !strcmp(a[1], "-ge")) {
            if (!int_arg(a[0], &x) || !int_arg(a[2], &y)) { eprintf("sh: test: integer expected\n"); return 2; }
            const char *o = a[1] + 1;
            r = !strcmp(o, "eq") ? x == y : !strcmp(o, "ne") ? x != y : !strcmp(o, "lt") ? x < y : !strcmp(o, "le") ? x <= y : !strcmp(o, "gt") ? x > y : x >= y;
        } else { eprintf("sh: test: unknown operator %s\n", a[1]); return 2; }
    } else { eprintf("sh: test: too many arguments\n"); return 2; }
    return (neg ? !r : r) ? 0 : 1;
}
/* let NAME=EXPR: + - * / % over integers, * / % binding tighter, left to right. */
static const char *ex; static int ex_err;
static int64_t ex_num(void) {
    int neg = 0; while (*ex == '-' || *ex == '+') { if (*ex == '-') neg = !neg; ++ex; }
    if (*ex < '0' || *ex > '9') { ex_err = 1; return 0; }
    int64_t v = 0; while (*ex >= '0' && *ex <= '9') v = v * 10 + (*ex++ - '0');
    return neg ? -v : v;
}
static int64_t ex_term(void) {
    int64_t v = ex_num();
    while (!ex_err && (*ex == '*' || *ex == '/' || *ex == '%')) {
        char o = *ex++; int64_t r = ex_num();
        if (o == '*') v *= r; else if (r == 0) { ex_err = 2; return 0; } else v = o == '/' ? v / r : v % r;
    }
    return v;
}
static int builtin_let(command *c) {
    if (c->argc != 2) { eprintf("sh: usage: let NAME=EXPR\n"); return 2; }
    const char *eq = strchr(c->argv[1], '=');
    if (!eq || eq == c->argv[1]) { eprintf("sh: let: expected NAME=EXPR\n"); return 2; }
    char name[24]; size_t nl = (size_t)(eq - c->argv[1]);
    if (nl >= sizeof name || !is_name_char(c->argv[1][0], 1)) { eprintf("sh: let: bad name\n"); return 2; }
    for (size_t k = 0; k < nl; ++k) if (!is_name_char(c->argv[1][k], 0)) { eprintf("sh: let: bad name\n"); return 2; }
    memcpy(name, c->argv[1], nl); name[nl] = 0;
    ex = eq + 1; ex_err = 0;
    int64_t v = ex_term();
    while (!ex_err && (*ex == '+' || *ex == '-')) { char o = *ex++; int64_t r = ex_term(); v = o == '+' ? v + r : v - r; }
    if (!ex_err && *ex) ex_err = 1;
    if (ex_err) { eprintf(ex_err == 2 ? "sh: let: division by zero\n" : "sh: let: bad expression\n"); return 1; }
    char num[24]; fmt_int(num, v);
    return var_set(name, num) == 0 ? 0 : 1;
}

static int run_builtin(command *c) {
    const char *n = c->argv[0];
    if (!strcmp(n, "cd")) {
        const char *dir = c->argc > 1 ? c->argv[1] : "/";
        int64_t r = sys_chdir(dir);
        if (r < 0) { eprintf("sh: cd: %s: error %d\n", dir, (int)r); return 1; }
        return 0;
    }
    if (!strcmp(n, "exit")) { exit_requested = 1; exit_code = c->argc > 1 ? (int)atoi(c->argv[1]) : last_status; return exit_code; }
    if (!strcmp(n, "test") || !strcmp(n, "[")) return builtin_test(c);
    if (!strcmp(n, "let")) return builtin_let(c);
    if (!strcmp(n, "break") || !strcmp(n, "continue")) { int64_t lv = 1; if (c->argc > 1 && (!int_arg(c->argv[1], &lv) || lv < 1)) { eprintf("sh: %s: bad level\n", n); return 1; } if (n[0] == 'b') brk = (int)lv; else cont = (int)lv; return 0; }
    if (!strcmp(n, "true") || !strcmp(n, ":")) return 0;
    if (!strcmp(n, "false")) return 1;
    printf("builtins: cd [DIR], exit [N], true, false, :, test/[, let, break, continue, help\ncontrol flow: if/elif/else/fi, while/done, for NAME in WORDS\nprograms: name runs /BIN/NAME.ELF; run `ls /BIN`\n");
    return 0;
}

/* Open the redirection targets for one command; fills fds (or -1 = leave alone) and returns 0, or -1 after reporting an error. */
static int open_redirects(const command *c, int *in, int *out, int *err, int *opened) {
    *opened = 0;
    if (c->in_file) { int64_t f = sys_open(c->in_file, CALDERA_O_RDONLY); if (f < 0) { eprintf("sh: %s: cannot open (error %d)\n", c->in_file, (int)f); return -1; } *in = (int)f; ++*opened; }
    if (c->out_file) {
        int64_t f = sys_open(c->out_file, CALDERA_O_WRONLY | CALDERA_O_CREAT | (c->append ? CALDERA_O_APPEND : CALDERA_O_TRUNC));
        if (f < 0) { eprintf("sh: %s: cannot create (error %d)\n", c->out_file, (int)f); return -1; }
        *out = (int)f; ++*opened;
    }
    if (c->err_file) {
        int64_t f = sys_open(c->err_file, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
        if (f < 0) { eprintf("sh: %s: cannot create (error %d)\n", c->err_file, (int)f); return -1; }
        *err = (int)f; ++*opened;
    } else if (c->err_to_out) *err = *out;                               /* 2>&1: stderr goes wherever stdout goes for this command */
    return 0;
}

static int exec_pipeline(int a, int b) {
    command cmds[8]; int n = 0, start = a; gused = 0;
    for (int i = a; i <= b; ++i) {
        if (i == b || toks[i].type == T_PIPE) {
            if (i == start) { eprintf("sh: syntax error: empty command in a pipeline\n"); return 2; }
            if (n >= 8) { eprintf("sh: pipeline too long\n"); return 2; }
            if (parse_command(start, i, &cmds[n]) != 0) return 2;
            if (cmds[n].argc == 0) { eprintf("sh: syntax error: empty command\n"); return 2; }
            ++n; start = i + 1;
        }
    }
    if (n == 0) return last_status;
    /* A lone NAME=value is an assignment; builtins that change the shell itself run only when they are the whole pipeline. */
    if (n == 1) {
        command *c = &cmds[0];
        const char *eq = strchr(c->argv[0], '=');
        if (c->argc == 1 && eq && eq != c->argv[0]) {
            char name[24]; size_t nl = (size_t)(eq - c->argv[0]); int valid = nl < sizeof name && is_name_char(c->argv[0][0], 1);
            for (size_t k = 0; valid && k < nl; ++k) valid = is_name_char(c->argv[0][k], 0);
            if (valid) { memcpy(name, c->argv[0], nl); name[nl] = 0; return var_set(name, eq + 1) == 0 ? 0 : (eprintf("sh: variable table full or value too long\n"), 1); }
        }
        if (is_builtin(c->argv[0])) return run_builtin(c);
    }
    int64_t pids[8]; int started = 0, prev_read = -1, status = 0;
    for (int k = 0; k < n; ++k) {
        command *c = &cmds[k];
        if (is_builtin(c->argv[0])) { eprintf("sh: %s: builtins cannot run inside a pipeline\n", c->argv[0]); status = 2; break; }
        int in = prev_read, out = -1, err = -1, opened = 0, pipe_fds[2] = { -1, -1 };
        if (k + 1 < n && sys_pipe(pipe_fds) < 0) { eprintf("sh: cannot create a pipe\n"); status = 1; break; }
        if (k + 1 < n) out = pipe_fds[1];
        int rin = -1, rout = -1, rerr = -1;
        if (open_redirects(c, &rin, &rout, &rerr, &opened) != 0) { if (pipe_fds[0] >= 0) { sys_close(pipe_fds[0]); sys_close(pipe_fds[1]); } status = 1; break; }
        if (rin >= 0) in = rin;
        if (rout >= 0) out = rout;                                                  /* an explicit > beats the pipe */
        if (rerr >= 0) err = rerr; else if (c->err_to_out && out >= 0) err = out;
        char path[CALDERA_PATH_MAX];
        if (strchr(c->argv[0], '/')) { size_t l = strlen(c->argv[0]); if (l >= sizeof path) { eprintf("sh: name too long\n"); status = 1; break; } memcpy(path, c->argv[0], l + 1); }
        else { if (strlen(c->argv[0]) + 10 >= sizeof path) { eprintf("sh: name too long\n"); status = 1; break; } memcpy(path, "/BIN/", 5); size_t l = strlen(c->argv[0]); memcpy(path + 5, c->argv[0], l); memcpy(path + 5 + l, ".ELF", 5); }
        int64_t pid = spawn_redirect(path, c->argv, in, out, err);
        if (pid <= 0) {
            if (pid == CALDERA_E_NOENT) eprintf("sh: %s: command not found\n", c->argv[0]); else eprintf("sh: %s: cannot start (error %d)\n", c->argv[0], (int)pid);
            status = pid == CALDERA_E_NOENT ? 127 : 126;
        } else pids[started++] = pid;
        /* The shell keeps none of these: closing them here is what lets readers see end-of-file. */
        if (opened) { if (rin >= 0) sys_close(rin); if (rout >= 0) sys_close(rout); if (rerr >= 0) sys_close(rerr); }
        if (prev_read >= 0) sys_close(prev_read);
        if (pipe_fds[1] >= 0) sys_close(pipe_fds[1]);
        prev_read = pipe_fds[0];
        if (pid <= 0 && k + 1 < n) { /* the next stage still runs, reading an empty pipe */ }
    }
    if (prev_read >= 0) sys_close(prev_read);
    int last = status;
    for (int k = 0; k < started; ++k) { int s = wait_status(pids[k]); if (k == started - 1 && started == n) last = s; }
    return started == n ? last : (status ? status : last);
}

static int exec_simple_lexed(const char *line) {
    if (lex(line) != 0) { last_status = 2; return 2; }
    int i = 0, run = 1;
    while (i < ntok) {
        int j = i;
        while (j < ntok && toks[j].type != T_SEMI && toks[j].type != T_AND && toks[j].type != T_OR) ++j;
        if (run && j > i) { last_status = exec_pipeline(i, j); if (exit_requested) return last_status; }
        else if (run && j == i && j < ntok && toks[j].type != T_SEMI) { eprintf("sh: syntax error near an operator\n"); last_status = 2; return 2; }
        tok_t op = j < ntok ? toks[j].type : T_SEMI;
        run = op == T_AND ? last_status == 0 : op == T_OR ? last_status != 0 : 1;
        i = j + 1;
    }
    return last_status;
}


static const char *strstr_(const char *h, const char *n) { size_t nl = strlen(n); for (; *h; ++h) if (!strncmp(h, n, nl)) return h; return 0; }

/* ---- command substitution: $(command) ------------------------------------------------------------------------------------------
 * Done on the raw text before it is lexed. The inner command runs inside this shell with its output sent to a temporary file (a
 * pipe would deadlock on output larger than its 4 KiB buffer), which is then read back, trailing newlines removed and the rest of
 * the newlines turned into spaces. Not substituted inside single quotes. Nesting depth 4, results up to 2 KiB. */
static void run_text_nested(char *text);
static int sub_depth;
static int substitute(const char *in, char *out, size_t cap) {
    size_t o = 0; int sq = 0;
    for (size_t i = 0; in[i]; ) {
        if (in[i] == '\'' ) sq = !sq;
        if (!sq && in[i] == '\\' && in[i + 1]) { if (o + 2 >= cap) return -1; out[o++] = in[i++]; out[o++] = in[i++]; continue; }
        if (!sq && in[i] == '$' && in[i + 1] == '(') {
            size_t j = i + 2; int depth = 1, q = 0;
            for (; in[j]; ++j) {
                if (q) { if (in[j] == q) q = 0; continue; }
                if (in[j] == '\'' || in[j] == '"') q = in[j];
                else if (in[j] == '(') ++depth;
                else if (in[j] == ')' && --depth == 0) break;
            }
            if (!in[j]) { eprintf("sh: unterminated $(\n"); return -1; }
            if (sub_depth >= 4) { eprintf("sh: command substitution nested too deeply\n"); return -1; }
            char inner[512]; size_t il = j - (i + 2);
            if (il >= sizeof inner) { eprintf("sh: command substitution too long\n"); return -1; }
            memcpy(inner, in + i + 2, il); inner[il] = 0;
            char name[16] = "/CSUB0.TMP"; name[5] = (char)('0' + sub_depth);
            int save = 11 - sub_depth;
            int64_t f = sys_open(name, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
            if (f < 0) { eprintf("sh: cannot create a temporary file for $( ) (error %d)\n", (int)f); return -1; }
            sys_dup2(1, save); sys_dup2((int)f, 1); sys_close((int)f);
            ++sub_depth; run_text_nested(inner); --sub_depth;
            sys_dup2(save, 1); sys_close(save);
            int64_t r = sys_open(name, CALDERA_O_RDONLY);
            size_t start = o;
            if (r >= 0) {
                for (;;) {
                    char b[256]; int64_t n = sys_read((int)r, b, sizeof b);
                    if (n <= 0) break;
                    for (int64_t k = 0; k < n; ++k) { if (o + 1 >= cap) { sys_close((int)r); sys_unlink(name); eprintf("sh: command substitution result too long\n"); return -1; } out[o++] = b[k] == '\n' ? ' ' : b[k]; }
                }
                sys_close((int)r);
            }
            sys_unlink(name);
            while (o > start && out[o - 1] == ' ') --o;                    /* trailing newlines (now spaces) go away */
            i = j + 1; continue;
        }
        if (o + 1 >= cap) return -1;
        out[o++] = in[i++];
    }
    out[o] = 0;
    return 0;
}
static int exec_simple(const char *line) {
    if (!strstr_(line, "$(")) return exec_simple_lexed(line);
    static char bufs[5][2048];                                             /* one per nesting level: the outer result must survive inner runs */
    char *buf = bufs[sub_depth];
    if (substitute(line, buf, sizeof bufs[0]) != 0) { last_status = 2; return 2; }
    return exec_simple_lexed(buf);
}

/* ---- compound commands ------------------------------------------------------------------------------------------------------
 * Text is first cut into flat statements at newlines and ';' (quote-aware; a quote never spans a newline; '#' starts a comment).
 * A statement may begin with a keyword; the keyword is recorded and stripped. Nesting is then recovered by matching openers
 * (if/while/for) with closers (fi/done). Commands are lexed only when they run, so variables see the current values. */
enum { K_NONE, K_IF, K_THEN, K_ELIF, K_ELSE, K_FI, K_WHILE, K_FOR, K_DO, K_DONE };
typedef struct { char *s; int kw; } stmt;
#define MAX_STMTS 256
#define MAX_NEST 8
static stmt stmts[MAX_STMTS]; static int nstmts, nest_depth;
static int is_opener(int k) { return k == K_IF || k == K_WHILE || k == K_FOR; }
static int is_closer(int k) { return k == K_FI || k == K_DONE; }

static void add_stmt(char *a, char *b, int *err) {                        /* [a, b) is one statement, already terminated */
    while (a < b && (*a == ' ' || *a == '\t' || *a == '\r')) ++a;
    while (b > a && (b[-1] == ' ' || b[-1] == '\t' || b[-1] == '\r')) --b;
    if (a == b) return;
    *b = 0;
    static const struct { const char *w; int k; } kws[] = { {"if", K_IF}, {"then", K_THEN}, {"elif", K_ELIF}, {"else", K_ELSE}, {"fi", K_FI}, {"while", K_WHILE}, {"for", K_FOR}, {"do", K_DO}, {"done", K_DONE} };
    int kw = K_NONE; char *rest = a;
    size_t wl = 0; while (a[wl] && a[wl] != ' ' && a[wl] != '\t') ++wl;
    for (unsigned k = 0; k < sizeof kws / sizeof kws[0]; ++k)
        if (strlen(kws[k].w) == wl && !memcmp(a, kws[k].w, wl)) { kw = kws[k].k; rest = a + wl; while (*rest == ' ' || *rest == '\t') ++rest; break; }
    if (nstmts >= MAX_STMTS) { *err = 1; return; }
    if (kw == K_THEN || kw == K_ELSE || kw == K_DO) {                      /* "do for ..." / "then if ...": the rest may open another compound */
        size_t rl = 0; while (rest[rl] && rest[rl] != ' ' && rest[rl] != '\t') ++rl;
        for (unsigned k = 0; k < sizeof kws / sizeof kws[0]; ++k)
            if (kws[k].k != K_THEN && kws[k].k != K_ELSE && kws[k].k != K_DO && strlen(kws[k].w) == rl && !memcmp(rest, kws[k].w, rl)) {
                a[wl] = 0;                                              /* the keyword alone becomes a statement with no command */
                stmts[nstmts].s = a + wl; stmts[nstmts].kw = kw; ++nstmts;
                add_stmt(rest, b, err);
                return;
            }
    }
    stmts[nstmts].s = rest; stmts[nstmts].kw = kw; ++nstmts;
}
/* Cut `text` (modified in place) into stmts[]. Returns 0, or -1 if it is too long. */
static int split_text(char *text) {
    nstmts = 0; int err = 0;
    char *start = text, q = 0; int word_start = 1;
    for (char *p = text; ; ++p) {
        char c = *p;
        if (!c || c == '\n') { add_stmt(start, p, &err); q = 0; word_start = 1; start = p + 1; if (!c) break; continue; }
        if (q) { if (c == q) q = 0; else if (q == '"' && c == '\\' && p[1]) ++p; continue; }
        if (c == '\\' && p[1] && p[1] != '\n') { ++p; word_start = 0; continue; }
        if (c == '\'' || c == '"') { q = c; word_start = 0; continue; }
        if (c == '#' && word_start) { add_stmt(start, p, &err); while (p[1] && p[1] != '\n') ++p; start = p + 1; continue; }
        if (c == ';') { add_stmt(start, p, &err); start = p + 1; word_start = 1; continue; }
        word_start = (c == ' ' || c == '\t');
    }
    return err ? -1 : 0;
}
static int unclosed(void) { int d = 0; for (int i = 0; i < nstmts; ++i) { if (is_opener(stmts[i].kw)) ++d; else if (is_closer(stmts[i].kw)) --d; } return d; }

static int match_end(int i, int hi) { int d = 0; for (int j = i; j < hi; ++j) { if (is_opener(stmts[j].kw)) ++d; else if (is_closer(stmts[j].kw) && --d == 0) return j; } return -1; }
/* First statement after `from` (inside the compound ending at `end`) at its own nesting level whose keyword is in the mask. */
static int find_marker(int from, int end, unsigned mask) {
    int d = 0;
    for (int j = from + 1; j < end; ++j) {
        int k = stmts[j].kw;
        if (is_opener(k)) { ++d; continue; }
        if (is_closer(k)) { --d; continue; }
        if (d == 0 && (mask >> k & 1)) return j;
    }
    return -1;
}
static int syntax_error(const char *what) { eprintf("sh: syntax error: %s\n", what); last_status = 2; return 2; }
static void run_range(int lo, int hi);
static void run_cond(int lo, int hi) { last_status = 0; if (stmts[lo].s[0]) exec_simple(stmts[lo].s); if (!exit_requested) run_range(lo + 1, hi); }

#define LOOP_LIMIT 1000000
static void run_if(int i, int end) {
    int pos = i, taken = 0;
    for (;;) {
        int then = find_marker(pos, end, 1u << K_THEN);
        if (then < 0) { syntax_error("if without then"); return; }
        int nm = find_marker(then, end, (1u << K_ELIF) | (1u << K_ELSE));
        if (nm < 0) nm = end;
        if (!taken) {
            run_cond(pos, then);
            if (exit_requested || brk || cont) return;
            if (last_status == 0) { taken = 1; run_range(then, nm); if (exit_requested || brk || cont) return; }
        }
        if (nm == end) break;
        if (stmts[nm].kw == K_ELIF) { pos = nm; continue; }
        if (!taken) { taken = 1; run_range(nm, end); }                       /* else */
        break;
    }
    if (!taken) last_status = 0;
}
static int loop_control(void) { if (brk) { --brk; return 1; } if (cont) { --cont; if (cont) return 1; } return 0; }   /* 1 = leave this loop */
static void run_while(int i, int end) {
    int d = find_marker(i, end, 1u << K_DO);
    if (d < 0) { syntax_error("while without do"); return; }
    int status = 0;
    for (long iter = 0; iter < LOOP_LIMIT; ++iter) {
        run_cond(i, d);
        if (exit_requested || brk || cont) { if (brk && !exit_requested) { /* break inside the condition */ } return; }
        if (last_status != 0) break;
        run_range(d, end); status = last_status;
        if (exit_requested) return;
        if (loop_control()) break;
        if (iter == LOOP_LIMIT - 1) eprintf("sh: loop stopped after %d iterations\n", LOOP_LIMIT);
    }
    last_status = status;
}
static void run_for(int i, int end) {
    int d = find_marker(i, end, 1u << K_DO);
    if (d < 0) { syntax_error("for without do"); return; }
    char buf[512]; char *w[17]; int nw = 0; char name[24];
    static char expanded[5][512];
    const char *src = stmts[i].s;
    if (strstr_(src, "$(")) { char *dst = expanded[sub_depth]; if (substitute(src, dst, sizeof expanded[0]) != 0) { last_status = 2; return; } src = dst; }
    size_t sl = strlen(src);
    if (sl >= sizeof buf) { syntax_error("for line too long"); return; }
    memcpy(buf, src, sl + 1);
    if (lex(buf) != 0) { last_status = 2; return; }
    if (ntok < 2 || toks[0].type != T_WORD || toks[1].type != T_WORD || strcmp(toks[1].text, "in") || strlen(toks[0].text) >= sizeof name || !is_name_char(toks[0].text[0], 1)) { syntax_error("for NAME in WORDS"); return; }
    memcpy(name, toks[0].text, strlen(toks[0].text) + 1);
    size_t used = 0;
    for (int k = 2; k < ntok; ++k) {
        if (toks[k].type != T_WORD) { syntax_error("for: only words are allowed in the list"); return; }
        size_t l = strlen(toks[k].text) + 1;
        if (nw >= 16 || used + l > sizeof buf) { syntax_error("for list too long"); return; }
        w[nw] = buf + used; memcpy(buf + used, toks[k].text, l); used += l; ++nw;      /* buf is free again: the statement text was already lexed */
    }
    int status = 0;
    for (int k = 0; k < nw; ++k) {
        if (var_set(name, w[k]) != 0) { eprintf("sh: for: cannot set %s\n", name); last_status = 1; return; }
        run_range(d, end); status = last_status;
        if (exit_requested) return;
        if (loop_control()) break;
    }
    last_status = status;
}
static void run_range(int lo, int hi) {
    for (int i = lo; i < hi; ) {
        int k = stmts[i].kw;
        if (is_opener(k)) {
            int end = match_end(i, hi);
            if (end < 0) { syntax_error("missing fi or done"); return; }
            if (++nest_depth > MAX_NEST) { --nest_depth; syntax_error("control flow nested too deeply"); return; }
            if (k == K_IF) run_if(i, end); else if (k == K_WHILE) run_while(i, end); else run_for(i, end);
            --nest_depth;
            if (exit_requested || brk || cont) return;
            i = end + 1; continue;
        }
        if (k == K_ELIF || k == K_FI || k == K_DONE) { syntax_error("unexpected keyword"); return; }
        if (stmts[i].s[0]) { exec_simple(stmts[i].s); if (exit_requested || brk || cont) return; }
        ++i;
    }
}
static int run_text(char *text) {                                          /* text is modified */
    if (split_text(text) != 0) return syntax_error("too many statements");
    brk = cont = 0; nest_depth = 0;
    run_range(0, nstmts);
    brk = cont = 0;
    return last_status;
}
static int exec_line(char *text) { return run_text(text); }
/* Run text from inside a $( ): the statement table, loop flags and nesting belong to the caller, so keep them safe meanwhile. */
static void run_text_nested(char *text) {
    static stmt saved[MAX_NEST][MAX_STMTS]; static int depth;
    if (depth >= MAX_NEST) return;
    stmt *keep = saved[depth++]; int n = nstmts, b = brk, c = cont, nd = nest_depth;
    memcpy(keep, stmts, sizeof(stmt) * (size_t)nstmts);
    run_text(text);
    memcpy(stmts, keep, sizeof(stmt) * (size_t)n); nstmts = n; brk = b; cont = c; nest_depth = nd; --depth;
}

/* Reads one line (without the newline) from fd using a small buffer. Returns its length, or -1 at end of input. */
static char inbuf[1024]; static size_t in_pos, in_len; static int in_eof;
static int read_line(int fd, char *line, size_t cap) {
    size_t n = 0;
    for (;;) {
        if (in_pos == in_len) {
            if (in_eof) { if (n) { line[n] = 0; return (int)n; } return -1; }
            int64_t r = sys_read(fd, inbuf, sizeof inbuf);
            if (r <= 0) { in_eof = 1; continue; }
            in_pos = 0; in_len = (size_t)r;
        }
        char c = inbuf[in_pos++];
        if (c == '\n') { line[n] = 0; return (int)n; }
        if (n + 1 < cap) line[n++] = c;
    }
}

int main(int argc, char **argv) {
    int a = 1, fd = 0;
    if (a < argc && !strcmp(argv[a], "-i")) { interactive = 1; ++a; }
    char count[24];
    if (a < argc) {                                                       /* sh script [args...]: positional parameters $1.. */
        int64_t f = sys_open(argv[a], CALDERA_O_RDONLY);
        if (f < 0) { eprintf("sh: %s: cannot open (error %d)\n", argv[a], (int)f); return 127; }
        fd = (int)f;
        var_set("0", argv[a]);
        int pn = 0;
        for (int k = a + 1; k < argc && pn < 9; ++k) { char nm[2] = { (char)('1' + pn), 0 }; var_set(nm, argv[k]); ++pn; }
        fmt_int(count, pn); var_set("#", count);
    } else { var_set("0", "sh"); var_set("#", "0"); }
    static char line[1024], acc[8192], work[8192];
    size_t acc_len = 0;
    for (;;) {
        if (interactive) write_all(2, acc_len ? "> " : "caldera$ ", acc_len ? 2 : 9);
        int n = read_line(fd, line, sizeof line);
        if (n < 0) {
            if (acc_len) { eprintf("sh: syntax error: unexpected end of input (missing fi or done)\n"); last_status = 2; }
            break;
        }
        if (acc_len + (size_t)n + 2 > sizeof acc) { eprintf("sh: command too long\n"); acc_len = 0; last_status = 2; continue; }
        memcpy(acc + acc_len, line, (size_t)n); acc_len += (size_t)n; acc[acc_len++] = '\n'; acc[acc_len] = 0;
        memcpy(work, acc, acc_len + 1);
        if (split_text(work) == 0 && unclosed() > 0) continue;               /* a compound command is still open: keep reading */
        memcpy(work, acc, acc_len + 1);
        acc_len = 0;
        exec_line(work);
        if (exit_requested) return exit_code;
    }
    return last_status;
}
