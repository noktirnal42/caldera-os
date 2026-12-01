#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/imodel.h"
#include "../kernel/input_core.h"
static void keys(im_t *m, const char *s) { for (; *s; ++s) im_key(m, (unsigned char)*s); }
static im_t at_confirm(int disks, int pick) {
    im_t m; im_init(&m); uint32_t idx[4] = { 3, 5, 6, 9 }, mib[4] = { 128, 256, 512, 1024 };
    im_set_disks(&m, disks, idx, mib); for (int i = 0; i < pick; ++i) im_key(&m, INPUT_KEY_DOWN); im_key(&m, '\n'); return m;
}
int main(void) {
    im_t m; im_init(&m); assert(m.screen == IM_SCAN && m.want == IM_WANT_LIST);
    im_set_disks(&m, 0, 0, 0); assert(m.screen == IM_NODISK && m.want == IM_WANT_NONE);
    assert(!im_key(&m, '\n') && !im_key(&m, INPUT_KEY_DOWN) && im_key(&m, 27) && m.screen == IM_SCAN && m.want == IM_WANT_LIST);            /* Esc rescans */
    uint32_t idx[4] = { 3, 5, 6, 9 }, mib[4] = { 128, 256, 512, 1024 };
    im_set_disks(&m, 2, idx, mib); assert(m.screen == IM_CHOOSE && m.ndisks == 2 && m.sel == 0 && m.disk_index[1] == 5 && m.disk_mib[1] == 256);
    assert(!im_key(&m, INPUT_KEY_UP));                                                                                                       /* already at the top */
    assert(im_key(&m, INPUT_KEY_DOWN) && m.sel == 1 && !im_key(&m, INPUT_KEY_DOWN) && m.sel == 1 && im_key(&m, INPUT_KEY_UP) && m.sel == 0);  /* clamped at both ends */
    im_set_disks(&m, 9, idx, mib); assert(m.ndisks == IM_MAX_DISKS);                                                                         /* more disks than the model holds */
    m.sel = 3; im_set_disks(&m, 2, idx, mib); assert(m.sel == 0);                                                                            /* a selection that no longer exists */
    assert(im_key(&m, 27) && m.screen == IM_SCAN && m.want == IM_WANT_LIST);
    /* the confirmation: nothing destructive is asked of the kernel until ERASE has been typed */
    m = at_confirm(2, 1); assert(m.screen == IM_CONFIRM && m.ntyped == 0 && m.want == IM_WANT_NONE);
    assert(im_key(&m, '\n') && m.want == IM_WANT_NONE && m.note[0]);                                                                         /* Enter with nothing typed */
    keys(&m, "eras"); assert(m.ntyped == 4 && !strcmp(m.typed, "ERAS")); assert(im_key(&m, '\n') && m.want == IM_WANT_NONE);                    /* too short */
    keys(&m, "e"); assert(!strcmp(m.typed, "ERASE")); assert(!im_key(&m, 'x') && m.ntyped == 5);                                              /* at most five characters */
    assert(im_key(&m, 8) && !strcmp(m.typed, "ERAS") && im_key(&m, 127) && !strcmp(m.typed, "ERA")); keys(&m, "se"); assert(!strcmp(m.typed, "ERASE"));
    assert(im_key(&m, '\n') && m.want == IM_WANT_START && m.start_index == 5);                                                                 /* the second disk: kernel index 5 */
    m = at_confirm(1, 0); keys(&m, "ERASX"); assert(im_key(&m, '\n') && m.want == IM_WANT_NONE);                                              /* wrong word */
    { static const char *const wrong[] = { "XRASE", "EXASE", "ERXSE", "ERAXE", "ERASX", "ERASA", "SAREE", "EEEEE" }; for (unsigned i = 0; i < 8; ++i) { m = at_confirm(1, 0); keys(&m, wrong[i]); assert(im_key(&m, '\n') && m.want == IM_WANT_NONE && m.screen == IM_CONFIRM); } }   /* every position matters */
    m = at_confirm(1, 0); keys(&m, "ER4S"); assert(m.ntyped == 3 && !strcmp(m.typed, "ERS"));                                                 /* digits and punctuation are ignored */
    m = at_confirm(1, 0); assert(!im_key(&m, 8)); keys(&m, "ERASE"); assert(im_key(&m, 27) && m.screen == IM_CHOOSE && m.ntyped == 0 && !m.typed[0]); im_key(&m, '\n'); assert(m.ntyped == 0 && m.want == IM_WANT_NONE);   /* Esc goes back and forgets */
    /* the kernel's answer to START */
    m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, 0); assert(m.screen == IM_RUNNING && m.want == IM_WANT_STATUS && m.stage == 1);
    assert(!im_key(&m, 27) && !im_key(&m, '\n') && m.screen == IM_RUNNING);                                                                    /* keys do nothing while installing */
    m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, -6); assert(m.screen == IM_CHOOSE && m.want == IM_WANT_LIST && !strncmp(m.note, "THAT DISK", 9) && m.ntyped == 0);
    m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, -5); assert(!strncmp(m.note, "AN INSTALLATION", 15));
    m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, -9); assert(!strncmp(m.note, "THE INSTALLATION COULD NOT", 26));
    /* progress */
    m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, 0);
    static const int want_pct[] = { 0, 5, 10, 15, 25, 30, 60, 95 };
    for (uint32_t st = 1; st < 8; ++st) { im_status(&m, 1, st, st * 3, st, st * 1000ull, 0, ""); assert(m.screen == IM_RUNNING && m.stage == st && m.files == st * 3 && m.dirs == st && m.bytes == st * 1000ull && m.want == IM_WANT_STATUS && im_progress_percent(&m) == want_pct[st]); }
    im_status(&m, 1, 99, 0, 0, 0, 0, ""); assert(im_progress_percent(&m) == 0 && !strcmp(im_stage_name(99), "WORKING"));
    assert(!strcmp(im_stage_name(0), "STARTING") && !strcmp(im_stage_name(6), "COPYING THE SYSTEM") && !strcmp(im_stage_name(7), "CHECKING THE NEW VOLUMES"));
    im_status(&m, 2, 7, 196, 16, 1362611, 0, ""); assert(m.screen == IM_DONE && m.want == IM_WANT_NONE && im_progress_percent(&m) == 100 && m.files == 196);
    assert(!im_key(&m, 27) && !im_key(&m, '\n') && m.screen == IM_DONE);                                                                       /* done stays done */
    im_status(&m, 1, 3, 9, 9, 9, 0, ""); assert(m.screen == IM_DONE && m.stage == 7 && m.files == 196);                                                                          /* a late status changes nothing outside RUNNING */
    m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, 0); im_status(&m, 3, 6, 10, 2, 5000, -6, "/BIN/SOMETHING.ELF");
    assert(m.screen == IM_FAILED && m.error == -6 && !strcmp(m.failed, "/BIN/SOMETHING.ELF") && m.stage == 6);
    assert(im_key(&m, 27) && m.screen == IM_SCAN && m.want == IM_WANT_LIST);
    { char longp[200]; memset(longp, 'p', 199); longp[199] = 0; m = at_confirm(1, 0); keys(&m, "ERASE"); im_key(&m, '\n'); im_started(&m, 0); im_status(&m, 3, 6, 0, 0, 0, -6, longp); assert(strlen(m.failed) == 63); }
    /* property: whatever keys arrive in whatever order, START is only ever asked for after exactly ERASE was typed on the confirmation screen, with the selected disk */
    srand(11); long starts = 0;
    for (int run = 0; run < 20000; ++run) {
        im_init(&m); int n = rand() % 6; if (n) im_set_disks(&m, n, idx, mib); else im_set_disks(&m, 0, 0, 0);
        for (int step = 0; step < 40; ++step) {
            static const int pool[] = { INPUT_KEY_UP, INPUT_KEY_DOWN, '\n', 27, 8, 127, 'E', 'R', 'A', 'S', 'e', 'x', '1', ' ' };
            if (m.screen == IM_CONFIRM && rand() % 3 == 0) { while (m.ntyped) im_key(&m, 8); keys(&m, "ERASE"); }                                    /* make confirmed starts common enough to check */
            int k = pool[rand() % (sizeof pool / sizeof pool[0])]; int before = m.screen; char typed[8]; strcpy(typed, m.typed); int sel = m.sel;
            im_key(&m, k);
            if (m.want == IM_WANT_START) { ++starts; assert(before == IM_CONFIRM && k == '\n' && !strcmp(typed, "ERASE") && m.start_index == m.disk_index[sel]); m.want = IM_WANT_NONE; im_started(&m, rand() % 3 ? 0 : -6); }
            assert(m.ntyped == (int)strlen(m.typed) && m.ntyped <= 5 && m.sel >= 0 && (m.ndisks == 0 || m.sel < m.ndisks));
            if (m.screen == IM_RUNNING && rand() % 5 == 0) im_status(&m, rand() % 4, (uint32_t)(rand() % 9), 1, 1, 1, 0, "x");
            if (m.want == IM_WANT_LIST && rand() % 2) { if (n) im_set_disks(&m, n, idx, mib); else im_set_disks(&m, 0, 0, 0); }
        }
    }
    assert(starts > 100);
    printf("installer model tests passed (%ld confirmed starts in the random walk, never without ERASE)\n", starts);
    return 0;
}
