#ifndef CALDERA_IMODEL_H
#define CALDERA_IMODEL_H
#include <stdint.h>
/* The installer program's model (pure: no system calls, no drawing; host-tested in tests/imodel_test.c). Screens: SCAN (asking the kernel which disks are blank), NODISK (none), CHOOSE (pick a disk),
 * CONFIRM (this will erase the disk: the person must type ERASE, which is what makes the destructive step deliberate), RUNNING (progress), DONE, FAILED. The program feeds it the kernel's answers
 * and the person's keys; it says what to ask the kernel next (the `want` field) and what to show. */
#define IM_MAX_DISKS 4
enum { IM_SCAN = 0, IM_NODISK, IM_CHOOSE, IM_CONFIRM, IM_RUNNING, IM_DONE, IM_FAILED };
enum { IM_WANT_NONE = 0, IM_WANT_LIST, IM_WANT_START, IM_WANT_STATUS };
typedef struct {
    int screen, want;
    int ndisks, sel; uint32_t disk_index[IM_MAX_DISKS], disk_mib[IM_MAX_DISKS];
    char typed[8]; int ntyped;                       /* the confirmation word */
    uint32_t start_index;                            /* the disk index to give START when want == IM_WANT_START */
    uint32_t stage, files, dirs; uint64_t bytes;     /* progress from the kernel */
    int32_t error; char failed[64]; char note[64];
} im_t;
void im_init(im_t *m);                                                             /* SCAN, wanting a LIST */
void im_set_disks(im_t *m, int n, const uint32_t *index, const uint32_t *mib);     /* the kernel's answer to LIST: CHOOSE, or NODISK when n == 0 */
/* A key from the window: Up/Down (INPUT_KEY_*) move the selection, Enter continues, Esc goes back / rescans, letters and Backspace edit the confirmation word. Returns 1 if something changed. */
int im_key(im_t *m, int key);
void im_started(im_t *m, int rc);                                                  /* the kernel's answer to START: RUNNING, or back to CHOOSE with a note */
void im_status(im_t *m, uint32_t state, uint32_t stage, uint32_t files, uint32_t dirs, uint64_t bytes, int32_t error, const char *failed);   /* a STATUS answer */
int im_progress_percent(const im_t *m);                                            /* 0..100: by stage, and within the copy stages by nothing finer (the total is unknown): 5 layout, 10 table, 15 format, 25 mount, 25-85 copying, 95 check, 100 done */
const char *im_stage_name(uint32_t stage);
#endif
