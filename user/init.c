#include "libc.h"
/* init: itself loaded from disk, it runs other programs from disk through pipes and files and checks the results. It is the
 * first real client of the process model (spawn, wait, argv), the VFS (files, directories, pipes, redirection) and the utilities. */
static int fails;
static void check(int ok, const char *what) { if (!ok) { ++fails; eprintf("init: FAILED: %s\n", what); } }
static void check_eq(int64_t got, int64_t want, const char *what) { if (got != want) { ++fails; eprintf("init: FAILED: %s (got %d, want %d)\n", what, (int)got, (int)want); } }

/* Start a program with stdin and/or stdout redirected for the child only: the usual shell trick of saving, dup2-ing and restoring. */
static uint64_t spawn_caps;
static int64_t sys_spawn_with(const char *path, char *const argv[], uint64_t caps) { return sys_spawn(path, argv, caps); }                            /* rights given to the next children (masked by our own); 0 for ordinary programs */
static int64_t spawn_io(const char *path, char *const argv[], int in_fd, int out_fd) {
    sys_dup2(0, 14); sys_dup2(1, 15);
    if (in_fd >= 0) sys_dup2(in_fd, 0);
    if (out_fd >= 0) sys_dup2(out_fd, 1);
    int64_t pid = sys_spawn(path, argv, spawn_caps);
    sys_dup2(14, 0); sys_dup2(15, 1); sys_close(14); sys_close(15);
    return pid;
}

/* Run a program, capturing everything it writes to stdout through a pipe; returns the byte count (or -1) and its exit status. */
static int run_capture(const char *path, char *const argv[], int in_fd, char *out, int cap, int64_t *status) {
    int p[2];
    if (sys_pipe(p) < 0) return -1;
    int64_t pid = spawn_io(path, argv, in_fd, p[1]);
    sys_close(p[1]);                                   /* only the child holds the write end now: EOF arrives when it exits */
    if (pid <= 0) { sys_close(p[0]); return -1; }
    int n = 0;
    for (;;) { int64_t r = sys_read(p[0], out + n, cap - 1 - n); if (r <= 0) break; n += (int)r; }
    out[n] = 0;
    sys_close(p[0]);
    return sys_wait(pid, status) == 0 ? n : -1;
}

