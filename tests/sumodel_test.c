#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/sumodel.h"
static void type(su_t *m, const char *s) { for (; *s; ++s) su_key(m, (unsigned char)*s); }
int main(void) {
    assert(su_name_valid("a") && su_name_valid("caldera-01") && su_name_valid("A-b-9") && su_name_valid("123456789012345678901234"));
    assert(!su_name_valid("") && !su_name_valid("-a") && !su_name_valid("a-") && !su_name_valid("a b") && !su_name_valid("a_b") && !su_name_valid("a.b") && !su_name_valid("1234567890123456789012345") && !su_name_valid("caf\xc3\xa9"));
    su_t m; su_init(&m); assert(m.page == SU_WELCOME && !m.want_apply);
    assert(!su_key(&m, 27) && m.page == SU_WELCOME);                                                   /* nothing before the first page */
    assert(su_key(&m, '\n') && m.page == SU_ZONE && su_key(&m, '\n') && m.page == SU_NAMEPAGE);
    assert(su_key(&m, '\n') && m.page == SU_NAMEPAGE && m.note[0]);                                    /* an empty name is refused with a reason */
    type(&m, "Cal_dera-1 x"); assert(!strcmp(m.name, "caldera-1x") && m.nlen == 10);                    /* lower-cased; other characters ignored */
    assert(su_key(&m, 8) && !strcmp(m.name, "caldera-1") && su_key(&m, 127) && !strcmp(m.name, "caldera-"));
    assert(su_key(&m, '\n') && m.page == SU_NAMEPAGE && m.note[0]);                                    /* trailing hyphen: refused */
    assert(su_key(&m, 8) && su_key(&m, '\n') && m.page == SU_FINISH && !m.note[0] && !m.want_apply);
    assert(su_key(&m, 27) && m.page == SU_NAMEPAGE && !strcmp(m.name, "caldera") && su_key(&m, 27) && m.page == SU_ZONE);           /* back keeps the name */
    assert(su_key(&m, 27) && m.page == SU_WELCOME && su_key(&m, '\n') && m.page == SU_ZONE && su_key(&m, '\n') && m.page == SU_NAMEPAGE && !strcmp(m.name, "caldera"));   /* all the way back and forward again */
    su_key(&m, '\n'); assert(m.page == SU_FINISH); su_key(&m, 27); su_key(&m, 27);                                     /* (to the zone page again for the lines below) */
    su_key(&m, '\n'); su_key(&m, '\n'); assert(m.page == SU_FINISH);
    assert(su_key(&m, '\n') && m.want_apply && m.page == SU_FINISH);                                   /* Enter on Finish asks the program to apply */
    assert(!su_key(&m, 27) && m.page == SU_FINISH);                                                    /* no going back while applying */
    su_applied(&m, 0); assert(m.page == SU_FINISH && !m.want_apply && m.note[0]);
    assert(su_key(&m, '\n') && m.want_apply); su_applied(&m, 1); assert(m.page == SU_APPLIED && !m.want_apply && !m.note[0]);
    assert(!su_key(&m, '\n') && !su_key(&m, 27) && m.page == SU_APPLIED);
    su_init(&m); su_key(&m, '\n'); su_key(&m, '\n'); for (int i = 0; i < 40; ++i) su_key(&m, 'a'); assert(m.nlen == 24 && strlen(m.name) == 24);        /* at most 24 */
    srand(3); long applies = 0;
    for (int run = 0; run < 20000; ++run) {
        su_init(&m);
        for (int step = 0; step < 60; ++step) {
            static const int pool[] = { '\n', '\n', '\n', 27, 8, 'a', 'b', 'Z', '-', '9', ' ', '_' };
            int before = m.page; su_key(&m, pool[rand() % (sizeof pool / sizeof pool[0])]);
            assert(m.nlen == (int)strlen(m.name) && m.nlen < SU_NAME && m.page >= 0 && m.page <= SU_APPLIED);
            if (m.want_apply) { ++applies; assert(m.page == SU_FINISH && su_name_valid(m.name) && before == SU_FINISH); su_applied(&m, rand() % 2); }
            if (m.page == SU_FINISH) assert(su_name_valid(m.name));                                    /* FINISH is never reached with an invalid name */
        }
    }
    assert(applies > 100);
    printf("setup model tests passed (%ld applies in the random walk, never with an invalid name)\n", applies);
    return 0;
}
