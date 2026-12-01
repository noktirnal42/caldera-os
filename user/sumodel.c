#include "sumodel.h"
static void note(su_t *m, const char *s) { int i = 0; for (; s && s[i] && i < 47; ++i) m->note[i] = s[i]; m->note[i] = 0; }
void su_init(su_t *m) { char *c = (char *)m; for (unsigned i = 0; i < sizeof *m; ++i) c[i] = 0; m->page = SU_WELCOME; }
int su_name_valid(const char *s) {
    int n = 0; for (; s[n]; ++n) { char c = s[n]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return 0; }
    return n >= 1 && n < SU_NAME && s[0] != '-' && s[n - 1] != '-';
}
int su_key(su_t *m, int key) {
    if (m->page == SU_APPLIED) return 0;
    if (key == '\n') {
        note(m, "");
        if (m->page == SU_WELCOME) { m->page = SU_ZONE; return 1; }
        if (m->page == SU_ZONE) { m->page = SU_NAMEPAGE; return 1; }
        if (m->page == SU_NAMEPAGE) { if (!su_name_valid(m->name)) { note(m, "USE 1-24 LETTERS, DIGITS OR HYPHENS"); return 1; } m->page = SU_FINISH; return 1; }
        if (m->page == SU_FINISH) { m->want_apply = 1; return 1; }
    }
    if (key == 27) { note(m, ""); if (m->page > SU_WELCOME && !m->want_apply) { --m->page; return 1; } return 0; }
    if (m->page == SU_NAMEPAGE) {
        if (key == 8 || key == 127) { if (m->nlen) { m->name[--m->nlen] = 0; note(m, ""); return 1; } return 0; }
        if (key >= 'A' && key <= 'Z') key += 32;
        if (((key >= 'a' && key <= 'z') || (key >= '0' && key <= '9') || key == '-') && m->nlen < SU_NAME - 1) { m->name[m->nlen++] = (char)key; m->name[m->nlen] = 0; note(m, ""); return 1; }
    }
    return 0;
}
void su_applied(su_t *m, int ok) { m->want_apply = 0; if (ok) { m->page = SU_APPLIED; note(m, ""); } else { m->page = SU_FINISH; note(m, "COULD NOT SAVE THE SETTINGS"); } }