static int64_t update_with(const char *manifest) {          /* point the updater at another manifest on the test server, run `update apply`, return its status */
    char cfg[160]; size_t cl = 0; const char *pre = "server=http://10.0.2.2:18083\nmanifest=", *post = "\nauto=check\n";
    memcpy(cfg, pre, strlen(pre)); cl = strlen(pre); memcpy(cfg + cl, manifest, strlen(manifest)); cl += strlen(manifest); memcpy(cfg + cl, post, strlen(post) + 1); cl += strlen(post);
    int64_t f = sys_open("/ETC/UPDATE.CFG", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f >= 0) { write_all((int)f, cfg, cl); sys_close((int)f); }
    char *ua[] = { "update", "apply", 0 }; int64_t st = -1;
    int64_t up = sys_spawn("/BIN/UPDATE.ELF", ua, CALDERA_CAP_NET | CALDERA_CAP_SPAWN); if (up > 0) sys_wait(up, &st);
    return st;
}
static uint64_t key_file_size(void) { caldera_user_stat k; return sys_stat("/ETC/UPDATE.KEY", &k) == 0 ? k.size : 0; }
static char out[40000];
static int contains(const char *hay, const char *needle) { size_t n = strlen(needle); for (size_t i = 0; hay[i]; ++i) if (!strncmp(hay + i, needle, n)) return 1; return 0; }

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    int64_t status = -1;
    caldera_clock_info boot_clock = {0}; sys_clock_get(&boot_clock);                     /* what the kernel set at boot, before any test touches the clock */

    /* The system time zone: apply /ETC/TZ to the kernel (silent when there is none). */
    { char *tz[] = { "tz", "-s", 0 }; int64_t tp = sys_spawn("/BIN/TZ.ELF", tz, CALDERA_CAP_TIME); if (tp > 0) sys_wait(tp, &status); }

    /* Automatic updates: only if the administrator created /ETC/UPDATE.CFG; `update auto` itself obeys its auto= line (off, check or apply). */
    { caldera_user_stat cst;
      if (sys_stat("/ETC/UPDATE.CFG", &cst) == 0) { char *ua[] = { "update", "-q", "auto", 0 }; int64_t upid = sys_spawn("/BIN/UPDATE.ELF", ua, CALDERA_CAP_NET | CALDERA_CAP_SPAWN); if (upid > 0) sys_wait(upid, &status); } }

    /* --- the process model: spawn with arguments, wait, errors, faults, concurrency --- */
    char *hello41[] = { "hello", "41", 0 };
    int64_t pid = sys_spawn("/BIN/HELLO.ELF", hello41, 0);
    check(pid > 0, "spawn hello");
    check_eq(sys_wait(pid, &status), 0, "wait for hello");
    check_eq(status, 42, "hello exit code from argv");
    check_eq(sys_wait(pid, &status), CALDERA_E_NOCHILD, "wait twice");
    check_eq(sys_spawn("/BIN/NOPE.ELF", 0, 0), CALDERA_E_NOENT, "missing program");
    check_eq(sys_spawn("/HELLO.TXT", 0, 0), CALDERA_E_NOENT, "a data file is not a program");
    check_eq(sys_spawn("/BIN", 0, 0), CALDERA_E_NOENT, "a directory is not a program");
    check_eq(sys_spawn((const char *)0x48000000ULL, 0, 0), CALDERA_E_FAULT, "kernel pointer as path");
    { int64_t rp = sys_spawn("BIN/HELLO.ELF", hello41, 0); check(rp > 0, "a relative path resolves against the working directory"); int64_t rs; check_eq(sys_wait(rp, &rs), 0, "wait for the relative spawn"); }
    char *bad_argv[] = { "hello", (char *)0x48000000ULL, 0 };
    check_eq(sys_spawn("/BIN/HELLO.ELF", bad_argv, 0), CALDERA_E_FAULT, "kernel pointer inside argv");
    char *evil0[] = { "evil", "0", 0 };
    pid = sys_spawn("/BIN/EVIL.ELF", evil0, 0);
    check_eq(sys_wait(pid, &status), 1, "a misbehaving child is killed");
    check_eq((status >> 26) & 0x3F, 0x24, "it faulted with a data abort");
    char *evil11[] = { "evil", "11", 0 };
    pid = sys_spawn("/BIN/EVIL.ELF", evil11, 0);
    check_eq(sys_wait(pid, &status), 0, "a child without the capability");
    check_eq(status, 0, "cannot spawn");
    int64_t pids[8]; char nums[8][8]; int started = 0;
    for (int i = 0; i < 8; ++i) {
        char *av[] = { "hello", nums[i], 0 };
        nums[i][0] = '1'; nums[i][1] = '0'; nums[i][2] = (char)('0' + i); nums[i][3] = 0;
        int64_t p = sys_spawn("/BIN/HELLO.ELF", av, 0);
        if (p > 0) pids[started++] = p; else { check_eq(p, CALDERA_E_NOMEM, "limit reached with NOMEM"); break; }
    }
    check(started >= 3, "several children at once");
    for (int i = started - 1; i >= 0; --i) { check_eq(sys_wait(pids[i], &status), 0, "concurrent wait"); check_eq(status, 101 + i, "concurrent exit code"); }

    /* --- programs, pipes and redirection --- */
    char *echo_hw[] = { "echo", "hello", "world", 0 };
    int n = run_capture("/BIN/ECHO.ELF", echo_hw, -1, out, sizeof out, &status);
    check(n == 12 && !strcmp(out, "hello world\n") && status == 0, "echo through a pipe");
    char *echo_n[] = { "echo", "-n", "no", "newline", 0 };
    n = run_capture("/BIN/ECHO.ELF", echo_n, -1, out, sizeof out, &status);
    check(n == 10 && !strcmp(out, "no newline"), "echo -n");

    /* redirect a child's stdout to a file, then read that file back ourselves */
    char *echo_abc[] = { "echo", "alpha", "beta", "gamma", 0 };
    int64_t f = sys_open("/OUT.TXT", CALDERA_O_CREAT | CALDERA_O_WRONLY | CALDERA_O_TRUNC);
    check(f >= 0, "create /OUT.TXT");
    pid = spawn_io("/BIN/ECHO.ELF", echo_abc, -1, (int)f);
    sys_close(f);
    check_eq(sys_wait(pid, &status), 0, "echo > file");
    caldera_user_stat st;
    check(sys_stat("/OUT.TXT", &st) == 0 && st.size == 17 && !st.is_dir, "file size after redirection");
    f = sys_open("/OUT.TXT", CALDERA_O_RDONLY);
    char small[32]; int64_t got = sys_read(f, small, sizeof small);
    check(got == 17 && !memcmp(small, "alpha beta gamma\n", 17), "file contents after redirection");
    check_eq(sys_lseek(f, 6, CALDERA_SEEK_SET), 6, "seek");
    got = sys_read(f, small, 4); check(got == 4 && !memcmp(small, "beta", 4), "read after seek");
    sys_close(f);

    /* cat reads a file and writes it to a pipe; wc reads stdin from a file */
    char *cat_out[] = { "cat", "/OUT.TXT", 0 };
    n = run_capture("/BIN/CAT.ELF", cat_out, -1, out, sizeof out, &status);
    check(n == 17 && !strcmp(out, "alpha beta gamma\n"), "cat file");
    char *wc_only[] = { "wc", 0 };
    f = sys_open("/OUT.TXT", CALDERA_O_RDONLY);
    n = run_capture("/BIN/WC.ELF", wc_only, (int)f, out, sizeof out, &status);
    sys_close(f);
    check(n > 0 && !strcmp(out, "1 3 17\n"), "wc reads stdin from a file");
    char *cat_missing[] = { "cat", "/NO/SUCH", 0 };
    n = run_capture("/BIN/CAT.ELF", cat_missing, -1, out, sizeof out, &status);
    check(n == 0 && status == 1, "cat reports a missing file with exit status 1");

    /* a real pipeline between two running programs: echo | wc */
    int p1[2], p2[2];
    check(sys_pipe(p1) == 0 && sys_pipe(p2) == 0, "pipes");
    char *echo3[] = { "echo", "one", "two", "three", 0 };
    int64_t pe = spawn_io("/BIN/ECHO.ELF", echo3, -1, p1[1]);
    int64_t pw = spawn_io("/BIN/WC.ELF", wc_only, p1[0], p2[1]);
    sys_close(p1[0]); sys_close(p1[1]); sys_close(p2[1]);
    n = 0; for (;;) { int64_t r = sys_read(p2[0], out + n, 100); if (r <= 0) break; n += (int)r; }
    out[n] = 0; sys_close(p2[0]);
    check(!strcmp(out, "1 3 14\n"), "echo | wc");
    check_eq(sys_wait(pe, &status), 0, "pipeline: echo"); check_eq(sys_wait(pw, &status), 0, "pipeline: wc");

    /* 30,000 bytes through a 4,096-byte pipe: the writer and reader block on each other many times */
    f = sys_open("/BIG.BIN", CALDERA_O_CREAT | CALDERA_O_WRONLY | CALDERA_O_TRUNC);
    static char chunk[1000];
    for (int block = 0; block < 30; ++block) { for (int i = 0; i < 1000; ++i) chunk[i] = (char)((block * 1000 + i) * 7 + 3); check(write_all((int)f, chunk, 1000) == 0, "write the big file"); }
    sys_close(f);
    check(sys_stat("/BIG.BIN", &st) == 0 && st.size == 30000, "big file size");
    char *cat_big[] = { "cat", "/BIG.BIN", 0 };
    n = run_capture("/BIN/CAT.ELF", cat_big, -1, out, sizeof out, &status);
    int bigok = n == 30000;
    for (int i = 0; bigok && i < 30000; ++i) bigok = out[i] == (char)(i * 7 + 3);
    check(bigok, "30 KB through a pipe, every byte intact");

    /* directories and file management with the utilities */
    char *ls_root[] = { "ls", "/", 0 };
    n = run_capture("/BIN/LS.ELF", ls_root, -1, out, sizeof out, &status);
    check(n > 0 && contains(out, "BIN/\n") && contains(out, "OUT.TXT\n"), "ls /");
    char *ls_bin[] = { "ls", "/BIN", 0 };
    n = run_capture("/BIN/LS.ELF", ls_bin, -1, out, sizeof out, &status);
    check(contains(out, "HELLO.ELF\n") && contains(out, "INIT.ELF\n") && contains(out, "CAT.ELF\n"), "ls /BIN");
    char *ls_l[] = { "ls", "-l", "/BIN", 0 };
    n = run_capture("/BIN/LS.ELF", ls_l, -1, out, sizeof out, &status);
    check(contains(out, "- ") && contains(out, "HELLO.ELF\n"), "ls -l shows file types and sizes");
    char *mk[] = { "mkdir", "/NEWDIR", 0 };
    pid = sys_spawn("/BIN/MKDIR.ELF", mk, 0); check_eq(sys_wait(pid, &status), 0, "mkdir"); check_eq(status, 0, "mkdir status");
    n = run_capture("/BIN/LS.ELF", ls_root, -1, out, sizeof out, &status);
    check(contains(out, "NEWDIR/\n"), "the new directory shows in ls");
    pid = sys_spawn("/BIN/MKDIR.ELF", mk, 0); sys_wait(pid, &status); check(status == 1, "mkdir of an existing directory fails");
    char *cp[] = { "cp", "/OUT.TXT", "/NEWDIR/COPY.TXT", 0 };
    pid = sys_spawn("/BIN/CP.ELF", cp, 0); check_eq(sys_wait(pid, &status), 0, "cp"); check_eq(status, 0, "cp status");
    char *cat_copy[] = { "cat", "/NEWDIR/COPY.TXT", 0 };
    n = run_capture("/BIN/CAT.ELF", cat_copy, -1, out, sizeof out, &status);
    check(!strcmp(out, "alpha beta gamma\n"), "the copy has the same contents");
    char *rm_dir[] = { "rm", "/NEWDIR", 0 };
    pid = sys_spawn("/BIN/RM.ELF", rm_dir, 0); sys_wait(pid, &status); check(status == 1, "rm refuses a non-empty directory");
    char *rm_all[] = { "rm", "/NEWDIR/COPY.TXT", "/NEWDIR", "/OUT.TXT", "/BIG.BIN", 0 };
    pid = sys_spawn("/BIN/RM.ELF", rm_all, 0); check_eq(sys_wait(pid, &status), 0, "rm"); check_eq(status, 0, "rm status");
    n = run_capture("/BIN/LS.ELF", ls_root, -1, out, sizeof out, &status);
    check(!contains(out, "NEWDIR") && !contains(out, "OUT.TXT") && !contains(out, "BIG.BIN"), "everything is removed");
    char *rm_none[] = { "rm", "/GONE", 0 };
    pid = sys_spawn("/BIN/RM.ELF", rm_none, 0); sys_wait(pid, &status); check(status == 1, "rm of a missing file fails");

    /* the shell: a script with variables, quoting, redirection, pipelines, && and ||, builtins and a working directory */
    char *sh_argv[] = { "sh", "/ETC/TEST.SH", "first", "second", 0 };
    static const char expected[] =
        "hello caldera\n"
        "quoted   spaces single $NAME escaped space calderax\n"
        "args 2 first second\n"
        "/SHTEST\n"
        "one two three\nfour five\n"
        "2 5 24\n"
        "2 5 24\n"
        "four five\n"
        "2\n"
        "a.txt\n"
        "after-false\n"
        "after-true\n"
        "status 1\n"
        "status 1\n"
        "1 6 38\n"
        "status 127\n"
        "one two three\n"
        "3 3 20\n"
        "/\n"
        "relative works\n"
        "1 6 38\n"
        "0\n"
        "done\n";
    spawn_caps = CALDERA_CAP_SPAWN;                    /* a shell has to be able to start programs */
    n = run_capture("/BIN/SH.ELF", sh_argv, -1, out, sizeof out, &status);
    spawn_caps = 0;
    if (n != (int)(sizeof expected - 1) || strcmp(out, expected)) { eprintf("--- shell output (%d bytes) ---\n%s--- end ---\n", n, out); }
    check(n == (int)(sizeof expected - 1) && !strcmp(out, expected), "the shell script produced exactly the expected output");
    check_eq(status, 3, "the shell's exit status (exit 3)");
    n = run_capture("/BIN/LS.ELF", ls_root, -1, out, sizeof out, &status);
    check(!contains(out, "SHTEST") && !contains(out, "rel.txt"), "the script cleaned up after itself");
    char *sh_missing[] = { "sh", "/NO/SUCH.SH", 0 };
    pid = sys_spawn("/BIN/SH.ELF", sh_missing, 0); sys_wait(pid, &status); check_eq(status, 127, "sh of a missing script");
    /* a syntax error does not stop the shell: it reports, sets status 2 and carries on with the next line */
    char *sh_c[] = { "sh", 0 };
    int pin[2]; sys_pipe(pin);
    const char *prog = "echo 'unterminated\necho still-running\ncat < \necho end $?\n| echo bad\necho fin\n";
    write_all(pin[1], prog, strlen(prog)); sys_close(pin[1]);
    spawn_caps = CALDERA_CAP_SPAWN;
    n = run_capture("/BIN/SH.ELF", sh_c, pin[0], out, sizeof out, &status); sys_close(pin[0]);
    spawn_caps = 0;
    check(!strcmp(out, "still-running\nend 2\nfin\n"), "the shell survives syntax errors and keeps going");

    /* an interactive shell reading the keyboard: the kernel's test typist types lines into the console while this shell reads stdin */
    char *sh_i[] = { "sh", "-i", 0 };
    spawn_caps = CALDERA_CAP_SPAWN;
    n = run_capture("/BIN/SH.ELF", sh_i, -1, out, sizeof out, &status);
    check(!strcmp(out, "abc\n"), "an interactive shell runs what is typed at the console (with backspace editing)");
    check_eq(status, 4, "interactive shell exit status");
    n = run_capture("/BIN/SH.ELF", sh_i, -1, out, sizeof out, &status);
    spawn_caps = 0;
    check_eq(status, 1, "Ctrl-D at an empty prompt ends the interactive shell with the last status");

    /* more utilities, driven through the shell: sort (plain, reversed, numeric, unique), uniq -c, tail, tee, touch, mv */
    {
        int q[2]; sys_pipe(q);
        const char *prog =
            "mkdir UT\ncd UT\n"
            "echo pear > f.txt\necho apple >> f.txt\necho fig >> f.txt\necho apple >> f.txt\n"
            "sort f.txt\necho --\nsort -r f.txt\necho --\nsort -u f.txt\necho --\n"
            "echo 10 > n.txt\necho 9 >> n.txt\necho 100 >> n.txt\nsort -n n.txt\necho --\nsort n.txt\necho --\n"
            "sort f.txt | uniq -c\necho --\ntail -n 2 f.txt\necho --\n"
            "echo teed | tee t1.txt | wc\ncat t1.txt\n"
            "touch e.txt\nls | sort\n"
            "mv f.txt g.txt\ncat g.txt | head -n 1\ncat f.txt\necho st=$?\n"
            "rm e.txt g.txt n.txt t1.txt\ncd ..\nrm UT\nls\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_u[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_u, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(contains(out, "apple\napple\nfig\npear\n--\npear\nfig\napple\napple\n--\napple\nfig\npear\n--\n9\n10\n100\n--\n10\n100\n9\n--\n"), "sort, sort -r, sort -u, sort -n");
        check(contains(out, "      2 apple\n      1 fig\n      1 pear\n--\nfig\napple\n--\n"), "uniq -c and tail -n");
        check(contains(out, "teed\n"), "tee wrote the file and passed the data on");
        check(contains(out, "e.txt\nf.txt\nn.txt\nt1.txt\n"), "touch created an empty file");
        check(contains(out, "pear\nst="), "mv moved the contents");
        check(!contains(out, "st=0"), "mv removed the source");
    }

    /* shell control flow: if/elif/else, while, for, nesting, break/continue, test, let */
    {
        int q[2]; sys_pipe(q);
        const char *prog =
            "if true; then echo one; fi\n"
            "if false; then echo NO; elif [ 1 -eq 1 ]; then echo two; else echo NO; fi\n"
            "if [ a = b ]\nthen\n  echo NO\nelse\n  echo three\nfi\n"
            "if false; then echo NO; fi; echo s=$?\n"
            "i=0\nwhile [ $i -lt 3 ]\ndo\n  echo i=$i\n  let i=$i+1\ndone\n"
            "for x in a 'b c' d; do echo $x; done\n"
            "for n in 1 2 3 4 5 6; do\n  if [ $n -eq 2 ]; then continue; fi\n  if [ $n -eq 5 ]; then break; fi\n  echo n=$n\ndone\n"
            "for a in x y; do for b in 1 2; do if [ $b = 2 ]; then break; fi; echo $a$b; done; done\n"
            "for a in p q; do for b in 1 2; do [ $b = 1 ] && continue 2; echo NO; done; done; echo nested-continue\n"
            "let t=7*6-2\necho t=$t\nlet z=7/0\necho z=$?\n"
            "[ -d / ] && echo dir\n[ -f /nonexistent ] || echo nofile\n[ ! -e /nonexistent ] && echo negated\n"
            "if true # a comment; echo NO\nthen echo commented; fi\n"
            "if true; then echo 'a;b'; fi\n"
            "false\nif true; then :; fi; echo after=$?\n"
            "if true\nthen\necho never-closed\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_c2[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_c2, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(!strcmp(out, "one\ntwo\nthree\ns=0\ni=0\ni=1\ni=2\na\nb c\nd\nn=1\nn=3\nn=4\nx1\ny1\nnested-continue\nt=40\nz=1\ndir\nnofile\nnegated\ncommented\na;b\nafter=0\n"), "shell control flow");
        check_eq(status, 2, "an unclosed if at end of input is a syntax error");
    }

    /* find, tr, cut, seq, basename, dirname */
    {
        int q[2]; sys_pipe(q);
        const char *prog =
            "mkdir FT\ncd FT\nmkdir sub\ntouch a.txt b.log\necho x > sub/c.txt\ncd ..\n"
            "find FT | sort\necho --\nfind FT -name '*.txt' | sort\necho --\nfind FT -type d | sort\necho --\nfind FT -type f -name 'B.?og'\necho --\n"
            "echo Hello World | tr a-z A-Z\necho Hello World | tr -d lo\necho a,b,c | tr , '\\n' | wc\necho aaa | tr a xy\n"
            "echo one:two:three | cut -d : -f 2\necho one:two:three | cut -d : -f 3,1\necho nodelim | cut -d : -f 2\n"
            "seq 3\nseq 2 4\nseq 10 -5 0\n"
            "basename /usr/lib/file.txt\nbasename /usr/lib/file.txt .txt\nbasename /usr/lib/\ndirname /usr/lib/file.txt\ndirname file.txt\ndirname /file\n"
            "rm FT/sub/c.txt FT/sub FT/a.txt FT/b.log FT\nfind FT\necho st=$?\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_f[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_f, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(!strcmp(out, "FT\nFT/a.txt\nFT/b.log\nFT/sub\nFT/sub/c.txt\n--\nFT/a.txt\nFT/sub/c.txt\n--\nFT\nFT/sub\n--\nFT/b.log\n--\n"
                           "HELLO WORLD\nHe Wrd\n3 3 6\nxxx\n"
                           "two\nthree:one\nnodelim\n1\n2\n3\n2\n3\n4\n10\n5\n0\n"
                           "file.txt\nfile\nlib\n/usr/lib\n.\n/\nst=1\n"), "find, tr, cut, seq, basename, dirname");
    }

    /* command substitution and globbing */
    {
        int q[2]; sys_pipe(q);
        const char *prog =
            "echo $(echo hi there)\nX=$(echo val)\necho $X\necho $(echo $(echo deep))\necho \"[$(echo a  b)]\"\necho '$(echo no)'\n"
            "for n in $(seq 3); do echo n$n; done\necho start$(echo mid)end\necho \"[$(echo)]\"\n"
            "echo $(false) ok\nY=$(cat /ETC/TEST.SH | head -n 1 | cut -d ' ' -f 1)\necho $Y\nls /CSUB0.TMP\n"
            "mkdir GT\ncd GT\ntouch g1.c g2.c h.c k.txt\necho g*\necho *.c\necho '*.c'\necho nomatch*\necho ?.txt\necho *.c *.txt\nls | wc\ncd ..\n"
            "echo GT/*.c\nrm GT/g1.c GT/g2.c GT/h.c GT/k.txt GT\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_g[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_g, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(!strcmp(out, "hi there\nval\ndeep\n[a b]\n$(echo no)\nn1\nn2\nn3\nstartmidend\n[]\nok\n#\ng1.c g2.c\ng1.c g2.c h.c\n*.c\nnomatch*\nk.txt\ng1.c g2.c h.c k.txt\n4 4 20\nGT/g1.c GT/g2.c GT/h.c\n"), "command substitution and globbing");
    }

    /* sed */
    {
        int q[2]; sys_pipe(q);
        const char *prog =
            "echo hello world | sed s/o/0/\necho hello world | sed s/o/0/g\necho hello | sed 's/l*/X/'\necho hello | sed 's/^h/H/'\necho end | sed 's/d$/D/'\n"
            "echo hello world | sed 's/[aeiou]/_/g'\necho hello world | sed 's/wor/[&]/'\necho a.b | sed 's/a\\.b/dot/'\necho aXb | sed 's/X*/-/g'\n"
            "echo one > ST.txt\necho two >> ST.txt\necho three >> ST.txt\necho four >> ST.txt\necho five >> ST.txt\n"
            "sed -n 2,3p ST.txt\necho --\nsed 2d ST.txt\necho --\nsed '$d' ST.txt\necho --\nsed -n '$p' ST.txt\necho --\nsed -n /thr/p ST.txt\necho --\n"
            "sed 's/e$/E/' ST.txt | tail -n 2\nsed -n 4p ST.txt\nsed 1p ST.txt | head -n 2\nsed 'bogus' ST.txt\necho st=$?\nrm ST.txt\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_s[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_s, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(!strcmp(out, "hell0 world\nhell0 w0rld\nXhello\nHello\nenD\nh_ll_ w_rld\nhello [wor]ld\ndot\n-a-b-\n"
                           "two\nthree\n--\none\nthree\nfour\nfive\n--\none\ntwo\nthree\nfour\n--\nfive\n--\nthree\n--\n"
                           "four\nfivE\nfour\none\none\nst=2\n"), "sed");
    }

    /* rename, timestamps, ps and sysinfo */
    {
        caldera_clock_info now; check(sys_clock_get(&now) == 0, "clock for stamps");
        int64_t f = sys_open("/RNTEST.TXT", CALDERA_O_RDWR | CALDERA_O_CREAT | CALDERA_O_TRUNC); check(f >= 0, "rename test file");
        write_all((int)f, "hello", 5);
        caldera_user_stat st; check(sys_stat("/RNTEST.TXT", &st) == 0 && st.size == 5, "stat before rename");
        int64_t t = (int64_t)now.seconds;
        check(st.mtime >= t - 10 && st.mtime <= t + 10 && st.ctime >= t - 10 && st.ctime <= t + 10, "a new file is stamped with the wall clock (UTC)");
        check(sys_mkdir("/RNDIR") == 0, "mkdir RNDIR");
        check(sys_rename("/RNTEST.TXT", "/RNDIR/a much longer name.txt", 0) == 0, "rename into a directory with a long name");
        check(sys_stat("/RNTEST.TXT", &st) < 0, "old name gone");
        caldera_user_stat st2; check(sys_stat("/RNDIR/a much longer name.txt", &st2) == 0 && st2.size == 5, "same size after the move");
        write_all((int)f, "!", 1);                                                  /* the open descriptor follows the file */
        sys_lseek((int)f, 0, CALDERA_SEEK_SET);
        char b[16]; int64_t n = sys_read((int)f, b, sizeof b); check(n == 6 && !memcmp(b, "hello!", 6), "descriptor still reads and writes the moved file");
        sys_close((int)f);
        int64_t g = sys_open("/RNOTHER.TXT", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); sys_close((int)g);
        check(sys_rename("/RNOTHER.TXT", "/RNDIR/a much longer name.txt", 0) == CALDERA_E_EXIST, "rename onto an existing file is refused");
        check(sys_rename("/RNOTHER.TXT", "/RNDIR/a much longer name.txt", CALDERA_RENAME_REPLACE) == 0, "rename with the replace flag");
        check(sys_stat("/RNDIR/a much longer name.txt", &st2) == 0 && st2.size == 0, "the replacing file won");
        check(sys_rename("/RNDIR", "/RNDIR/inside", 0) < 0, "a directory cannot move into itself");
        check(sys_rename("/NOPE", "/NOPE2", 0) == CALDERA_E_NOENT, "rename of a missing file");
        check(sys_unlink("/RNDIR/a much longer name.txt") == 0 && sys_unlink("/RNDIR") == 0, "remove the rename test files");
        int q[2]; sys_pipe(q);
        const char *prog = "echo data > MVA.TXT\nmv MVA.TXT MVB.TXT\ncat MVB.TXT\ncat MVA.TXT\necho st=$?\nmkdir MVD\nmv MVB.TXT MVD\nls MVD\nmv MVD MVE\nls MVE\n"
                           "ls -l MVE | cut -d ' ' -f 1\nrm MVE/MVB.TXT MVE\nps | grep -c SH.ELF\nsysinfo | head -n 1\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_r[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_r, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(!strcmp(out, "data\nst=1\nMVB.TXT\nMVB.TXT\n-\n1\nabi 3 (syscalls up to 48)\n"), "mv, ls -l, ps and sysinfo through the shell");
        caldera_sysinfo si; check(sys_sysinfo(&si) == 0 && si.abi_version == CALDERA_ABI_VERSION && si.mem_total > 1000000 && si.mem_free < si.mem_total && si.procs_used >= 1 && si.uptime_ms > 0, "sysinfo");
        caldera_procinfo pi; int found = 0; for (uint64_t i = 0; sys_procinfo(i, &pi) == 1 && i < 64; ++i) if (!strcmp(pi.name, "INIT.ELF") || !strcmp(pi.name, "init.elf") || pi.pid == (uint32_t)sys_getpid()) { found = 1; check(pi.state == 1 && pi.mem_bytes > 0, "procinfo of init"); }
        check(found, "init is in the process list");
    }

    /* time and sleep: the clock never goes backwards and sleep really waits (checked with generous bounds: the host may be busy) */
    {
        int64_t t0 = sys_time(); check(t0 >= 0, "time syscall");
        char *sl[] = { "sleep", "120ms", 0 };
        int64_t pid = sys_spawn("/BIN/SLEEP.ELF", sl, 0); check(pid > 0, "spawn sleep");
        sys_wait(pid, &status);
        int64_t t1 = sys_time();
        check(t1 - t0 >= 120, "sleep 120ms waited at least 120 ms");
        check(t1 - t0 < 5000, "sleep 120ms did not wait absurdly long");
        check_eq(sys_sleep(3600001), CALDERA_E_INVAL, "sleep rejects more than an hour");
        char *bad[] = { "sleep", "abc", 0 };
        pid = sys_spawn("/BIN/SLEEP.ELF", bad, 0); sys_wait(pid, &status); check_eq(status, 2, "sleep rejects a non-number");
        char *up[] = { "uptime", 0 };
        int r = run_capture("/BIN/UPTIME.ELF", up, -1, out, sizeof out, &status);
        check(r > 6 && !strncmp(out, "up ", 3) && status == 0, "uptime prints the clock");
    }

    /* diff */
    {
        int q[2]; sys_pipe(q);
        const char *prog =
            "echo a > D1\necho b >> D1\necho c >> D1\necho d >> D1\n"
            "echo a > D2\necho X >> D2\necho c >> D2\necho d >> D2\necho e >> D2\n"
            "diff D1 D2\necho st=$?\ndiff D1 D1\necho st=$?\n"
            "echo 1 > D3\necho 2 >> D3\necho 3 >> D3\necho 1 > D4\necho 3 >> D4\ndiff D3 D4\ndiff D4 D3\ndiff D1 NOSUCH\necho st=$?\n"
            "rm D1 D2 D3 D4\n";
        write_all(q[1], prog, strlen(prog)); sys_close(q[1]);
        char *sh_d[] = { "sh", 0 };
        spawn_caps = CALDERA_CAP_SPAWN;
        run_capture("/BIN/SH.ELF", sh_d, q[0], out, sizeof out, &status); sys_close(q[0]);
        spawn_caps = 0;
        check(!strcmp(out, "2c2\n< b\n---\n> X\n4a5\n> e\nst=1\nst=0\n2d1\n< 2\n1a2\n> 2\nst=2\n"), "diff");
    }

    /* sockets: permission and argument checks always run; the echo checks run when the host test servers are there */
    {
        int64_t u = sys_socket(CALDERA_SOCK_UDP);
        if (u == CALDERA_E_NONET) printf("init: sockets: no network device in this boot, skipped\n");
        else {
            check(u >= 0, "udp socket");
            char *nc_args[] = { "nc", "10.0.2.2", "18080", 0 };
            spawn_caps = 0;
            int64_t pid = sys_spawn("/BIN/NC.ELF", nc_args, 0); sys_wait(pid, &status);
            check_eq(status, 3, "a program without the network right cannot make a socket");
            check_eq(sys_socket(99), CALDERA_E_INVAL, "unknown socket type");
            int64_t t = sys_socket(CALDERA_SOCK_TCP);
            check(t >= 0, "tcp socket");
            check_eq(sys_bind((int)t, 5000), CALDERA_E_INVAL, "bind on a TCP socket");
            check_eq(sys_connect((int)u, 0x0A000202u, 80), CALDERA_E_INVAL, "connect on a UDP socket");
            check_eq(sys_bind((int)u, 0), CALDERA_E_INVAL, "bind to port 0");
            check_eq(sys_bind(0, 5000), CALDERA_E_BADHANDLE, "bind on the console");
            check_eq(sys_bind(14, 5000), CALDERA_E_BADHANDLE, "bind on a closed descriptor");
            char big[1500]; memset(big, 'x', sizeof big);
            check_eq(sys_sendto((int)u, big, 1473, 0x0A000202u, 18081), CALDERA_E_INVAL, "a datagram over 1472 bytes");
            check_eq(sys_sendto((int)u, (void *)0x10, 4, 0x0A000202u, 18081), CALDERA_E_FAULT, "sendto from an unmapped buffer");
            check_eq(sys_read((int)t, big, 10), CALDERA_E_INVAL, "read on an unconnected TCP socket");
            sys_close((int)t);
            /* a receive with nothing coming times out, and not early */
            int64_t port_ok = sys_bind((int)u, 5555);
            check_eq(port_ok, 0, "bind udp 5555");
            sys_socktimeout((int)u, 300);
            int64_t a = sys_time();
            check_eq(sys_recvfrom((int)u, big, sizeof big, 0), CALDERA_E_TIMEDOUT, "recvfrom times out");
            int64_t waited = sys_time() - a;
            if (!(waited >= 300 && waited < 3000)) printf("init: recvfrom waited %d ms\n", (int)waited);
            check(waited >= 300 && waited < 3000, "the timeout was about 300 ms");
            /* UDP echo from the host server */
            caldera_sockaddr from = {0, 0};
            sys_socktimeout((int)u, 1500);
            int64_t sent = sys_sendto((int)u, "caldera-udp", 11, 0x0A000202u, 18081);
            check_eq(sent, 11, "sendto");
            caldera_pollfd upf = { (int)u, CALDERA_POLLIN | CALDERA_POLLOUT, 0 };
            int64_t upr = sys_poll(&upf, 1, 1500);                               /* a UDP socket is writable at once and readable when the echo arrives */
            check((upr == 1 && upf.revents == CALDERA_POLLOUT) || (upr == 1 && upf.revents == (CALDERA_POLLIN | CALDERA_POLLOUT)), "poll on a udp socket");
            if (upr == 1 && !(upf.revents & CALDERA_POLLIN)) { upf.events = CALDERA_POLLIN; upr = sys_poll(&upf, 1, 1500); check(upr == 0 || (upr == 1 && upf.revents == CALDERA_POLLIN), "poll waits for the udp echo"); }
            int64_t got = sys_recvfrom((int)u, big, sizeof big, &from);
            if (got == CALDERA_E_TIMEDOUT) printf("init: sockets: no host echo server, udp echo skipped\n");
            else { check_eq(got, 11, "udp echo length"); check(got == 11 && !memcmp(big, "caldera-udp", 11) && from.ip == 0x0A000202u && from.port == 18081, "udp echo contents and source"); if (!fails) printf("init: sockets: udp echo ok\n"); }
            sys_close((int)u);
            /* TCP echo */
            int servers_up = 0;
            int64_t c = sys_socket(CALDERA_SOCK_TCP);
            int64_t cr = sys_connect((int)c, 0x0A000202u, 18080);
            if (cr != 0) { printf("init: sockets: no host tcp server (connect error %d), tcp echo skipped\n", (int)cr); sys_close((int)c); }
            else {
                char banner[24]; int have = 0; const char *want = "CALDERA-HOST-SERVER\n";
                while (have < 20) { int64_t r = sys_read((int)c, banner + have, 20 - have); if (r <= 0) break; have += (int)r; }
                check(have == 20 && !memcmp(banner, want, 20), "tcp banner");
                static char pat[5000], back[5000];
                for (int i = 0; i < 5000; ++i) pat[i] = (char)(i * 31 + (i >> 8));
                int off = 0;
                while (off < 5000) { int64_t w = sys_write((int)c, pat + off, 5000 - off); if (w <= 0) break; off += (int)w; }
                check_eq(off, 5000, "tcp send");
                { caldera_pollfd cp = { (int)c, CALDERA_POLLIN | CALDERA_POLLOUT, 0 };
                  check(sys_poll(&cp, 1, 3000) == 1 && (cp.revents & CALDERA_POLLOUT), "poll: a connected tcp socket is writable");
                  cp.events = CALDERA_POLLIN; cp.revents = 0;
                  check(sys_poll(&cp, 1, 5000) == 1 && cp.revents == CALDERA_POLLIN, "poll: the tcp echo makes the socket readable"); }
                int rx = 0;
                while (rx < 5000) { int64_t r = sys_read((int)c, back + rx, 5000 - rx); if (r <= 0) break; rx += (int)r; }
                check_eq(rx, 5000, "tcp receive");
                check(rx == 5000 && !memcmp(pat, back, 5000), "tcp echo is byte-exact");
                sys_close((int)c);
                servers_up = 1;
                if (!fails) printf("init: sockets: tcp echo ok\n");
            }
            /* a closed port is refused, not hung */
            c = sys_socket(CALDERA_SOCK_TCP);
            int64_t refused = sys_connect((int)c, 0x0A000202u, 1);
            check(refused == CALDERA_E_CONNREFUSED || refused == CALDERA_E_TIMEDOUT, "connecting to a closed port fails");
            sys_close((int)c);
            /* an HTTP client built on those sockets, against the host's test web server */
            if (servers_up) {
                spawn_caps = CALDERA_CAP_NET;
                char *f1[] = { "fetch", "http://10.0.2.2:18082/hello", 0 };
                int r1 = run_capture("/BIN/FETCH.ELF", f1, -1, out, sizeof out, &status);
                check(status == 0 && r1 == 35 && !strcmp(out, "Hello from the Caldera host server\n"), "fetch a small page");
                char *f2[] = { "fetch", "http://10.0.2.2:18082/chunked", 0 };
                r1 = run_capture("/BIN/FETCH.ELF", f2, -1, out, sizeof out, &status);
                int ok2 = status == 0 && r1 == 3023 && !memcmp(out, "chunk-one|chunk-two|", 20) && !memcmp(out + 3020, "end", 3);
                for (int k = 20; ok2 && k < 3020; ++k) ok2 = out[k] == 'x';
                check(ok2, "fetch a chunked page");
                char *f3[] = { "fetch", "-o", "BIG.TMP", "http://10.0.2.2:18082/big", 0 };
                pid = sys_spawn_with("/BIN/FETCH.ELF", f3, CALDERA_CAP_NET); sys_wait(pid, &status);
                check_eq(status, 0, "fetch a 100 KB page into a file");
                int64_t bf = sys_open("BIG.TMP", CALDERA_O_RDONLY); int good = bf >= 0; int total = 0;
                static unsigned char chunk[4096];
                while (good) { int64_t r = sys_read((int)bf, chunk, sizeof chunk); if (r <= 0) break; for (int k = 0; k < r; ++k) if (chunk[k] != (unsigned char)((total + k) * 7 + ((total + k) >> 8))) good = 0; total += (int)r; }
                if (bf >= 0) sys_close((int)bf);
                check(good && total == 100000, "the downloaded file is byte-exact");
                sys_unlink("BIG.TMP");
                char *f4[] = { "fetch", "http://10.0.2.2:18082/missing", 0 };
                r1 = run_capture("/BIN/FETCH.ELF", f4, -1, out, sizeof out, &status);
                check(status == 1 && r1 == 13, "a 404 is a failure status but the body still arrives");
                char *f5[] = { "fetch", "https://10.0.2.2/", 0 };
                pid = sys_spawn_with("/BIN/FETCH.ELF", f5, CALDERA_CAP_NET); sys_wait(pid, &status);
                check_eq(status, 1, "https without a trust store is refused (nothing can be verified)");
                char *f6[] = { "fetch", "http://10.0.2.2:18082/hello", 0 };
                pid = sys_spawn("/BIN/FETCH.ELF", f6, 0); sys_wait(pid, &status);
                check_eq(status, 3, "fetch without the network right");
                spawn_caps = 0;
                if (!fails) printf("init: sockets: http fetch ok\n");
            }
            /* a web server, only when the test harness asks for one (it needs a client outside the guest): see tools/test-httpd.sh */
            { caldera_user_stat hst;
              if (sys_stat("/ETC/HTTPD.ON", &hst) == 0) {
                  char *hd[] = { "httpd", "-q", "8080", "/", 0 };
                  int64_t hp = sys_spawn("/BIN/HTTPD.ELF", hd, CALDERA_CAP_NET);
                  check(hp > 0, "start httpd");
                  if (hp > 0) { sys_wait(hp, &status); check_eq(status, 0, "httpd ran and stopped normally"); }
              } }
            /* a kernel update through `update` (staged into the inactive boot slot), only when the harness asks: tools/test-kernel-update.sh */
            { caldera_user_stat ku;
              if (sys_stat("/ETC/KUPDATE.ON", &ku) == 0) {
                  char *ua[] = { "update", "apply", 0 };
                  int64_t up = sys_spawn("/BIN/UPDATE.ELF", ua, CALDERA_CAP_NET | CALDERA_CAP_SPAWN | CALDERA_CAP_BOOT); sys_wait(up, &status);
                  check_eq(status, 0, "update apply stages the new kernel");
                  if (!fails) printf("init: kernel update staged\n");
              } }
            /* NTP against host-side test servers, only when the harness asks: tools/test-clock.sh */
            { caldera_user_stat nt;
              if (sys_stat("/ETC/NTP.ON", &nt) == 0) {
                  uint64_t nc = CALDERA_CAP_NET | CALDERA_CAP_TIME;
                  char *n1[] = { "ntp", "-s", "-p", "12300", "10.0.2.2", 0 }; int64_t np = sys_spawn("/BIN/NTP.ELF", n1, nc); sys_wait(np, &status); check_eq(status, 0, "ntp -s sets the clock from a good server");
                  caldera_clock_info ci; sys_clock_get(&ci); check(ci.source == 2, "the clock's source is now ntp");
                  printf("init: ntp clock unix=%d source=%d\n", (int)ci.seconds, (int)ci.source);
                  char *n2[] = { "ntp", "-s", "-p", "12301", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", n2, nc); sys_wait(np, &status); check_eq(status, 1, "a reply that does not echo our nonce is rejected");
                  char *n3[] = { "ntp", "-s", "-p", "12302", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", n3, nc); sys_wait(np, &status); check_eq(status, 1, "a stratum 0 (kiss of death) reply is rejected");
                  char *n4[] = { "ntp", "-s", "-p", "12304", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", n4, nc); sys_wait(np, &status); check_eq(status, 1, "a server that is not listening gives no time");
                  caldera_clock_info c3; sys_clock_get(&c3); check(c3.seconds >= ci.seconds && c3.seconds < ci.seconds + 60 && c3.source == 2, "rejected replies did not change the clock");
                  char *n5[] = { "ntp", "-s", "-p", "12300", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", n5, CALDERA_CAP_NET); sys_wait(np, &status); check_eq(status, 3, "ntp -s without the TIME right is refused");
                  if (!fails) printf("init: ntp ok\n");
              } }
            /* IPv6 from user space (ping6, UDP over IPv6 sockets, a DNS query over IPv6), only when the harness asks: tools/test-ipv6.sh */
            { caldera_user_stat n6;
              if (sys_stat("/ETC/NET6.ON", &n6) == 0) {
                  spawn_caps = CALDERA_CAP_NET; int got_addr = 0;
                  for (int tries = 0; tries < 40 && !got_addr; ++tries) { char *a0[] = { "ping6", 0 }; int dn = run_capture("/BIN/PING6.ELF", a0, -1, out, sizeof out, &status); if (dn > 0 && contains(out, "global     fec0:")) got_addr = 1; else sys_sleep(250); }
                  check(got_addr, "ping6: the router advertisement gave the system a global IPv6 address");
                  char *a1[] = { "ping6", "-c", "2", "fec0::2", 0 }; int dn = run_capture("/BIN/PING6.ELF", a1, -1, out, sizeof out, &status);
                  check(status == 0 && dn > 0 && contains(out, "reply from fec0::2: time="), "ping6 reaches the gateway fec0::2 over ICMPv6");
                  printf("init: ping6 output: %s", out);
                  char *a2[] = { "ping6", "-c", "1", "fec0::dead", 0 }; dn = run_capture("/BIN/PING6.ELF", a2, -1, out, sizeof out, &status);
                  check(status == 1 && contains(out, "no reply from fec0::dead"), "ping6 to an address nobody has gets no reply (exit 1)");
                  char *a3[] = { "ping6", "not-an-address", 0 }; run_capture("/BIN/PING6.ELF", a3, -1, out, sizeof out, &status); check_eq(status, 2, "ping6 refuses a malformed address");
                  char *a4[] = { "ping6", "-c", "1", "fec0::2", 0 }; spawn_caps = 0; run_capture("/BIN/PING6.ELF", a4, -1, out, sizeof out, &status); check_eq(status, 3, "ping6 without the network right is refused"); spawn_caps = CALDERA_CAP_NET;
                  char *a5[] = { "host", "-6", "example.com", 0 }; dn = run_capture("/BIN/HOST.ELF", a5, -1, out, sizeof out, &status);
                  check(status == 0 && contains(out, "example.com has address ") && contains(out, "(asked over IPv6)"), "host -6: a DNS query over IPv6 (to QEMU's resolver at fec0::3, which asks the host's resolver: needs internet) is answered");
                  printf("init: host -6 status %d bytes %d output: %s", (int)status, dn, out);
                  /* UDP over IPv6 to a Python echo server on the host (reached as fec0::2) */
                  int64_t fd6 = sys_socket(CALDERA_SOCK_UDP6); check(fd6 >= 0, "an IPv6 UDP socket");
                  if (fd6 >= 0) {
                      sys_socktimeout((int)fd6, 2000); caldera_sockaddr6 to; for (int i = 0; i < 16; ++i) to.ip[i] = 0; to.ip[0] = 0xFE; to.ip[1] = 0xC0; to.ip[15] = 2; to.port = 18650;
                      int good = 0; for (int k = 0; k < 5; ++k) {
                          char msg[24]; for (int i = 0; i < 20; ++i) msg[i] = (char)('a' + (i + k) % 26);
                          int64_t sr = sys_sendto6((int)fd6, msg, 20, &to); char back[64]; caldera_sockaddr6 from; int64_t rr = sys_recvfrom6((int)fd6, back, sizeof back, &from);
                          if (sr == 20 && rr == 20 && !memcmp(back, msg, 20) && from.port == 18650 && from.ip[15] == 2) ++good;
                      }
                      check_eq(good, 5, "five IPv6 UDP datagrams are echoed back intact by the host");
                      sys_close((int)fd6);
                  }
                  { int64_t tfd = sys_socket(CALDERA_SOCK_TCP); check(tfd >= 0, "a TCP socket for IPv6");
                    if (tfd >= 0) {
                        sys_socktimeout((int)tfd, 3000); caldera_sockaddr6 ta; for (int i = 0; i < 16; ++i) ta.ip[i] = 0; ta.ip[0] = 0xFE; ta.ip[1] = 0xC0; ta.ip[15] = 2; ta.port = 18651;
                        int64_t cr = sys_connect6((int)tfd, &ta); check_eq(cr, 0, "TCP over IPv6: the three-way handshake with a Python server on the host (fec0::2)");
                        if (cr == 0) {
                            static char big[3000], back[3100]; for (int i = 0; i < 3000; ++i) big[i] = (char)('A' + (i * 7 + (i >> 5)) % 26);
                            int sent = 0; while (sent < 3000) { int64_t w = sys_write((int)tfd, big + sent, (uint64_t)(3000 - sent)); if (w <= 0) break; sent += (int)w; }
                            int got = 0; while (got < 3000) { int64_t r = sys_read((int)tfd, back + got, (uint64_t)(3100 - got)); if (r <= 0) break; got += (int)r; }
                            check(sent == 3000 && got == 3000 && !memcmp(big, back, 3000), "TCP over IPv6: 3000 bytes sent and echoed back intact across several segments");
                        }
                        sys_close((int)tfd);
                    }
                    int64_t rfd = sys_socket(CALDERA_SOCK_TCP); caldera_sockaddr6 refused; for (int i = 0; i < 16; ++i) refused.ip[i] = 0; refused.ip[0] = 0xFE; refused.ip[1] = 0xC0; refused.ip[15] = 2; refused.port = 18652;
                    if (rfd >= 0) { sys_socktimeout((int)rfd, 3000); int64_t rr = sys_connect6((int)rfd, &refused); check(rr < 0, "TCP over IPv6 to a port nobody listens on is refused"); sys_close((int)rfd); } }
                  { char *h6[] = { "host", "-a", "example.com", 0 }; int hn = run_capture("/BIN/HOST.ELF", h6, -1, out, sizeof out, &status);
                    check(status == 0 && hn > 0 && contains(out, "example.com has IPv6 address 2"), "host -a: an AAAA record from QEMU's resolver (needs internet)"); printf("init: host -a output: %s", out);
                    char *f6[] = { "fetch", "http://[fec0::2]:18653/hello", 0 }; hn = run_capture("/BIN/FETCH.ELF", f6, -1, out, sizeof out, &status);
                    check(status == 0 && hn == 22 && !memcmp(out, "hello over ipv6 http!\n", 22), "fetch http://[fec0::2]:PORT/ fetches a page over TCP/IPv6 from a Python HTTP server on the host");
                    char *f7[] = { "fetch", "https://[fec0::2]:18653/hello", 0 }; run_capture("/BIN/FETCH.ELF", f7, -1, out, sizeof out, &status); check_eq(status, 2, "https to an IPv6 literal is refused (certificates are checked by name)");
                    char *f8[] = { "fetch", "http://[not-an-address]/x", 0 }; run_capture("/BIN/FETCH.ELF", f8, -1, out, sizeof out, &status); check_eq(status, 2, "a malformed IPv6 literal is refused"); }
                  spawn_caps = 0;
                  if (!fails) printf("init: ipv6 ok\n");
              } }
            /* Time zones, leap seconds, slewing and authenticated NTP, only when the harness asks: tools/test-time.sh (it starts the NTP servers and compares what is printed here with Python) */
            { caldera_user_stat tmk;
              if (sys_stat("/ETC/TIME.ON", &tmk) == 0) {
                  uint64_t tc = CALDERA_CAP_NET | CALDERA_CAP_TIME;
                  /* -- zones: every "ZONE UNIX" line of /ETC/ZTEST.TXT is looked up through the real kernel path (tz, then date -d @UNIX); the host compares the answers with Python's zoneinfo -- */
                  { static char zt[6000]; int64_t zf = sys_open("/ETC/ZTEST.TXT", CALDERA_O_RDONLY); int zn = 0;
                    if (zf >= 0) { int64_t r; while (zn < (int)sizeof zt - 1 && (r = sys_read(zf, zt + zn, (uint64_t)((int)sizeof zt - 1 - zn))) > 0) zn += (int)r; sys_close(zf); }
                    zt[zn] = 0; int lines = 0;
                    for (char *ln = zt; *ln;) {
                        char *eol = ln; while (*eol && *eol != '\n') ++eol; char had = *eol; *eol = 0;
                        char *sp = ln; while (*sp && *sp != ' ') ++sp;
                        if (*sp) { *sp = 0; char *name = ln, *unixs = sp + 1; char at[24]; at[0] = '@'; int ai = 0; while (unixs[ai] && ai < 20) { at[1 + ai] = unixs[ai]; ++ai; } at[1 + ai] = 0;
                            char *za[] = { "tz", name, 0 }; int64_t zp = sys_spawn("/BIN/TZ.ELF", za, CALDERA_CAP_TIME); int64_t zs = -1; if (zp > 0) sys_wait(zp, &zs);
                            char *da[] = { "date", "-d", at, 0 }; spawn_caps = 0; int dn = run_capture("/BIN/DATE.ELF", da, -1, out, sizeof out, &status);
                            if (zs != 0 || dn <= 0) { ++fails; eprintf("init: FAILED: zone lookup %s %s (tz status %d)\n", name, unixs, (int)zs); }
                            else printf("init: ztest %s %s => %s", name, unixs, out);
                            ++lines; }
                        ln = had ? eol + 1 : eol;
                    }
                    check(lines > 0, "the zone test list was read"); }
                  /* -- zone errors -- */
                  { char *e1[] = { "tz", "Nowhere/Land", 0 }; int64_t ep = sys_spawn("/BIN/TZ.ELF", e1, CALDERA_CAP_TIME); sys_wait(ep, &status); check_eq(status, 1, "an unknown zone is refused");
                    char *e2[] = { "tz", "../ETC/TZ", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e2, CALDERA_CAP_TIME); sys_wait(ep, &status); check_eq(status, 2, "a zone name with .. is refused");
                    char *e3[] = { "tz", "Asia/Tokyo", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e3, 0); sys_wait(ep, &status); check_eq(status, 3, "tz without the TIME right is refused");
                    char *e4[] = { "tz", "Europe/Paris", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e4, CALDERA_CAP_TIME); sys_wait(ep, &status); check_eq(status, 0, "switch to Europe/Paris");
                    { int64_t bf = sys_open("/ETC/ZONEINFO/BADZONE", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (bf >= 0) { write_all((int)bf, "TZif2 this is not a time zone file at all, only garbage that looks like a header", 78); sys_close(bf); } }
                    char *e5[] = { "tz", "BADZONE", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e5, CALDERA_CAP_TIME); sys_wait(ep, &status); check_eq(status, 1, "a corrupt zone file is refused");
                    char *d9[] = { "date", "-d", "@1700000000", 0 }; spawn_caps = 0; int dn = run_capture("/BIN/DATE.ELF", d9, -1, out, sizeof out, &status);
                    check(dn > 0 && contains(out, "CET"), "after the refusal the previous zone (Paris) is still in force");
                    sys_unlink("/ETC/ZONEINFO/BADZONE");
                    char *e6[] = { "tz", "Asia/Kolkata", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e6, CALDERA_CAP_TIME); sys_wait(ep, &status);
                    char *e7[] = { "tz", "UTC", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e7, CALDERA_CAP_TIME); sys_wait(ep, &status);      /* a switch to UTC records "UTC" in /ETC/TZ... */
                    char *e8[] = { "tz", "-s", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e8, CALDERA_CAP_TIME); sys_wait(ep, &status); check_eq(status, 0, "tz -s applies the remembered zone");
                    char *e9[] = { "tz", "Asia/Kolkata", 0 }; ep = sys_spawn("/BIN/TZ.ELF", e9, CALDERA_CAP_TIME); sys_wait(ep, &status);
                    char *e10[] = { "tz", 0 }; spawn_caps = 0; dn = run_capture("/BIN/TZ.ELF", e10, -1, out, sizeof out, &status); check(dn > 0 && contains(out, "Asia/Kolkata (IST, UTC+05:30"), "tz shows the zone from /ETC/TZ and its offset");
                    char *e11[] = { "tz", "-l", 0 }; dn = run_capture("/BIN/TZ.ELF", e11, -1, out, sizeof out, &status); check(dn > 200 && contains(out, "America/New_York") && contains(out, "Australia/Lord_Howe"), "tz -l lists the installed zones");
                    /* the zone stays Asia/Kolkata: the desktop (started after these tests) must show it in its top bar */ }
                  /* -- NTP authentication, slewing, stepping -- */
                  { char *dz[] = { "date", "-s", "1796049432", 0 }; int64_t dzp = sys_spawn("/BIN/DATE.ELF", dz, CALDERA_CAP_TIME); sys_wait(dzp, &status);      /* a wrong clock, so the first correction is certainly a step */
                    char *n0[] = { "ntp", "-s", "-p", "12330", "10.0.2.2", 0 }; int64_t np = sys_spawn("/BIN/NTP.ELF", n0, tc); sys_wait(np, &status); check_eq(status, 0, "ntp -s steps the clock to an accurate time first (the RTC has whole seconds only)");
                    caldera_time_info t0; sys_clock_info(&t0); check(!(t0.flags & CALDERA_TIME_SLEWING) || t0.slew_us < 20000, "after the first correction at most a little slew remains");
                    /* a server 100 ms ahead, authenticated with key 7 (SHA-256): slewed, not stepped */
                    char *n1[] = { "ntp", "-s", "-k", "7", "-p", "12310", "10.0.2.2", 0 }; spawn_caps = tc; int nn = run_capture("/BIN/NTP.ELF", n1, -1, out, sizeof out, &status);
                    check_eq(status, 0, "ntp -k 7: an authenticated reply under the right key is accepted"); check(nn > 0 && contains(out, "(authenticated)") && contains(out, "slewing the clock"), "the correction is slewed, and the reply reported as authenticated");
                    caldera_time_info a, b; sys_clock_info(&a); int64_t ma = sys_time();
                    check((a.flags & CALDERA_TIME_SLEWING) && a.slew_us > 60000 && a.slew_us < 140000, "the clock owes about 100 ms of slew");
                    int64_t prev = (int64_t)a.seconds * 1000000 + a.micros; int mono_ok = 1;
                    for (int k = 0; k < 40; ++k) { sys_sleep(200); caldera_time_info c; sys_clock_info(&c); int64_t now = (int64_t)c.seconds * 1000000 + c.micros; if (now < prev) mono_ok = 0; prev = now; }
                    sys_clock_info(&b); int64_t mb = sys_time();
                    int64_t clock_us = ((int64_t)b.seconds * 1000000 + b.micros) - ((int64_t)a.seconds * 1000000 + a.micros), mono_us = (mb - ma) * 1000;
                    int64_t gain = clock_us - mono_us, paid = a.slew_us - b.slew_us;                    /* the clock must have run fast by about 500 us per second, and owe that much less */
                    printf("init: slew over %d ms: clock gained %d us, debt fell by %d us\n", (int)(mb - ma), (int)gain, (int)paid);
                    check(mono_ok, "the clock never went backwards while slewing");
                    check(gain > (mb - ma) * 500 / 1000 * 9 / 10 - 1500 && gain < (mb - ma) * 500 / 1000 * 11 / 10 + 1500, "the slewing clock runs fast by 500 ppm");
                    check(paid > gain - 1500 && paid < gain + 1500, "the remaining debt falls by exactly what the clock gained");
                    /* a server 400 ms ahead: stepped at once */
                    char *n2[] = { "ntp", "-s", "-k", "7", "-p", "12311", "10.0.2.2", 0 }; nn = run_capture("/BIN/NTP.ELF", n2, -1, out, sizeof out, &status);
                    check_eq(status, 0, "an authenticated server 400 ms ahead is accepted"); check(nn > 0 && contains(out, "clock stepped by +0."), "an error over 128 ms is stepped"); caldera_time_info st; sys_clock_info(&st); check(!(st.flags & CALDERA_TIME_SLEWING) && st.slew_us == 0, "a step leaves no slew behind");
                    /* the refusals: nothing may change the clock */
                    caldera_time_info before; sys_clock_info(&before);
                    char *r1[] = { "ntp", "-s", "-k", "7", "-p", "12312", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r1, tc); sys_wait(np, &status); check_eq(status, 1, "a reply signed with another key is refused");
                    char *r2[] = { "ntp", "-s", "-k", "7", "-p", "12313", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r2, tc); sys_wait(np, &status); check_eq(status, 1, "an unauthenticated reply to an authenticated request is refused (no downgrade)");
                    char *r3[] = { "ntp", "-s", "-k", "7", "-p", "12314", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r3, tc); sys_wait(np, &status); check_eq(status, 1, "a crypto-NAK is refused");
                    char *r4[] = { "ntp", "-s", "-k", "7", "-p", "12315", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r4, tc); sys_wait(np, &status); check_eq(status, 1, "a tampered reply (one bit changed after signing) is refused");
                    char *r5[] = { "ntp", "-s", "-k", "7", "-p", "12316", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r5, tc); sys_wait(np, &status); check_eq(status, 1, "a correctly signed reply to an earlier request (replay) is refused");
                    char *r6[] = { "ntp", "-s", "-k", "99", "-p", "12310", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r6, tc); sys_wait(np, &status); check_eq(status, 1, "a key id that is not in /ETC/NTP.KEYS is refused");
                    char *r7[] = { "ntp", "-s", "-k", "8", "-p", "12310", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r7, tc); sys_wait(np, &status); check_eq(status, 1, "an MD5 key is refused");
                    char *r8[] = { "ntp", "-s", "-k", "12", "-p", "12310", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r8, tc); sys_wait(np, &status); check_eq(status, 1, "a key shorter than 128 bits is refused");
                    char *r9[] = { "ntp", "-s", "-p", "12317", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", r9, tc); sys_wait(np, &status); check_eq(status, 1, "a server that only answers authenticated requests gives nothing to a plain query");
                    caldera_time_info after; sys_clock_info(&after); int64_t drift = ((int64_t)after.seconds * 1000000 + after.micros) - ((int64_t)before.seconds * 1000000 + before.micros);
                    check(drift >= 0 && drift < 20000000, "the refused replies did not touch the clock");
                    char *g1[] = { "ntp", "-k", "9", "-p", "12318", "10.0.2.2", 0 }; spawn_caps = tc; nn = run_capture("/BIN/NTP.ELF", g1, -1, out, sizeof out, &status); check(status == 0 && nn > 0 && contains(out, "(authenticated)"), "SHA-512 keys work");
                    char *g2[] = { "ntp", "-k", "10", "-p", "12319", "10.0.2.2", 0 }; nn = run_capture("/BIN/NTP.ELF", g2, -1, out, sizeof out, &status); check(status == 0 && nn > 0 && contains(out, "(authenticated)"), "SHA-384 keys work");
                    char *g3[] = { "ntp", "-k", "7", "-p", "12310", "10.0.2.2", 0 }; nn = run_capture("/BIN/NTP.ELF", g3, -1, out, sizeof out, &status); check(status == 0 && nn > 0, "without -s the clock is only read");
                    char *g4[] = { "ntp", "-s", "-k", "7", "-p", "12310", "10.0.2.2", 0 }; np = sys_spawn("/BIN/NTP.ELF", g4, CALDERA_CAP_NET); sys_wait(np, &status); check_eq(status, 3, "ntp -s without the TIME right is refused"); }
                  /* -- a leap second: 2026-12-31 23:59:50 UTC; the servers on ports 12320-12322 mirror our own clock so the faked date is not corrected away -- */
                  { char *l0[] = { "date", "-s", "1798761590", 0 }; int64_t lp = sys_spawn("/BIN/DATE.ELF", l0, CALDERA_CAP_TIME); sys_wait(lp, &status); check_eq(status, 0, "set the clock to 2026-12-31 23:59:50 UTC");
                    char *l1[] = { "ntp", "-s", "-p", "12320", "10.0.2.2", 0 }; spawn_caps = tc; int nn = run_capture("/BIN/NTP.ELF", l1, -1, out, sizeof out, &status);
                    check(status == 0 && nn > 0 && contains(out, "announces a leap second, ignored"), "an UNAUTHENTICATED leap-second announcement is ignored");
                    char *l2[] = { "date", "-v", 0 }; spawn_caps = 0; nn = run_capture("/BIN/DATE.ELF", l2, -1, out, sizeof out, &status); check(nn > 0 && !contains(out, "will be inserted") && contains(out, "tai-utc: 37 s"), "so no leap second is scheduled");
                    char *l3[] = { "ntp", "-s", "-k", "7", "-p", "12321", "10.0.2.2", 0 }; spawn_caps = tc; nn = run_capture("/BIN/NTP.ELF", l3, -1, out, sizeof out, &status);
                    check(status == 0 && nn > 0 && contains(out, "announces a leap second (insertion)"), "an authenticated announcement is accepted");
                    spawn_caps = 0; nn = run_capture("/BIN/DATE.ELF", l2, -1, out, sizeof out, &status); check(nn > 0 && contains(out, "will be inserted at the next UTC midnight"), "and the insertion is scheduled");
                    char *l4[] = { "ntp", "-s", "-k", "7", "-p", "12322", "10.0.2.2", 0 }; spawn_caps = tc; nn = run_capture("/BIN/NTP.ELF", l4, -1, out, sizeof out, &status); check_eq(status, 0, "an authenticated server without the announcement");
                    spawn_caps = 0; nn = run_capture("/BIN/DATE.ELF", l2, -1, out, sizeof out, &status); check(nn > 0 && !contains(out, "will be inserted"), "cancels it");
                    spawn_caps = tc; nn = run_capture("/BIN/NTP.ELF", l3, -1, out, sizeof out, &status); check_eq(status, 0, "the announcement comes back");
                    /* now watch the second go by: 23:59:5x ... 00:00:0x. UTC must never run backwards, stand still during :60, and TAI must keep counting; TAI-UTC is 37 before and 38 after. */
                    caldera_time_info first; sys_clock_info(&first); int64_t m0 = sys_time(), t_first = first.tai_us; int64_t last_utc = 0, last_tai = 0; int saw_leap = 0, bad_order = 0, bad_frozen = 0, bad_off = 0, saw38 = 0, saw37 = 0, samples = 0;
                    for (int k = 0; k < 900; ++k) {
                        caldera_time_info c; sys_clock_info(&c); int64_t utc = (int64_t)c.seconds * 1000000 + c.micros; ++samples;
                        if (utc < last_utc) bad_order = 1; if (c.tai_us < last_tai) bad_order = 1; last_utc = utc; last_tai = c.tai_us;
                        if (c.flags & CALDERA_TIME_LEAP_NOW) { ++saw_leap; if (!(c.seconds == 1798761599ull && c.micros == 999999)) bad_frozen = 1; }
                        if (c.tai_minus_utc == 37) saw37 = 1; else if (c.tai_minus_utc == 38) saw38 = 1; else bad_off = 1;
                        if (c.seconds >= 1798761600ull && c.tai_minus_utc != 38) bad_off = 1; if (c.seconds <= 1798761598ull && c.tai_minus_utc != 37) bad_off = 1;
                        if (c.seconds >= 1798761606ull) break;
                        sys_sleep(20);
                    }
                    caldera_time_info lastc; sys_clock_info(&lastc); int64_t m1 = sys_time();
                    int64_t tai_elapsed = lastc.tai_us - t_first, mono_elapsed = (m1 - m0) * 1000;
                    printf("init: leap second: samples=%d inside=%d tai elapsed=%d us mono elapsed=%d us last utc=%d\n", samples, saw_leap, (int)tai_elapsed, (int)mono_elapsed, (int)lastc.seconds);
                    check(saw_leap >= 3, "the leap second was observed (the clock stood at 23:59:59.999999 and said so)"); check(!bad_frozen, "UTC stood still at 23:59:59.999999 during the leap second");
                    check(!bad_order, "neither UTC nor TAI ever went backwards"); check(saw37 && saw38 && !bad_off, "TAI-UTC was 37 s before the leap second and 38 s after");
                    check(tai_elapsed > mono_elapsed - 20000 && tai_elapsed < mono_elapsed + 20000, "TAI counted continuously through the leap second (a whole second would be 1000000 us off)");
                    check(lastc.seconds >= 1798761606ull, "the clock reached 00:00:06 after the leap second");
                    caldera_time_info lc; sys_clock_info(&lc); check(!(lc.flags & CALDERA_TIME_LEAP_INSERT), "once it has happened it is no longer pending");
                    /* the displayed time of day around the leap second: set the clock to 23:59:58.9 again and read the formatted dates */
                    char *l5[] = { "date", "-s", "1798761598", 0 }; lp = sys_spawn("/BIN/DATE.ELF", l5, CALDERA_CAP_TIME); sys_wait(lp, &status);
                    int saw60 = 0, saw59 = 0; for (int k = 0; k < 400 && !saw60; ++k) { char *l6[] = { "date", "-u", 0 }; spawn_caps = 0; nn = run_capture("/BIN/DATE.ELF", l6, -1, out, sizeof out, &status); if (nn > 0 && contains(out, " 23:59:60 UTC")) saw60 = 1; if (nn > 0 && contains(out, " 23:59:59 UTC")) saw59 = 1; sys_sleep(30); }
                    printf("init: date showed 23:59:59=%d 23:59:60=%d\n", saw59, saw60);
                    char *l7[] = { "ntp", "-s", "-p", "12330", "10.0.2.2", 0 }; lp = sys_spawn("/BIN/NTP.ELF", l7, tc); sys_wait(lp, &status); check_eq(status, 0, "the clock is put back to the real time (a step)");
                    { caldera_time_info fi; sys_clock_info(&fi); printf("init: final unix=%d\n", (int)fi.seconds); } }
                  if (!fails) printf("init: time ok\n");
              } }
            /* Tether, only when the test harness asks (it needs a peer outside the guest): see tools/test-tether.sh */
            { caldera_user_stat tst;
              if (sys_stat("/ETC/TETHERD.ON", &tst) == 0) {
                  char *td[] = { "tetherd", "-n", "5", "-p", "8080", 0 };
                  int64_t tp = sys_spawn("/BIN/TETHERD.ELF", td, CALDERA_CAP_NET | CALDERA_CAP_SPAWN);
                  check(tp > 0, "start tetherd");
                  if (tp > 0) { sys_wait(tp, &status); check_eq(status, 0, "tetherd served its connection and stopped normally"); }
                  if (!fails) printf("init: tetherd served a session\n");
              }
              if (sys_stat("/ETC/TETHERC.ON", &tst) == 0) {
                  spawn_caps = CALDERA_CAP_NET;
                  char *t1[] = { "tether", "-y", "-p", "18084", "10.0.2.2", "hello", "from", "guest", 0 };
                  n = run_capture("/BIN/TETHER.ELF", t1, -1, out, sizeof out, &status);
                  check(status == 0 && n == 19 && !strcmp(out, "python says: hello\n"), "tether runs a command on a host server and returns its output and status");
                  char *t2[] = { "tether", "-p", "18084", "10.0.2.2", "again", 0 };
                  n = run_capture("/BIN/TETHER.ELF", t2, -1, out, sizeof out, &status);
                  check(status == 7 && n == 19 && !strcmp(out, "python says: again\n"), "the remembered host key is accepted and the exit status is passed through");
                  n = run_capture("/BIN/TETHER.ELF", t2, -1, out, sizeof out, &status);
                  check(status == 5 && n == 0, "a changed host key is refused");
                  char *t3[] = { "tether", "-y", "-p", "18085", "10.0.2.2", "x", 0 };
                  n = run_capture("/BIN/TETHER.ELF", t3, -1, out, sizeof out, &status);
                  check(status == 6 && n == 0, "a server that refuses our user key is reported");
                  char *t4[] = { "tether", "-p", "18086", "10.0.2.2", "x", 0 };
                  n = run_capture("/BIN/TETHER.ELF", t4, -1, out, sizeof out, &status);
                  check(status == 5 && n == 0, "an unknown host is refused without -y");
                  { int ip[2]; sys_pipe(ip); sys_write(ip[1], "hello\nquit\n", 11); sys_close(ip[1]);
                    char *t5[] = { "tether", "-s", "-y", "-p", "18087", "10.0.2.2", 0 };
                    n = run_capture("/BIN/TETHER.ELF", t5, ip[0], out, sizeof out, &status); sys_close(ip[0]);
                    check(status == 0 && n == 16 && !strcmp(out, "got: hello\nquit\n"), "tether -s relays typed lines to a remote shell channel and prints the output"); }
                  spawn_caps = 0;
                  if (!fails) printf("init: tether client ok\n");
              } }
            /* HTTPS through TLS 1.3, only when the harness provides a TLS server and trust store: see tools/test-https.sh */
            { caldera_user_stat hst;
              if (sys_stat("/ETC/HTTPS.ON", &hst) == 0) {
                  spawn_caps = CALDERA_CAP_NET;
                  char *h1[] = { "fetch", "-R", "10.0.2.2", "https://ec.test:18443/hello.txt", 0 };
                  n = run_capture("/BIN/FETCH.ELF", h1, -1, out, sizeof out, &status);
                  check(status == 0 && n == 48 && !strncmp(out, "Hello over TLS 1.3 from the Caldera test server\n", 48), "fetch https: a page from a TLS 1.3 server, certificate validated");
                  char *h2[] = { "fetch", "-R", "10.0.2.2", "https://wrong.test:18443/hello.txt", 0 };
                  n = run_capture("/BIN/FETCH.ELF", h2, -1, out, sizeof out, &status);
                  check(status == 1 && n == 0, "fetch https: a certificate for another host name is refused and no data is delivered");
                  char *h3[] = { "fetch", "-R", "10.0.2.2", "https://ec.test:18444/hello.txt", 0 };
                  n = run_capture("/BIN/FETCH.ELF", h3, -1, out, sizeof out, &status);
                  check(status == 1 && n == 0, "fetch https: a certificate from an untrusted authority is refused");
                  char *h3b[] = { "fetch", "-R", "10.0.2.2", "https://ec.test:18445/hello.txt", 0 };
                  n = run_capture("/BIN/FETCH.ELF", h3b, -1, out, sizeof out, &status);
                  check(status == 1 && n == 0, "fetch https: a certificate that expired in 2025 is refused using the kernel's real clock (no /ETC/TIME needed)");
                  char *h4[] = { "fetch", "-o", "BIG.TMP", "-R", "10.0.2.2", "https://ec.test:18443/big.bin", 0 };
                  int64_t fp = sys_spawn("/BIN/FETCH.ELF", h4, CALDERA_CAP_NET); sys_wait(fp, &status);
                  check_eq(status, 0, "fetch https: a 200 KB download");
                  { int64_t bf = sys_open("BIG.TMP", CALDERA_O_RDONLY); int good = bf >= 0; int total = 0; static unsigned char chunk[4096];
                    while (good) { int64_t r = sys_read((int)bf, chunk, sizeof chunk); if (r <= 0) break; for (int k = 0; k < r; ++k) if (chunk[k] != (unsigned char)((total + k) * 7 + ((total + k) >> 8))) good = 0; total += (int)r; }
                    if (bf >= 0) sys_close((int)bf);
                    check(good && total == 200000, "fetch https: the download is byte-exact");
                    sys_unlink("BIG.TMP"); }
                  { caldera_clock_info real; sys_clock_get(&real); int64_t real_s = (int64_t)real.seconds, t_real = sys_time();
                    n = run_capture("/BIN/FETCH.ELF", h1, -1, out, sizeof out, &status);
                    check(status == 0 && n == 48, "fetch https: with the real clock the certificate dates are checked and valid");
                    char *d1[] = { "date", "-s", "2300000000", 0 }; int64_t dp = sys_spawn("/BIN/DATE.ELF", d1, CALDERA_CAP_TIME); sys_wait(dp, &status); check_eq(status, 0, "set the clock to 2042");
                    n = run_capture("/BIN/FETCH.ELF", h1, -1, out, sizeof out, &status);
                    check(status == 1 && n == 0, "fetch https: with the clock after the certificate expired (2042) the connection is refused");
                    char sec[16]; { int64_t v = real_s + (sys_time() - t_real) / 1000; int k = 0; char d[16]; int dn = 0; do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v); while (dn) sec[k++] = d[--dn]; sec[k] = 0; }
                    char *d2[] = { "date", "-s", sec, 0 }; dp = sys_spawn("/BIN/DATE.ELF", d2, CALDERA_CAP_TIME); sys_wait(dp, &status); check_eq(status, 0, "put the clock back"); }
                  spawn_caps = 0;
                  if (!fails) printf("init: https ok\n");
              } }
            /* signed updates over HTTPS from a flat release layout (GitHub release assets), and a real redirect on github.com: tools/test-update-https.sh */
            { caldera_user_stat uh;
              if (sys_stat("/ETC/UPDATEHTTPS.ON", &uh) == 0) {
                  const char *cfg = "server=https://ec.test:18443\nlayout=flat\nresolve=10.0.2.2\nauto=off\n"; int64_t f = sys_open("/ETC/UPDATE.CFG", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f >= 0) { write_all((int)f, cfg, strlen(cfg)); sys_close((int)f); }
                  char *ua[] = { "update", "apply", 0 }; int64_t up = sys_spawn("/BIN/UPDATE.ELF", ua, CALDERA_CAP_NET | CALDERA_CAP_SPAWN); sys_wait(up, &status);
                  check_eq(status, 0, "update apply over https (signed manifest, flat release layout)");
                  caldera_user_stat nf; check(sys_stat("/ETC/NEWFILE.TXT", &nf) == 0 && nf.size == 29, "the file from the https release was installed intact");
                  up = sys_spawn("/BIN/UPDATE.ELF", ua, CALDERA_CAP_NET | CALDERA_CAP_SPAWN); sys_wait(up, &status);
                  check_eq(status, 0, "a second update over https finds nothing to do");
                  if (!fails) printf("init: update over https ok\n");
              }
              if (sys_stat("/ETC/GHREAL.ON", &uh) == 0) {
                  static const char *urls[] = { "https://github.com/noktirnal42/caldera-os/raw/main/LICENSE", "https://github.com/noktirnal42/caldera-os/releases/latest/download/manifest.txt" };
                  static const int min_size[] = { 10000, 1000 };
                  for (int u = 0; u < 2; ++u) {
                      char *g1[] = { "fetch", "-i", "-o", "GH.TMP", (char *)urls[u], 0 };
                      int64_t gp = sys_spawn("/BIN/FETCH.ELF", g1, CALDERA_CAP_NET); int64_t wr = sys_wait(gp, &status);
                      caldera_user_stat gs;
                      if (wr == 0 && status == 0 && sys_stat("GH.TMP", &gs) == 0 && gs.size > (uint64_t)min_size[u]) printf("init: github redirect ok (%d bytes) %s\n", (int)gs.size, u ? "(three hops, release asset)" : "(two TLS hosts)");
                      else printf("init: github redirect skipped or failed (wait %d, status %d)\n", (int)wr, (int)status);
                      sys_unlink("GH.TMP");
                  }
              } }
            /* name lookup through the same sockets */
            char *host_args[] = { "host", "example.com", 0 };
            spawn_caps = CALDERA_CAP_NET;
            pid = sys_spawn("/BIN/HOST.ELF", host_args, CALDERA_CAP_NET); sys_wait(pid, &status);
            check(status == 0 || status == 1, "host ran to completion");
            spawn_caps = 0;
        }
    }

    /* kill: a spinning process, a sleeping one and a pipe reader are all ended, and everything they held is released */
    {
        char *spin_a[] = { "spin", 0 };
        int64_t sp = sys_spawn("/BIN/SPIN.ELF", spin_a, 0);
        check(sp > 0, "spawn spin");
        sys_sleep(40);                                              /* let it run for a while: it never makes a system call */
        int64_t kr = sys_kill((uint64_t)sp);
        for (int tries = 0; kr == CALDERA_E_AGAIN && tries < 50; ++tries) { sys_sleep(5); kr = sys_kill((uint64_t)sp); }
        check_eq(kr, 0, "kill a spinning child");
        int64_t w = sys_wait(sp, &status);
        check_eq(w, 1, "wait reports the killed child as not having exited normally");
        check_eq(sys_kill((uint64_t)sp), CALDERA_E_NOCHILD, "kill after it was reaped");
        char *sl_a[] = { "sleep", "60", 0 };
        int64_t sl = sys_spawn("/BIN/SLEEP.ELF", sl_a, 0);
        sys_sleep(40);
        kr = sys_kill((uint64_t)sl);
        for (int tries = 0; kr == CALDERA_E_AGAIN && tries < 50; ++tries) { sys_sleep(5); kr = sys_kill((uint64_t)sl); }
        check_eq(kr, 0, "kill a sleeping child");
        check_eq(sys_wait(sl, &status), 1, "wait on the killed sleeper");
        int kp[2]; sys_pipe(kp);
        char *cat_a[] = { "cat", 0 };
        int64_t cp = spawn_io("/BIN/CAT.ELF", cat_a, kp[0], -1);
        sys_close(kp[0]);
        sys_sleep(40);                                              /* cat is now blocked reading an empty pipe */
        kr = sys_kill((uint64_t)cp);
        for (int tries = 0; kr == CALDERA_E_AGAIN && tries < 50; ++tries) { sys_sleep(5); kr = sys_kill((uint64_t)cp); }
        check_eq(kr, 0, "kill a child blocked on a pipe");
        check_eq(sys_wait(cp, &status), 1, "wait on the killed reader");
        check_eq(sys_write(kp[1], "x", 1), CALDERA_E_PIPE, "the killed reader's end of the pipe was closed");
        sys_close(kp[1]);
        check_eq(sys_kill(0), CALDERA_E_NOCHILD, "kill pid 0");
        check_eq(sys_kill((uint64_t)sys_getpid()), CALDERA_E_INVAL, "kill yourself");
        check_eq(sys_kill(0xFFFFFFFFFFull), CALDERA_E_NOCHILD, "kill a huge pid");
    }

    /* the update client, only when the harness asks for it (it needs an update server on the host): see tools/test-update.sh */
    {
        caldera_user_stat ust;
        if (sys_stat("/ETC/UPDATE.TEST", &ust) == 0) {
            static char before[2000], after[2000], tmp[64];
            int64_t nb = 0;
            { int64_t f = sys_open("/ETC/TEST.SH", CALDERA_O_RDONLY); if (f >= 0) { nb = sys_read((int)f, before, sizeof before - 1); sys_close((int)f); if (nb < 0) nb = 0; } before[nb] = 0; }
            check(nb > 100 && !contains(before, "updated-by-caldera-update"), "the script starts without the update marker");
            char *u_check[] = { "update", "check", 0 }, *u_apply[] = { "update", "apply", 0 }, *u_rb[] = { "update", "rollback", 0 }, *u_st[] = { "update", "status", 0 };
            uint64_t ucaps = CALDERA_CAP_NET | CALDERA_CAP_SPAWN;
            int64_t up = sys_spawn("/BIN/UPDATE.ELF", u_check, ucaps); sys_wait(up, &status);
            check_eq(status, 10, "update check reports that an update is available");
            up = sys_spawn("/BIN/UPDATE.ELF", u_apply, ucaps); sys_wait(up, &status);
            check_eq(status, 0, "update apply");
            { int64_t f = sys_open("/ETC/TEST.SH", CALDERA_O_RDONLY); int64_t n = f >= 0 ? sys_read((int)f, after, sizeof after - 1) : -1; if (f >= 0) sys_close((int)f); after[n > 0 ? n : 0] = 0; }
            check(contains(after, "updated-by-caldera-update"), "the updated script has the new content");
            check(sys_stat("/ETC/NEWFILE.TXT", &ust) == 0, "a file that did not exist was created");
            char *echo_a[] = { "echo", "x", 0 };
            up = sys_spawn("/BIN/ECHO.ELF", echo_a, 0); sys_wait(up, &status);
            check_eq(status, 1, "the replaced program is the new one (hello.elf exits with argv[1]+1, the original echo with 0)");
            up = sys_spawn("/BIN/UPDATE.ELF", u_check, ucaps); sys_wait(up, &status);
            check_eq(status, 0, "update check after applying: up to date");
            up = sys_spawn("/BIN/UPDATE.ELF", u_rb, ucaps); sys_wait(up, &status);
            check_eq(status, 0, "update rollback");
            { int64_t f = sys_open("/ETC/TEST.SH", CALDERA_O_RDONLY); int64_t n = f >= 0 ? sys_read((int)f, after, sizeof after - 1) : -1; if (f >= 0) sys_close((int)f); after[n > 0 ? n : 0] = 0; }
            check(!strcmp(after, before), "rollback restored the script exactly");
            check(sys_stat("/ETC/NEWFILE.TXT", &ust) != 0, "rollback removed the file the update created");
            up = sys_spawn("/BIN/ECHO.ELF", echo_a, 0); sys_wait(up, &status);
            check_eq(status, 0, "rollback restored the original program");
            /* a manifest whose digest does not match the file served must change nothing */
            { const char *cfg = "server=http://10.0.2.2:18083\nmanifest=manifest-bad.txt\nauto=check\n"; int64_t f = sys_open("/ETC/UPDATE.CFG", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f >= 0) { write_all((int)f, cfg, strlen(cfg)); sys_close((int)f); } }
            up = sys_spawn("/BIN/UPDATE.ELF", u_apply, ucaps); sys_wait(up, &status);
            check_eq(status, 1, "a file that fails verification aborts the update");
            { int64_t f = sys_open("/ETC/TEST.SH", CALDERA_O_RDONLY); int64_t n = f >= 0 ? sys_read((int)f, after, sizeof after - 1) : -1; if (f >= 0) sys_close((int)f); after[n > 0 ? n : 0] = 0; }
            check(!strcmp(after, before) && sys_stat("/ETC/NEWFILE.TXT", &ust) != 0, "nothing changed after the failed update");
            /* a manifest signed with some other key, and an unsigned one, are refused before anything is downloaded */
            { const char *names[2] = { "manifest-forged.txt", "manifest-unsigned.txt" };
              for (int v = 0; v < 2; ++v) {
                  char cfg[160]; size_t cl = 0; const char *pre = "server=http://10.0.2.2:18083\nmanifest="; const char *post = "\nauto=check\n";
                  memcpy(cfg, pre, strlen(pre)); cl = strlen(pre); memcpy(cfg + cl, names[v], strlen(names[v])); cl += strlen(names[v]); memcpy(cfg + cl, post, strlen(post) + 1); cl += strlen(post);
                  int64_t f = sys_open("/ETC/UPDATE.CFG", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f >= 0) { write_all((int)f, cfg, cl); sys_close((int)f); }
                  up = sys_spawn("/BIN/UPDATE.ELF", u_apply, ucaps); sys_wait(up, &status);
                  check_eq(status, 1, v == 0 ? "a manifest signed with the wrong key is refused" : "an unsigned manifest is refused");
                  check(sys_stat("/ETC/NEWFILE.TXT", &ust) != 0, "nothing was installed from a refused manifest");
              } }
            /* automatic mode follows auto= (check only: it must not install anything) */
            { const char *cfg = "server=http://10.0.2.2:18083\nauto=check\n"; int64_t f = sys_open("/ETC/UPDATE.CFG", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f >= 0) { write_all((int)f, cfg, strlen(cfg)); sys_close((int)f); } }
            char *u_auto[] = { "update", "-q", "auto", 0 };
            up = sys_spawn("/BIN/UPDATE.ELF", u_auto, ucaps); sys_wait(up, &status);
            check_eq(status, 0, "automatic check succeeds quietly");
            check(sys_stat("/ETC/NEWFILE.TXT", &ust) != 0, "automatic check installed nothing");
            { const char *cfg = "server=http://10.0.2.2:18083\nauto=apply\n"; int64_t f = sys_open("/ETC/UPDATE.CFG", CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f >= 0) { write_all((int)f, cfg, strlen(cfg)); sys_close((int)f); } }
            up = sys_spawn("/BIN/UPDATE.ELF", u_auto, ucaps); sys_wait(up, &status);
            check_eq(status, 0, "automatic apply");
            check(sys_stat("/ETC/NEWFILE.TXT", &ust) == 0, "automatic apply installed the update");
            up = sys_spawn("/BIN/UPDATE.ELF", u_st, ucaps); sys_wait(up, &status);
            (void)tmp;
            /* key rotation and revocation (docs/UPDATES.md): A is the installed key; B and C are the successors */
            check_eq(key_file_size(), 65, "one trusted key before rotation");
            check_eq(update_with("manifest-rot1.txt"), 0, "a manifest signed by A that also trusts B is applied");
            check_eq(key_file_size(), 130, "the key file now lists A and B");
            check_eq(update_with("manifest-rot2.txt"), 0, "B (signing) revokes A");
            check_eq(key_file_size(), 138, "the key file lists B and the revoked A");
            check_eq(update_with("manifest-rot3.txt"), 1, "a manifest signed by the revoked key A is refused");
            check_eq(update_with("manifest-rot4.txt"), 1, "revoking the last trusted key is refused (no lock-out)");
            check_eq(update_with("manifest-rot5.txt"), 1, "trusting a revoked key again is refused");
            check_eq(key_file_size(), 138, "refused key changes left the key file untouched");
            check_eq(update_with("manifest-rot6.txt"), 0, "B hands over to C in one step (trust C, revoke B)");
            check_eq(key_file_size(), 211, "the key file lists C and the revoked A and B");
            check_eq(update_with("manifest-rot7.txt"), 1, "a manifest signed by the now-revoked B is refused");
            check_eq(update_with("manifest-rot8.txt"), 0, "a manifest signed by C is accepted");
            if (!fails) printf("init: update ok\n");
        }
    }

    /* the table and descriptors are usable again after all of that */
    pid = sys_spawn("/BIN/HELLO.ELF", hello41, 0);
    check_eq(sys_wait(pid, &status), 0, "reuse"); check_eq(status, 42, "reuse exit code");
    /* --- the wall clock: RTC at boot, readable by everyone, settable only with the TIME right, never to an implausible time --- */
    { caldera_clock_info ci; int64_t t0 = sys_time();
      check_eq(sys_clock_get(&ci), 0, "clock: get");
      printf("init: clock unix=%d source=%d\n", (int)boot_clock.seconds, (int)boot_clock.source);
      check(boot_clock.source == 1 && boot_clock.seconds > 1704067200ull && boot_clock.seconds < 4102444800ull && boot_clock.micros < 1000000, "clock: set from the RTC at boot, to a plausible time");
      caldera_clock_info c2; sys_sleep(1100); sys_clock_get(&c2); check(c2.seconds * 1000000 + c2.micros > ci.seconds * 1000000 + ci.micros + 1000000 && c2.seconds * 1000000 + c2.micros < ci.seconds * 1000000 + ci.micros + 1000000 + (uint64_t)(sys_time() - t0) * 1000 + 100000, "clock: advances with real time (a 1.1 s sleep moved it about 1.1 s)");
      char *d3[] = { "date", "-s", "1800000000", 0 }; int64_t dp = sys_spawn("/BIN/DATE.ELF", d3, 0); sys_wait(dp, &status); check_eq(status, 3, "clock: a program without the TIME right cannot set it");
      char *d4[] = { "date", "-s", "5", 0 }; dp = sys_spawn("/BIN/DATE.ELF", d4, CALDERA_CAP_TIME); sys_wait(dp, &status); check_eq(status, 3, "clock: 1970 is refused even with the right");
      check_eq(sys_clock_set(5000000000000LL, 1), CALDERA_E_INVAL, "clock: a program cannot claim the RTC as its source");
      check_eq(sys_clock_get((caldera_clock_info *)0x48000000ULL), CALDERA_E_FAULT, "clock: a kernel pointer is refused");
      char *d5[] = { "date", 0 }; int n5 = run_capture("/BIN/DATE.ELF", d5, -1, out, sizeof out, &status); check(status == 0 && n5 > 30 && contains(out, "clock source: "), "date prints the time and its source");
      if (!fails) printf("init: clock ok\n"); }

    /* --- poll: pipes, a running child, the console, timeouts, bad descriptors --- */
    { int pp[2]; check(sys_pipe(pp) == 0, "poll: pipe");
      caldera_pollfd pf[2] = { { pp[0], CALDERA_POLLIN, 0 }, { pp[1], CALDERA_POLLOUT, 0 } };
      check_eq(sys_poll(pf, 2, 0), 1, "poll: only the write end of an empty pipe is ready");
      check(pf[0].revents == 0 && pf[1].revents == CALDERA_POLLOUT, "poll: revents of an empty pipe");
      int64_t t0 = sys_time(); pf[1].fd = -1;
      check_eq(sys_poll(pf, 2, 120), 0, "poll: a timeout returns 0");
      int64_t el = sys_time() - t0; check(el >= 100 && el < 1500, "poll: the timeout lasted about 120 ms");
      char *echo_poll[] = { "seq", "3", 0 };
      int64_t ppid = spawn_io("/BIN/SEQ.ELF", echo_poll, -1, pp[1]);                   /* a child writes while we wait */
      sys_close(pp[1]); pf[0].revents = 0;
      check_eq(sys_poll(pf, 1, 10000), 1, "poll: wakes when a child writes");
      check(pf[0].revents & CALDERA_POLLIN, "poll: POLLIN after the child wrote");
      char pb[16]; int64_t pn = sys_read(pp[0], pb, sizeof pb); check(pn == 6 && !memcmp(pb, "1\n2\n3\n", 6), "poll: the data is there");
      sys_wait(ppid, &status);
      pf[0].revents = 0; check_eq(sys_poll(pf, 1, 1000), 1, "poll: end of stream is readable");
      check(pf[0].revents == (CALDERA_POLLIN | CALDERA_POLLHUP), "poll: POLLHUP when every writer has gone");
      sys_close(pp[0]);
      caldera_pollfd cf[3] = { { 1, CALDERA_POLLOUT, 0 }, { 13, CALDERA_POLLIN, 0 }, { -5, CALDERA_POLLIN, 9 } };
      check_eq(sys_poll(cf, 3, 0), 2, "poll: stdout writable, a closed descriptor reported");
      check(cf[0].revents == CALDERA_POLLOUT && cf[1].revents == CALDERA_POLLNVAL && cf[2].revents == 0, "poll: console, invalid and ignored entries");
      check_eq(sys_poll((caldera_pollfd *)0x48000000ULL, 1, 0), CALDERA_E_FAULT, "poll refuses a kernel pointer");
      check_eq(sys_poll(cf, CALDERA_MAX_FDS + 1, 0), CALDERA_E_INVAL, "poll refuses too many descriptors");
      if (!fails) printf("init: poll ok\n"); }

    /* --- pseudo-terminal: a shell on the slave side, typed input and Ctrl-C through the master --- */
    { int pty[2]; check(sys_openpty(pty) == 0, "openpty");
      static char acc[2048]; int alen = 0;
      #define PTY_WAIT(needle, ms) ({ int64_t t_end = sys_time() + (ms); int found = 0; \
          while (!found && sys_time() < t_end) { caldera_pollfd pp = { pty[0], CALDERA_POLLIN, 0 }; if (sys_poll(&pp, 1, 100) == 1 && alen < (int)sizeof acc - 1) { int64_t rr = sys_read(pty[0], acc + alen, sizeof acc - 1 - alen); if (rr <= 0) break; alen += (int)rr; acc[alen] = 0; } \
              found = contains(acc, needle); } found; })
      char *shargs[] = { "sh", "-i", 0 };
      sys_dup2(0, 12); sys_dup2(1, 13); sys_dup2(2, 14); sys_dup2(pty[1], 0); sys_dup2(pty[1], 1); sys_dup2(pty[1], 2);
      int64_t shpid = sys_spawn("/BIN/SH.ELF", shargs, CALDERA_CAP_SPAWN);
      sys_dup2(12, 0); sys_dup2(13, 1); sys_dup2(14, 2); sys_close(12); sys_close(13); sys_close(14); sys_close(pty[1]);
      check(shpid > 0, "spawn a shell on a pty");
      check(PTY_WAIT("caldera$ ", 5000), "the shell prompts on the pty");
      sys_write(pty[0], "seq 2\r", 6);
      check(PTY_WAIT("1\r\n2\r\ncaldera$ ", 5000), "a command typed on the master runs and its output comes back (CR LF, new prompt)");
      if (!contains(acc, "1\r\n2\r\ncaldera$ ")) { printf("init: pty debug: ["); for (int q = 0; q < alen; ++q) printf(acc[q] == 13 ? "\\r" : acc[q] == 10 ? "\\n" : "%c", acc[q]); printf("]\n"); }
      check(contains(acc, "seq 2"), "the line discipline echoes what is typed");
      alen = 0; acc[0] = 0;
      sys_write(pty[0], "sleep 30\r", 9);
      sys_sleep(400);
      int64_t c0 = sys_time();
      sys_write(pty[0], "\x03", 1);                                              /* Ctrl-C: ends the sleep, not the shell */
      check(PTY_WAIT("^C", 5000), "Ctrl-C is echoed");
      check(PTY_WAIT("caldera$ ", 5000), "the shell is back at its prompt after Ctrl-C");
      int64_t took = sys_time() - c0; check(took < 5000, "Ctrl-C ended a 30 s sleep within a few seconds");
      alen = 0; acc[0] = 0;
      sys_write(pty[0], "seq 1\r", 6);
      check(PTY_WAIT("1\r\ncaldera$ ", 5000), "the shell survived Ctrl-C and still runs commands");
      sys_write(pty[0], "exit\r", 5);
      check_eq(sys_wait(shpid, &status), 0, "the shell exits on request");
      check_eq(status, 0, "its exit status");
      int64_t pr = 1; while (pr > 0) { caldera_pollfd pp = { pty[0], CALDERA_POLLIN, 0 }; if (sys_poll(&pp, 1, 500) != 1) break; pr = sys_read(pty[0], acc, sizeof acc - 1); }
      check_eq(pr, 0, "the master sees end of file once the shell is gone");
      sys_close(pty[0]);
      check_eq(sys_setfg(99, 0), CALDERA_E_BADHANDLE, "setfg on a closed descriptor");
      check_eq(sys_setfg(1, 1), CALDERA_E_INVAL, "setfg on the console is refused");
      check_eq(sys_openpty((int *)0x48000000ULL), CALDERA_E_FAULT, "openpty refuses a kernel pointer");
      if (!fails) printf("init: pty ok\n"); }

    /* --- random numbers: getrandom is hardware-seeded or it refuses --- */
    { uint8_t ra[64], rb[64], big[4];
      int64_t r0 = sys_getrandom(ra, 32, 0);
      int seeded = r0 == 32;
      check(seeded || r0 == CALDERA_E_NORANDOM, "getrandom either works or says E_NORANDOM");
      check_eq(sys_getrandom(ra, 257, CALDERA_GRND_WEAK), CALDERA_E_INVAL, "getrandom refuses more than 256 bytes");
      check_eq(sys_getrandom(ra, 8, 2), CALDERA_E_INVAL, "getrandom refuses unknown flags");
      check_eq(sys_getrandom((void *)0x48000000ULL, 8, CALDERA_GRND_WEAK), CALDERA_E_FAULT, "getrandom refuses a kernel pointer");
      check_eq(sys_getrandom(big, 0, 0), seeded ? 0 : CALDERA_E_NORANDOM, "getrandom of zero bytes");
      int64_t w = sys_getrandom(rb, 64, CALDERA_GRND_WEAK);
      check_eq(w, 64, "getrandom with the weak flag always answers");
      if (seeded) {
          check_eq(sys_getrandom(ra, 64, 0), 64, "getrandom 64 bytes");
          int diff = 0, zero = 1, bits = 0;
          for (int i = 0; i < 64; ++i) { if (ra[i] != rb[i]) ++diff; if (ra[i]) zero = 0; for (int b = 0; b < 8; ++b) bits += (ra[i] >> b) & 1; }
          check(!zero && diff > 40, "two getrandom reads differ and are not zero");
          check(bits > 170 && bits < 342, "getrandom bit balance is plausible");     /* 512 bits: mean 256, sd 11.3: about 7.5 sd of slack */
          char *r32[] = { "random", "32", 0 }; char first[128];
          n = run_capture("/BIN/RANDOM.ELF", r32, -1, out, sizeof out, &status);
          check(n == 65 && status == 0, "the random utility prints 32 bytes as hex");
          for (int i = 0; i < 65; ++i) first[i] = out[i]; first[65] = 0;
          n = run_capture("/BIN/RANDOM.ELF", r32, -1, out, sizeof out, &status);
          check(n == 65 && status == 0 && strcmp(first, out) != 0, "two runs of the random utility differ");
          for (int i = 0; i < 64; ++i) if (!((out[i] >= '0' && out[i] <= '9') || (out[i] >= 'a' && out[i] <= 'f'))) { check(0, "random prints lowercase hex"); break; }
          if (!fails) printf("init: random ok (hardware-seeded)\n");
      } else {
          char *r8[] = { "random", "8", 0 };
          n = run_capture("/BIN/RANDOM.ELF", r8, -1, out, sizeof out, &status);
          check(n == 0 && status == 2, "the random utility refuses without a hardware seed");
          if (!fails) printf("init: random refused without a hardware seed, as designed\n");
      } }

    /* A kernel that booted on trial confirms itself only when everything above passed: otherwise the loader will roll back after the trial boots. */
    { caldera_bootslot_status bs;
      if (sys_bootslot(CALDERA_BOOT_STATUS, (uint64_t)&bs, 0) == 0) {
          printf("init: booted slot %c%s\n", bs.running, bs.running_trial ? " on trial" : "");
          if (bs.running_trial && !fails) { int64_t cr = sys_bootslot(CALDERA_BOOT_CONFIRM, 0, 0); printf(cr == 1 ? "init: kernel confirmed: slot %c is now the active kernel\n" : "init: kernel confirmation failed (%d)\n", cr == 1 ? bs.running : (int)cr); }
      } }
    printf(fails ? "init: %d check(s) FAILED\n" : "init: processes, pipes, files, directories and the utilities all ok\n", fails);
    return fails;
}
