#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/emodel.h"
#define ROWS 6
#define COLS 12
static em_t e;
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c - 'a' + 10; }
static int unhex(const char *h, unsigned char *out) { if (h[0] == '-') return 0; int n = 0; for (; h[n * 2]; ++n) out[n] = (unsigned char)(hexval(h[n * 2]) * 16 + hexval(h[n * 2 + 1])); return n; }
static void text_of(char *out, int *n) { memcpy(out, e.buf, (size_t)e.len); *n = e.len; }
int main(int argc, char **argv) {
    /* ---- hand-checked behaviours ---- */
    em_init(&e); em_load(&e, "ab\ncd\r\nef\rgh\tx\n\x01\xff", 17);
    assert(!strncmp(e.buf, "ab\ncd\nef\ngh  x\n??", 17) && e.len == 17 && e.tabs_converted == 1 && e.replaced == 2 && !e.dirty && e.cur == 0 && em_lines(&e) == 5);
    em_load(&e, "", 0); assert(e.len == 0 && em_lines(&e) == 1 && em_line_len(&e, 0) == 0 && !em_backspace(&e) && !em_delete(&e));
    em_init(&e); assert(em_insert(&e, 'a') && em_insert(&e, 'b') && em_insert(&e, '\n') && em_insert(&e, 'c') && !strncmp(e.buf, "ab\nc", 4) && e.dirty && e.cur == 4);
    assert(!em_insert(&e, 7) && !em_insert(&e, 0x80) && !em_insert(&e, 127) && !em_insert(&e, '\t') && !em_insert(&e, '\r') && e.len == 4);              /* only printable ASCII and newline can be typed */
    int l, c; em_cursor_pos(&e, &l, &c); assert(l == 1 && c == 1);
    em_left(&e); em_left(&e); assert(e.cur == 2); em_left(&e); em_left(&e); em_left(&e); assert(e.cur == 0); em_right(&e); em_right(&e); em_right(&e); assert(e.cur == 3);   /* left/right cross line ends */
    em_text_end(&e); em_right(&e); assert(e.cur == 4);
    /* sticky column: a long line, a short one, a long one: the column comes back */
    em_load(&e, "abcdefgh\nxy\nabcdefgh", 20); em_set_cursor(&e, 0, 6); em_down(&e); em_cursor_pos(&e, &l, &c); assert(l == 1 && c == 2); em_down(&e); em_cursor_pos(&e, &l, &c); assert(l == 2 && c == 6);
    em_up(&e); em_up(&e); em_up(&e); em_cursor_pos(&e, &l, &c); assert(l == 0 && c == 6);                                                              /* up on the first line stays */
    em_down(&e); em_left(&e); em_down(&e); em_cursor_pos(&e, &l, &c); assert(l == 2 && c == 1);                                                          /* any other key forgets the sticky column */
    em_home(&e); em_cursor_pos(&e, &l, &c); assert(c == 0); em_end(&e); em_cursor_pos(&e, &l, &c); assert(c == 8);
    em_page(&e, -100); em_cursor_pos(&e, &l, &c); assert(l == 0); em_page(&e, 100); em_cursor_pos(&e, &l, &c); assert(l == 2);
    em_set_cursor(&e, 99, 99); em_cursor_pos(&e, &l, &c); assert(l == 2 && c == 8); em_set_cursor(&e, -5, -5); assert(e.cur == 0);
    /* backspace and delete join lines */
    em_load(&e, "ab\ncd", 5); em_set_cursor(&e, 1, 0); assert(em_backspace(&e) && e.len == 4 && !strncmp(e.buf, "abcd", 4) && e.cur == 2);
    em_load(&e, "ab\ncd", 5); em_set_cursor(&e, 0, 2); assert(em_delete(&e) && !strncmp(e.buf, "abcd", 4) && e.cur == 2); em_text_end(&e); assert(!em_delete(&e));
    /* a full buffer refuses input, and a load is truncated */
    em_init(&e); e.cap = 3; assert(em_insert(&e, 'a') && em_insert(&e, 'b') && em_insert(&e, 'c') && !em_insert(&e, 'd') && !em_insert(&e, '\n') && e.len == 3);
    em_load(&e, "abcdef", 6); assert(e.len == 3 && e.cap == 3);
    /* scrolling */
    em_init(&e); for (int i = 0; i < 30; ++i) { em_insert(&e, 'x'); em_insert(&e, '\n'); }
    em_scroll_to_cursor(&e, 10, 20); assert(e.top == 21); em_text_start(&e); em_scroll_to_cursor(&e, 10, 20); assert(e.top == 0);
    em_set_cursor(&e, 12, 0); em_scroll_to_cursor(&e, 10, 20); assert(e.top == 3); em_set_cursor(&e, 4, 0); em_scroll_to_cursor(&e, 10, 20); assert(e.top == 3); em_set_cursor(&e, 3, 0); em_scroll_to_cursor(&e, 10, 20); assert(e.top == 3);
    em_scroll(&e, -100, 10); assert(e.top == 0); em_scroll(&e, 1000, 10); assert(e.top == em_lines(&e) - 1);
    em_load(&e, "0123456789012345678901234567890123456789", 40); em_text_end(&e); em_scroll_to_cursor(&e, 10, 20); assert(e.left == 21); em_home(&e); em_scroll_to_cursor(&e, 10, 20); assert(e.left == 0);
    assert(em_line_of(&e, 0) == 0 && em_line_of(&e, 1000) == 0);
    /* ---- sessions checked against the independent reference (tools/gen_edit_vectors.py) ---- */
    long cases = 0, steps = 0;
    if (argc > 1) {
        FILE *f = fopen(argv[1], "r"); assert(f);
        static char line[400000]; static unsigned char data[200000];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            if (!strncmp(line, "case ", 5)) {
                int cap; char *hex = line + 5; cap = (int)strtol(hex, &hex, 10); ++hex; int n = unhex(hex, data);
                em_init(&e); e.cap = cap; em_load(&e, (const char *)data, n); ++cases; continue;
            }
            if (!strncmp(line, "end ", 4)) {
                char *p = line + 4; char *sp = strchr(p, ' '); *sp = 0; static unsigned char want[200000]; int wn = unhex(p, want); int tabs = atoi(sp + 1); char *s2 = strchr(sp + 1, ' '); int rep = atoi(s2 + 1);
                char got[EM_MAX]; int gn; text_of(got, &gn); assert(gn == wn && !memcmp(got, want, (size_t)wn)); (void)tabs; (void)rep; continue;
            }
            char op = line[0]; char *arrow = strstr(line, "=> "); int arg1 = 0, arg2 = 0; if (line[1] == ' ' && line + 2 < arrow) sscanf(line + 2, "%d %d", &arg1, &arg2);
            int acc_want, l_want, c_want, top_want, left_want, len_want, dirty_want; sscanf(arrow + 3, "%d %d %d %d %d %d %d", &acc_want, &l_want, &c_want, &top_want, &left_want, &len_want, &dirty_want);
            int acc = 1;
            switch (op) {
            case 'i': acc = em_insert(&e, arg1); break; case 'b': acc = em_backspace(&e); break; case 'd': acc = em_delete(&e); break;
            case 'L': em_left(&e); break; case 'R': em_right(&e); break; case 'U': em_up(&e); break; case 'D': em_down(&e); break;
            case 'H': em_home(&e); break; case 'E': em_end(&e); break; case 'T': em_text_start(&e); break; case 'Z': em_text_end(&e); break;
            case 'P': em_page(&e, arg1); break; case 'C': em_set_cursor(&e, arg1, arg2); break; case 'W': em_scroll(&e, arg1, ROWS); break;
            default: assert(0);
            }
            if (op != 'W') em_scroll_to_cursor(&e, ROWS, COLS);
            int l, c; em_cursor_pos(&e, &l, &c);
            if (acc != acc_want || l != l_want || c != c_want || e.top != top_want || e.left != left_want || e.len != len_want || e.dirty != dirty_want) {
                printf("MISMATCH case %ld step %ld op %c: got acc=%d l=%d c=%d top=%d left=%d len=%d dirty=%d, want %d %d %d %d %d %d %d\n", cases, steps, op, acc, l, c, e.top, e.left, e.len, e.dirty, acc_want, l_want, c_want, top_want, left_want, len_want, dirty_want); return 1;
            }
            ++steps;
        }
        fclose(f);
        printf("editor model agrees with the reference on %ld sessions (%ld operations)\n", cases, steps);
    }
    puts("editor model tests passed");
    return 0;
}
