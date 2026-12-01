#ifndef CALDERA_MMODEL_H
#define CALDERA_MMODEL_H
#include <stdint.h>
#include "guilist.h"
/* The activity monitor's model: the process list as the kernel reports it, sorted by a chosen column with a stable order, with the selection kept on the same process across refreshes,
 * plus the numbers shown in the header. Pure code (no system calls). */
#define MM_MAX 64
typedef struct { uint32_t pid, ppid, state, caps; uint64_t mem; char name[24]; } mm_proc;
enum { MM_SORT_PID = 0, MM_SORT_MEM = 1, MM_SORT_NAME = 2, MM_SORT_STATE = 3, MM_SORTS = 4 };
typedef struct { mm_proc p[MM_MAX]; int n; int sort; gl_t list; uint32_t sel_pid; } mm_t;
void mm_init(mm_t *m, int rows, int row_h, int y0);
void mm_begin(mm_t *m);                                                                                  /* start a refresh: drop the old rows (the selected pid is remembered) */
int mm_add(mm_t *m, uint32_t pid, uint32_t ppid, uint32_t state, uint32_t caps, uint64_t mem, const char *name);
void mm_end(mm_t *m);                                                                                    /* sort and re-select the remembered pid (or the first row) */
void mm_set_sort(mm_t *m, int sort);                                                                     /* re-sorts at once, keeping the selection */
void mm_select_pid(mm_t *m, uint32_t pid);
const mm_proc *mm_selected(const mm_t *m);
const char *mm_state_text(uint32_t state);                                                               /* "run", "done", "fault", "killed" */
int mm_percent(uint64_t part, uint64_t whole);                                                           /* 0..100, rounded down, 0 when whole is 0 */
void mm_caps_text(uint32_t caps, char out[16]);                                                          /* "DSNBTG" style letters for the capability flags, '-' when absent */
#endif
