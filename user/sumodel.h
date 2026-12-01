#ifndef CALDERA_SUMODEL_H
#define CALDERA_SUMODEL_H
#include <stdint.h>
/* The first-run setup assistant's flow (pure; host-tested in tests/sumodel_test.c): Welcome, Time zone, Computer name, Finish. The zone list itself is the settings app's model (smodel.c) driven by the program;
 * this model owns the page, the computer name and its rules, and says when to apply. A computer name is 1-24 characters of letters, digits and hyphens, not starting or ending with a hyphen; it is kept in lower case. */
#define SU_NAME 25
enum { SU_WELCOME = 0, SU_ZONE, SU_NAMEPAGE, SU_FINISH, SU_APPLIED };
typedef struct { int page; char name[SU_NAME]; int nlen; int want_apply; char note[48]; } su_t;
void su_init(su_t *m);
int su_name_valid(const char *s);                          /* 1 if s is an acceptable computer name */
/* Enter (next / apply), Esc (back), and typing on the name page. On the zone page the program handles the zone keys itself and calls su_key only for Enter and Esc. Returns 1 if something changed. */
int su_key(su_t *m, int key);
void su_applied(su_t *m, int ok);                          /* the program's report after it tried to apply: APPLIED, or back to FINISH with a note */
#endif
