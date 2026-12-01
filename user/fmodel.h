#ifndef CALDERA_FMODEL_H
#define CALDERA_FMODEL_H
#include <stdint.h>
#include "guilist.h"
/* The file manager's model: the directory being shown, its sorted entries, the selection and scroll position, and the small text editor used for rename and new folder.
 * Pure code (no system calls): user/files.c lists directories and performs the operations, this file decides what is shown and which name results. */
#define FM_MAX 256
#define FM_NAME 64
#define FM_PATH 128
typedef struct { char name[FM_NAME]; int is_dir; uint32_t size; int64_t mtime; } fm_entry;
enum { FM_EDIT_NONE = 0, FM_EDIT_RENAME = 1, FM_EDIT_NEWDIR = 2 };
typedef struct {
    char path[FM_PATH];
    fm_entry e[FM_MAX]; int n, truncated;
    gl_t list;
    int edit_mode, edit_len; char edit[FM_NAME];
    int confirm_delete;                     /* the selected entry was asked to be deleted once; a second request confirms */
} fm_t;
void fm_init(fm_t *m, int rows, int row_h, int y0);
void fm_set_path(fm_t *m, const char *path);                                            /* normalises: absolute, no trailing slash except "/" */
int fm_add(fm_t *m, const char *name, int is_dir, uint32_t size, int64_t mtime);        /* 1 if added (skips "." and ".."; stops at FM_MAX and sets truncated) */
void fm_sort(fm_t *m, const char *keep_name);                                           /* folders first, then names ignoring case; reselects keep_name if present, else row 0 */
int fm_child_path(const fm_t *m, const char *name, char *out, int cap);                 /* path of an entry in the current directory; 0 if it does not fit */
int fm_parent_path(const fm_t *m, char *out, int cap);                                  /* the directory above (the root's parent is the root) */
const fm_entry *fm_selected(const fm_t *m);
int fm_edit_begin(fm_t *m, int mode);                                                   /* rename starts with the selected name; new folder with an empty one; 0 if nothing to rename */
int fm_edit_key(fm_t *m, int key);                                                      /* printable ASCII appends, backspace deletes; refuses characters FAT cannot hold; returns 1 if the text changed */
int fm_edit_valid(const fm_t *m);                                                       /* non-empty, not "." or "..", no trailing space or dot, no illegal characters, and not already taken (another entry, ignoring case) */
void fm_edit_cancel(fm_t *m);
int fm_ask_delete(fm_t *m);                                                             /* 0 = nothing selected; 1 = asked, press again; 2 = confirmed (the caller deletes) */
void fm_format_size(uint32_t size, char out[12]);                                       /* "12 B", "3.4 KB", "1.2 MB" (at most 11 characters) */
#endif
