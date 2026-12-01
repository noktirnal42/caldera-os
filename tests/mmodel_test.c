#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../user/mmodel.h"
static mm_t m;
static int sort_mode;
static int oracle(const void *a, const void *b) {                                  /* libc qsort + strcasecmp as the independent order */
    const mm_proc *x = a, *y = b; int c = 0;
    if (sort_mode == MM_SORT_MEM) c = x->mem > y->mem ? -1 : x->mem < y->mem ? 1 : 0;
    else if (sort_mode == MM_SORT_NAME) c = strcasecmp(x->name, y->name);
    else if (sort_mode == MM_SORT_STATE) c = (int)x->state - (int)y->state;
    if (c) return c; return x->pid < y->pid ? -1 : x->pid > y->pid;
}
int main(void) {
    mm_init(&m, 8, 14, 40); mm_begin(&m);
    mm_add(&m, 5, 1, 1, 0, 4096, "term.elf"); mm_add(&m, 1, 0, 1, 7, 8192, "INIT.ELF"); mm_add(&m, 9, 5, 2, 0, 4096, "ls.elf"); mm_add(&m, 3, 1, 3, 32, 100000, "Calc.elf");
    mm_end(&m); assert(m.n == 4 && m.p[0].pid == 1 && m.p[3].pid == 9 && m.list.sel == 0 && mm_selected(&m)->pid == 1);
    mm_set_sort(&m, MM_SORT_MEM); assert(m.p[0].pid == 3 && m.p[1].pid == 1 && m.p[2].pid == 5 && m.p[3].pid == 9 && mm_selected(&m)->pid == 1 && m.list.sel == 1);     /* equal memory: lower pid first; the selection follows the process */
    mm_set_sort(&m, MM_SORT_NAME); assert(!strcmp(m.p[0].name, "Calc.elf") && !strcmp(m.p[1].name, "INIT.ELF") && !strcmp(m.p[3].name, "term.elf"));
    mm_set_sort(&m, MM_SORT_STATE); assert(m.p[0].state == 1 && m.p[3].state == 3);
    mm_set_sort(&m, 9); assert(m.sort == MM_SORT_STATE); mm_set_sort(&m, -1); assert(m.sort == MM_SORT_STATE); mm_set_sort(&m, MM_SORTS); assert(m.sort == MM_SORT_STATE);
    /* a refresh keeps the selection on the same process even when the rows move, and falls back to the first row when it is gone */
    mm_select_pid(&m, 9); assert(mm_selected(&m)->pid == 9);
    mm_begin(&m); mm_add(&m, 20, 1, 1, 0, 1, "new"); mm_add(&m, 9, 5, 2, 0, 4096, "ls.elf"); mm_add(&m, 1, 0, 1, 7, 8192, "INIT.ELF"); mm_end(&m); assert(mm_selected(&m)->pid == 9 && m.n == 3);
    mm_begin(&m); mm_add(&m, 1, 0, 1, 7, 8192, "INIT.ELF"); mm_add(&m, 2, 1, 1, 0, 0, "x"); mm_end(&m); assert(mm_selected(&m)->pid == 1 && m.list.sel == 0);
    mm_begin(&m); mm_end(&m); assert(m.n == 0 && !mm_selected(&m));
    mm_begin(&m); for (int i = 0; i < MM_MAX + 5; ++i) mm_add(&m, (uint32_t)i + 1, 0, 1, 0, 0, "p"); mm_end(&m); assert(m.n == MM_MAX && m.list.n == MM_MAX);
    mm_select_pid(&m, 9999); assert(mm_selected(&m));                                                          /* an unknown pid leaves the selection alone */
    assert(strlen("0123456789012345678901234567890123456789") > 23); mm_begin(&m); mm_add(&m, 1, 0, 1, 0, 0, "0123456789012345678901234567890123456789"); mm_end(&m); assert(strlen(m.p[0].name) == 23);
    mm_begin(&m); mm_add(&m, 5, 1, 1, 0, 1, "a"); mm_add(&m, 6, 1, 1, 0, 1, "b"); mm_end(&m);
    gl_select(&m.list, 1); { uint32_t second = mm_selected(&m)->pid; assert(second == 6); m.sel_pid = 0; mm_begin(&m); mm_add(&m, 1, 1, 1, 0, 1, "zz"); mm_add(&m, second, 1, 1, 0, 1, "yy"); mm_end(&m); assert(mm_selected(&m)->pid == second); }   /* the selection made with the keyboard (not through mm_select_pid) survives a refresh */
    /* random lists against libc's qsort */
    srand(8);
    for (int round = 0; round < 500; ++round) {
        mm_proc ref[MM_MAX]; int n = rand() % 40; mm_begin(&m);
        for (int i = 0; i < n; ++i) { mm_proc *p = &ref[i]; p->pid = (uint32_t)(i * 7 + 1 + rand() % 5); p->ppid = 0; p->state = (uint32_t)(1 + rand() % 4); p->caps = 0; p->mem = (uint64_t)(rand() % 6) * 4096; int l = 1 + rand() % 6; for (int k = 0; k < l; ++k) p->name[k] = (char)((rand() % 2 ? 'a' : 'A') + rand() % 5); p->name[l] = 0; mm_add(&m, p->pid, 0, p->state, 0, p->mem, p->name); }
        for (int s = 0; s < MM_SORTS; ++s) { sort_mode = s; mm_set_sort(&m, s); mm_proc tmp[MM_MAX]; memcpy(tmp, ref, sizeof tmp); qsort(tmp, (size_t)n, sizeof tmp[0], oracle);
            mm_end(&m); /* re-sort with the current mode */ assert(m.n == n); for (int i = 0; i < n; ++i) assert(m.p[i].pid == tmp[i].pid && !strcmp(m.p[i].name, tmp[i].name)); mm_begin(&m); for (int i = 0; i < n; ++i) mm_add(&m, ref[i].pid, 0, ref[i].state, 0, ref[i].mem, ref[i].name); }
    }
    assert(!strcmp(mm_state_text(1), "run") && !strcmp(mm_state_text(2), "done") && !strcmp(mm_state_text(3), "fault") && !strcmp(mm_state_text(4), "killed") && !strcmp(mm_state_text(0), "?") && !strcmp(mm_state_text(9), "?"));
    assert(mm_percent(0, 0) == 0 && mm_percent(1, 3) == 33 && mm_percent(2, 3) == 66 && mm_percent(3, 3) == 100 && mm_percent(9, 3) == 100 && mm_percent(0, 5) == 0 && mm_percent(50, 100) == 50 && mm_percent(99, 100) == 99);
    for (int i = 0; i < 100000; ++i) { uint64_t w = ((uint64_t)rand() << 32 | (uint64_t)rand()) % (1ull << 62) + 1, p = ((uint64_t)rand() << 32 | (uint64_t)rand()) % (w + 1); int got = mm_percent(p, w); long double q = (long double)p * 100.0L / (long double)w; assert(got >= (int)q - 1 && got <= (int)q + 1 && got >= 0 && got <= 100); }
    { char c[16]; mm_caps_text(0, c); assert(!strcmp(c, "------" "-")); mm_caps_text(1 | 2 | 4 | 8 | 16 | 32 | 64, c); assert(!strcmp(c, "DSNBTGH")); mm_caps_text(32 | 2, c); assert(!strcmp(c, "-S---G-")); }
    puts("activity monitor model tests passed");
    return 0;
}
