#ifndef CALDERA_ARM64_PROCESS_KERNEL_H
#define CALDERA_ARM64_PROCESS_KERNEL_H
#include "process.h"
#include "exception.h"

/* Kernel-only glue for user processes: running them at EL0, and handling exceptions taken from EL0. */
void caldera_console_write(const char *text, UINT64 length);   /* serial console (main.c) */
extern void caldera_enter_user(UINT64 entry, UINT64 user_sp, UINT64 kernel_sp, UINT64 arg0, UINT64 arg1); /* user_entry.S */
/* Trap EL0 floating-point and SIMD use (their registers are not saved per task, so user code must not have them). */
void caldera_user_init(void);
/* Create the process's task; it starts at its entry point when the scheduler dispatches it. */
int caldera_process_spawn(caldera_process *p);
#include "../../gfx/winsrv.h"
INT64 caldera_gui_snapshot(UINT32 pid);                          /* copy the screen aside; width << 16 | height, or a CALDERA_E_* error */
INT64 caldera_gui_read_rows(caldera_process *p, UINT32 y0, UINT32 rows, UINT64 uva);   /* rows copied, or an error */
void caldera_gui_screen(UINT32 *w, UINT32 *h);                 /* the desktop's size (0 0 when no desktop is running) */
winsrv *caldera_gui_winsrv(void);                   /* the desktop session's window table (0 when no desktop is running); defined in compositor_task.c */
/* Terminate a process from outside: stops its task and marks it KILLED. */
int caldera_process_kill(caldera_process *p);
/* ---- programs on disk ---- */
struct caldera_fat;
/* Tell the process layer which mounted FAT volume and page allocator exec reads programs from. Pass 0 to detach (the table is
 * reaped first). The volume must stay mounted, and must not be used by anything else, while programs run. */
void caldera_exec_set_volume(struct caldera_fat *fs, caldera_pmm *pmm);
/* Load the ELF executable at `path` on that volume, start it, and return its pid (or a CALDERA_E_* error). `parent` is 0 for
 * the kernel itself. The process lives in a fixed table of CALDERA_PROCESS_TABLE slots. */
#define CALDERA_PROCESS_TABLE 16
INT64 caldera_exec(const char *path, UINT64 arg, UINT32 caps);      /* x0 = arg, no arguments, standard descriptors on the console */
/* Like caldera_exec with an argument vector: `args` holds `argc` NUL-terminated strings back to back. */
INT64 caldera_exec_args(const char *path, UINT32 argc, const char *args, UINT32 args_len, UINT32 caps);
caldera_process *caldera_process_lookup(UINT32 pid);
/* Free the pages and slots of every finished process whose parent is gone or is the kernel. Returns how many. */
UINT32 caldera_process_reap_orphans(void);
UINT32 caldera_process_table_used(void);
UINT32 caldera_process_running_count(void);                       /* processes that have not exited or been killed */
void caldera_exec_set_net(const struct caldera_net_ops *ops);   /* the socket service for programs (0 = none) */

/* Handle a synchronous exception taken from EL0 (vector 8): a system call returns 1 after storing the
 * result in the frame; anything else kills only the faulting process and does not return. Returns 0 if
 * no process is running (the caller then treats it as fatal). */
int caldera_user_sync_exception(caldera_exception_frame *frame);
#endif
