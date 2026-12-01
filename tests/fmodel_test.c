#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../user/fmodel.h"
static fm_t m;
static int cmp_oracle(const void *a, const void *b) {                                  /* libc's qsort and strcasecmp as the independent oracle for the order */
    const fm_entry *x = a, *y = b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    return strcasecmp(x->name, y->name);
}
static void listing(const char **names, int n) { fm_set_path(&m, "/"); for (int i = 0; i < n; ++i) { char nm[FM_NAME]; strcpy(nm, names[i]); int d = nm[strlen(nm) - 1] == '/'; if (d) nm[strlen(nm) - 1] = 0; fm_add(&m, nm, d, 100 + i, 1000 + i); } }
int main(void) {
    gl_t l;
    /* ---- the list geometry ---- */
    gl_init(&l, 5, 14, 30); gl_set_count(&l, 12);
    assert(l.top == 0 && l.sel == -1 && gl_max_top(&l) == 7);
    gl_scroll(&l, 3); assert(l.top == 3); gl_scroll(&l, 100); assert(l.top == 7); gl_scroll(&l, -100); assert(l.top == 0);
    gl_select(&l, 8); assert(l.sel == 8 && l.top == 4);                                  /* the selection is scrolled into view (last visible row) */
    gl_select(&l, 2); assert(l.top == 2);                                                /* ... and from above */
    gl_init(&l, 5, 14, 30); gl_set_count(&l, 12); gl_select(&l, 5); assert(l.top == 1); gl_select(&l, 4); assert(l.top == 1); gl_select(&l, 0); assert(l.top == 0);   /* the row just below the window scrolls it by one; the last visible row does not */
    gl_select(&l, 2); assert(l.top == 0); gl_select(&l, 2); gl_scroll(&l, 3); gl_select(&l, 2); assert(l.top == 2);
    gl_select(&l, 99); assert(l.sel == 11 && l.top == 7); gl_select(&l, -4); assert(l.sel == 0 && l.top == 0);
    l.sel = -1; gl_move(&l, 1); assert(l.sel == 0); l.sel = -1; gl_move(&l, -1); assert(l.sel == 11); gl_move(&l, 1); assert(l.sel == 11); gl_move(&l, -3); assert(l.sel == 8);
    gl_scroll(&l, 100); assert(gl_hit(&l, 29) == -1 && gl_hit(&l, 30) == 7 && gl_hit(&l, 43) == 7 && gl_hit(&l, 44) == 8 && gl_hit(&l, 30 + 14 * 5 - 1) == 11 && gl_hit(&l, 30 + 14 * 5) == -1);   /* below the last visible row: nothing */
    { gl_t h; gl_init(&h, 5, 14, 30); gl_set_count(&h, 12); assert(gl_hit(&h, 30 + 14 * 5) == -1 && gl_hit(&h, 30 + 14 * 5 + 13) == -1 && gl_hit(&h, 30 + 14 * 4) == 4); }   /* a row that exists but is scrolled out of view is not under the pointer */
    assert(gl_row_y(&l, 7) == 30 && gl_row_y(&l, 9) == 58);
    gl_set_count(&l, 3); assert(l.sel == 2 && l.top == 0 && gl_hit(&l, 30 + 14 * 3) == -1);   /* a shorter list: selection and view are clamped, empty space is not a row */
    gl_set_count(&l, 0); assert(l.sel == -1); gl_move(&l, 1); assert(l.sel == -1);
    { int off, len; gl_init(&l, 5, 14, 30); gl_set_count(&l, 5); gl_thumb(&l, 100, &off, &len); assert(off == 0 && len == 100); gl_set_count(&l, 4); gl_thumb(&l, 100, &off, &len); assert(off == 0 && len == 100);
      gl_set_count(&l, 50); gl_thumb(&l, 100, &off, &len); assert(off == 0 && len == 10); l.top = gl_max_top(&l); gl_thumb(&l, 100, &off, &len); assert(off + len == 100);
      gl_set_count(&l, 5000); l.top = 0; gl_thumb(&l, 100, &off, &len); assert(len == 8); l.top = 2500; gl_thumb(&l, 100, &off, &len); assert(off > 0 && off + len <= 100); }
    /* ---- paths ---- */
    fm_init(&m, 10, 14, 30); assert(!strcmp(m.path, "/"));
    char b[FM_PATH];
    fm_set_path(&m, "//a///b//"); assert(!strcmp(m.path, "/a/b")); fm_set_path(&m, ""); assert(!strcmp(m.path, "/")); fm_set_path(&m, "/"); assert(!strcmp(m.path, "/"));
    fm_set_path(&m, "/x"); assert(fm_child_path(&m, "f.txt", b, sizeof b) && !strcmp(b, "/x/f.txt") && fm_parent_path(&m, b, sizeof b) && !strcmp(b, "/"));
    fm_set_path(&m, "/"); assert(fm_child_path(&m, "f", b, sizeof b) && !strcmp(b, "/f") && fm_parent_path(&m, b, sizeof b) && !strcmp(b, "/"));
    fm_set_path(&m, "/a/b/c"); assert(fm_parent_path(&m, b, sizeof b) && !strcmp(b, "/a/b")); fm_set_path(&m, "/a/b"); assert(fm_parent_path(&m, b, sizeof b) && !strcmp(b, "/a"));
    assert(!fm_child_path(&m, "0123456789", b, 10) && fm_child_path(&m, "0123456789", b, 17) && fm_child_path(&m, "0123456789", b, 16) && !fm_child_path(&m, "0123456789", b, 15));   /* "/a/b/0123456789" is 15 characters + NUL */
    assert(!fm_parent_path(&m, b, 3) && !fm_parent_path(&m, b, 4) && fm_parent_path(&m, b, 5));       /* "/a/b": 4 characters + NUL */
    /* ---- sorting against libc ---- */
    { const char *names[] = { "zeta.txt", "Alpha/", "beta.TXT", "docs/", "Apple", "bin/", "ETC/", "readme", "Zoo/", "a.out" }; listing(names, 10); fm_sort(&m, 0);
      const char *want[] = { "Alpha", "bin", "docs", "ETC", "Zoo", "a.out", "Apple", "beta.TXT", "readme", "zeta.txt" };
      for (int i = 0; i < 10; ++i) assert(!strcmp(m.e[i].name, want[i]));
      assert(m.list.sel == 0 && m.n == 10 && m.e[0].is_dir && !m.e[5].is_dir); }
    fm_set_path(&m, "/"); assert(!fm_add(&m, ".", 1, 0, 0) && !fm_add(&m, "..", 1, 0, 0) && !fm_add(&m, "", 0, 0, 0) && fm_add(&m, ".hidden", 0, 1, 2) && fm_add(&m, "...", 0, 1, 2) && m.n == 2);
    { srand(9); for (int round = 0; round < 300; ++round) {
        fm_set_path(&m, "/"); fm_entry ref[FM_MAX]; int rn = 0; int count = rand() % 60;
        for (int i = 0; i < count; ++i) { char nm[20]; int len = 1 + rand() % 8; for (int k = 0; k < len; ++k) nm[k] = (char)('a' + rand() % 26 - (rand() % 3 == 0 ? 32 : 0)); nm[len] = 0; int dup = 0; for (int k = 0; k < rn; ++k) dup |= !strcasecmp(ref[k].name, nm); if (dup) continue;
          int d = rand() % 3 == 0; assert(fm_add(&m, nm, d, (uint32_t)i, i)); strcpy(ref[rn].name, nm); ref[rn].is_dir = d; ++rn; }
        fm_sort(&m, 0); qsort(ref, (size_t)rn, sizeof ref[0], cmp_oracle);
        assert(m.n == rn); for (int i = 0; i < rn; ++i) assert(!strcmp(m.e[i].name, ref[i].name) && m.e[i].is_dir == ref[i].is_dir);
        if (rn) { const char *k = ref[rn / 2].name; char up[24]; strcpy(up, k); for (char *c = up; *c; ++c) if (*c >= 'a' && *c <= 'z') *c -= 32; fm_sort(&m, up); assert(!strcmp(m.e[m.list.sel].name, k)); }   /* keep_name matches ignoring case */
      } }
    fm_set_path(&m, "/"); for (int i = 0; i < FM_MAX + 5; ++i) { char nm[12]; snprintf(nm, sizeof nm, "f%04d", i); fm_add(&m, nm, 0, 0, 0); } assert(m.n == FM_MAX && m.truncated); fm_sort(&m, 0); assert(m.list.n == FM_MAX);
    /* ---- selection ---- */
    { const char *names[] = { "a/", "b", "c" }; listing(names, 3); fm_sort(&m, "c"); assert(fm_selected(&m) && !strcmp(fm_selected(&m)->name, "c") && m.list.sel == 2);
      fm_sort(&m, "missing"); assert(m.list.sel == 0); fm_set_path(&m, "/"); fm_sort(&m, 0); assert(!fm_selected(&m)); }
    /* ---- rename / new folder editing ---- */
    { const char *names[] = { "docs/", "Notes.txt", "todo" }; listing(names, 3); fm_sort(&m, "Notes.txt");
      assert(fm_edit_begin(&m, FM_EDIT_RENAME) && !strcmp(m.edit, "Notes.txt") && m.edit_len == 9 && fm_edit_valid(&m));                                  /* unchanged: the entry itself does not clash with itself */
      assert(fm_edit_key(&m, 8) && fm_edit_key(&m, 127) && !strcmp(m.edit, "Notes.t") && fm_edit_key(&m, 'x') && !strcmp(m.edit, "Notes.tx"));
      for (int i = 0; i < 10; ++i) fm_edit_key(&m, 8); assert(m.edit_len == 0 && !fm_edit_valid(&m) && !fm_edit_key(&m, 8));                                  /* empty is not a name; backspace on empty does nothing */
      const char *bad = "\"*/:<>?\\|"; for (const char *c = bad; *c; ++c) assert(!fm_edit_key(&m, *c)); assert(!fm_edit_key(&m, 0x80) && !fm_edit_key(&m, 7) && !fm_edit_key(&m, 0x101) && m.edit_len == 0);
      for (const char *c = "TODO"; *c; ++c) fm_edit_key(&m, *c); assert(!fm_edit_valid(&m));                                                                  /* another entry has that name (case ignored) */
      fm_edit_key(&m, '2'); assert(fm_edit_valid(&m));
      fm_edit_key(&m, '.'); assert(!fm_edit_valid(&m)); fm_edit_key(&m, 8); fm_edit_key(&m, ' '); assert(!fm_edit_valid(&m)); fm_edit_key(&m, 8);           /* FAT drops trailing dots and spaces */
      fm_edit_cancel(&m); assert(!m.edit_mode && !fm_edit_key(&m, 'a') && !fm_edit_valid(&m));
      fm_edit_begin(&m, FM_EDIT_NEWDIR); assert(!m.edit_len && !fm_edit_valid(&m)); fm_edit_key(&m, '.'); assert(!fm_edit_valid(&m)); fm_edit_key(&m, '.'); assert(!fm_edit_valid(&m)); fm_edit_key(&m, '.'); assert(!fm_edit_valid(&m));
      fm_edit_cancel(&m); fm_edit_begin(&m, FM_EDIT_NEWDIR); for (const char *c = "DOCS"; *c; ++c) fm_edit_key(&m, *c); assert(!fm_edit_valid(&m)); fm_edit_key(&m, '2'); assert(fm_edit_valid(&m));
      fm_edit_cancel(&m); fm_edit_begin(&m, FM_EDIT_NEWDIR); for (int i = 0; i < 100; ++i) fm_edit_key(&m, 'z'); assert(m.edit_len == FM_NAME - 1);                  /* the buffer is bounded */
      fm_set_path(&m, "/"); assert(!fm_edit_begin(&m, FM_EDIT_RENAME) && !fm_edit_begin(&m, 7));                                                              /* nothing to rename */
      listing(names, 3); fm_sort(&m, "docs"); fm_edit_begin(&m, FM_EDIT_RENAME); fm_edit_cancel(&m); for (const char *c = "DOCS"; *c; ++c) { fm_edit_begin(&m, FM_EDIT_RENAME); while (m.edit_len) fm_edit_key(&m, 8); fm_edit_key(&m, 'D'); fm_edit_key(&m, 'O'); fm_edit_key(&m, 'C'); fm_edit_key(&m, 'S'); assert(fm_edit_valid(&m)); break; } }   /* a case-only rename of the same entry is fine */
    /* ---- delete confirmation ---- */
    { const char *names[] = { "a", "b" }; listing(names, 2); fm_sort(&m, 0); assert(fm_ask_delete(&m) == 1 && fm_ask_delete(&m) == 2 && fm_ask_delete(&m) == 1);
      fm_sort(&m, 0); m.list.sel = 1; assert(fm_ask_delete(&m) == 1); fm_sort(&m, "b"); assert(fm_ask_delete(&m) == 1);                                                                       /* a new listing cancels a pending request */
      fm_edit_begin(&m, FM_EDIT_RENAME); assert(m.confirm_delete == 0); fm_set_path(&m, "/"); assert(fm_ask_delete(&m) == 0); }
    /* ---- sizes ---- */
    { char s[12]; fm_format_size(0, s); assert(!strcmp(s, "0 B")); fm_format_size(1023, s); assert(!strcmp(s, "1023 B")); fm_format_size(1024, s); assert(!strcmp(s, "1.0 KB")); fm_format_size(1536, s); assert(!strcmp(s, "1.5 KB"));
      fm_format_size(1024 * 1024 - 1, s); assert(!strcmp(s, "1023.9 KB")); fm_format_size(1024 * 1024, s); assert(!strcmp(s, "1.0 MB")); fm_format_size(5u * 1024 * 1024 + 300000, s); assert(!strcmp(s, "5.2 MB"));
      fm_format_size(0xFFFFFFFFu, s); assert(!strcmp(s, "4096.0 MB") || !strcmp(s, "4095.9 MB")); assert(strlen(s) <= 11); }
    puts("file manager model tests passed");
    return 0;
}
