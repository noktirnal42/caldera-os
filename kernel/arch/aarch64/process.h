#ifndef CALDERA_ARM64_PROCESS_H
#define CALDERA_ARM64_PROCESS_H
#include "pmm.h"
#include "pagetable.h"
#include "../../ipc.h"
#include "../../abi.h"
#include "../../elf.h"
#include "../../vfs.h"
#include "../../path.h"

/* A user process: its own address space, a table of capability handles, and the syscall logic.
 * Nothing here touches CPU state, so it is host-testable; kernel-side glue (entering EL0, exception
 * routing, blocking) lives in process_kernel.c and is injected through caldera_sys_ops. */
typedef enum { PROC_FREE = 0, PROC_READY, PROC_EXITED, PROC_FAULTED, PROC_KILLED } caldera_proc_state;
typedef struct { caldera_channel *channel; UINT32 rights; } caldera_handle;
#define CALDERA_PROC_BLOCKS 64
typedef struct { UINT64 base, pages; } caldera_proc_block;

typedef struct caldera_process {
    UINT32 pid;
    UINT32 parent_pid;             /* 0 for programs started by the kernel */
    char name[CALDERA_PROC_NAME];  /* program file name without directory, for process listings */
    volatile caldera_proc_state state;
    UINT32 flags;                  /* CALDERA_CAP_* */
    INT64 exit_code;
    UINT64 fault_esr, fault_far, fault_elr;
    UINT64 entry, user_sp, arg, arg1;   /* arg -> x0 (argc for spawned programs), arg1 -> x1 (argv) */
    UINT64 stack_pa;                    /* physical address of the stack's lowest page, for writing arguments */
    caldera_fdtable fds;
    char cwd[CALDERA_PATH_MAX];         /* working directory: always absolute and normalised; relative paths resolve against it */
    int task;                      /* scheduler slot, or -1 */
    UINT64 user_rw_attrs;          /* page attributes for user read/write memory (for shared mappings) */
    caldera_pt pt;                 /* private tree: shared kernel mappings plus this process's user window */
    caldera_handle handles[CALDERA_PROC_HANDLES];
    caldera_proc_block blocks[CALDERA_PROC_BLOCKS]; /* every page this process owns (image, stack, tables) */
    UINT32 block_count;
    caldera_pmm *pmm;
    volatile int in_syscall;       /* executing a system call (it can only be interrupted at a blocking point) */
    volatile int safe_wait;        /* ... and that blocking point is one where abandoning the process loses nothing (pipe, console, socket, wait, sleep) */
} caldera_process;

/* Build a process from a flat image (see abi.h): copies text and initial data into fresh pages, adds a
 * zeroed bss and stack, maps them in a private fork of `kernel_pt`, and leaves it READY. Any malformed
 * image, or a shortage of memory, returns 0 with every page released. `arg` arrives in x0. */
int caldera_process_create(caldera_process *p, caldera_pmm *pmm, const caldera_pt *kernel_pt,
                           const caldera_mair_index *mair, const void *image, UINT64 image_size,
                           UINT64 arg, UINT32 flags);
/* Build a process from an ELF64 AArch64 executable (see elf.h): every PT_LOAD segment gets its own zeroed pages, its file bytes
 * copied in, and permissions taken from its flags (execute -> read/execute, write -> read/write, else read-only), plus the stack.
 * Rejects anything the ELF validator refuses, and releases every page on any failure. `arg` arrives in x0. */
int caldera_process_create_elf(caldera_process *p, caldera_pmm *pmm, const caldera_pt *kernel_pt,
                               const caldera_mair_index *mair, const void *file, UINT64 size, UINT64 arg, UINT32 flags);
/* Lay out argc and argv on a freshly created process's stack: `args` is `argc` NUL-terminated strings back to back. Sets the
 * initial stack pointer and the x0/x1 values (argc, argv). Fails (0) if it does not fit the first stack page or arguments are malformed. */
int caldera_process_set_args(caldera_process *p, UINT32 argc, const char *args, UINT32 args_len);
/* Free every page the process owns. Only call once its task has finished and its tables are not
 * loaded in TTBR0. Idempotent. */
void caldera_process_destroy(caldera_process *p);
/* Give the process a capability: handle `slot` refers to `channel` with `rights`. */
int caldera_process_grant(caldera_process *p, UINT32 slot, caldera_channel *channel, UINT32 rights);

/* User memory access by software page-table walk, never by trusting the pointer: every page of the range
 * must be mapped and EL0-accessible (and writable for copy_out), whatever the active TTBR0 is. 1 on
 * success, 0 if any byte is not accessible; nothing is transferred on failure. */
/* Map `pages` pages of memory the process does not own (a window server buffer) into its address space at `uva` (page-aligned, outside the image/stack window,
 * in the same private page-table window as the image). The pages are not freed with the process. 1 on success. */
int caldera_process_map_shared(caldera_process *p, UINT64 uva, UINT64 pa, UINT64 pages);
void caldera_process_unmap_shared(caldera_process *p, UINT64 uva, UINT64 pages);
int caldera_process_copy_in(const caldera_process *p, void *dst, UINT64 uva, UINT64 n);
int caldera_process_copy_out(const caldera_process *p, UINT64 uva, const void *src, UINT64 n);

/* The network service behind the socket system calls (all return CALDERA_E_* errors; CALDERA_E_AGAIN means sleep on *key and retry). */
typedef struct caldera_net_ops {
    int (*socket)(int type);                                                       /* a socket id, or an error */
    int (*bind)(int id, UINT16 port);
    int (*connect)(int id, UINT32 ip, UINT16 port, const void **key);              /* 0 connected, E_AGAIN in progress */
    int (*sendto)(int id, const void *data, UINT32 length, UINT32 ip, UINT16 port);
    int (*recvfrom)(int id, void *buf, UINT32 capacity, UINT32 *ip, UINT16 *port, const void **key);   /* datagram length, or E_AGAIN */
    int (*set_timeout)(int id, UINT32 ms);
    int (*listen)(int id, UINT16 port);
    int (*accept)(int id, int *new_id, const void **key);                         /* 0 with *new_id, E_AGAIN, or an error */
    int (*sendto6)(int id, const void *data, UINT32 length, const UINT8 ip[16], UINT16 port);
    int (*recvfrom6)(int id, void *buf, UINT32 capacity, UINT8 ip[16], UINT16 *port, const void **key);   /* datagram length, or E_AGAIN */
    int (*connect6)(int id, const UINT8 ip[16], UINT16 port, const void **key);    /* 0 connected, E_AGAIN in progress */
    int (*ping6)(const UINT8 dst[16], UINT32 timeout_ms, const void **key);       /* round trip in ms, E_AGAIN while waiting, E_TIMEDOUT */
    void (*info6)(caldera_net6_info *info);
} caldera_net_ops;

/* Services the syscall layer needs from the kernel. */
typedef struct {
    void (*console)(const char *text, UINT64 length);  /* sanitised debug text */
    int (*block)(const void *key);                      /* sleep until woken; nonzero if resumed, 0 if it cannot block */
    void (*wake)(const void *key);
    void (*yield)(void);
    void (*exit)(caldera_process *p);                   /* does not return in the kernel */
    /* Start the program at `path` for `parent` with capability flags `caps` and `argc` arguments held as consecutive NUL-terminated
     * strings in `args` (`args_len` bytes). Returns the child's pid, or a CALDERA_E_* error. */
    INT64 (*spawn)(caldera_process *parent, const char *path, UINT32 argc, const char *args, UINT32 args_len, UINT32 caps);
    caldera_vfs *vfs;                                   /* the file system for the file, directory and pipe system calls */
    /* Look at child `pid` of `parent`. 0: it finished (status filled, *faulted set, and it is reaped); 1: still running, sleep on *key;
     * negative: CALDERA_E_NOCHILD. */
    int (*wait)(caldera_process *parent, UINT64 pid, INT64 *status, int *faulted, const void **key);
    UINT64 (*now_ms)(void);                             /* monotonic milliseconds; 0 callback: the time syscalls return E_NOSYS */
    int (*sleep_ms)(UINT64 ms);                         /* sleep the calling task; 0 if it cannot */
    INT64 (*kill)(caldera_process *parent, UINT64 pid);   /* 0: the kill call returns E_NOSYS */
    const caldera_net_ops *net;                         /* 0: no network, the socket calls return E_NONET */
    /* Fill `buf` (kernel memory) with `len` <= CALDERA_GETRANDOM_MAX random bytes. 0, or CALDERA_E_NORANDOM / another error. 0 callback: getrandom returns E_NOSYS. */
    int (*getrandom)(void *buf, UINT64 len, UINT32 flags);
    /* A/B kernel slots (needs CALDERA_CAP_BOOT, checked by the caller): op as in CALDERA_SYS_BOOTSLOT; `buf` is a kernel buffer (the status struct, or the path). 0 callback: E_NOSYS. */
    INT64 (*bootslot)(caldera_process *p, UINT32 op, void *buf, UINT64 arg);
    /* Wall clock: op 0 fills a caldera_clock_info; op 1 sets the time (arg microseconds, buf points to the UINT32 source) and returns 0 or CALDERA_E_INVAL; op 2 adjusts (arg: signed microseconds, buf: the UINT32 source): 1 slewing, 0 stepped, negative refused;
     op 3 fills a caldera_time_info; op 4 sets the time zone from the TZif file in buf (arg: length); op 5 notes a leap indicator (arg 0-3); op 6 fills a caldera_zone_query. 0 callback: E_NOSYS. */
    INT64 (*clock)(UINT32 op, UINT64 arg, void *buf);
    /* Desktop windows (CALDERA_SYS_WINDOW): the arguments are passed through after the CALDERA_CAP_GUI check; 0 callback: E_NOSYS. */
    INT64 (*window)(caldera_process *p, UINT64 op, UINT64 a1, UINT64 a2, UINT64 a3);
    /* System and process information for CALDERA_SYS_SYSINFO. sysinfo fills everything except abi_version and syscall_max (the syscall layer sets those). procinfo fills
     * entry `index` among the processes that exist (any state) and returns 1, or 0 past the end. 0 callbacks: E_NOSYS. */
    void (*sysinfo)(caldera_sysinfo *out);
    int (*procinfo)(UINT32 index, caldera_procinfo *out);
    /* The installer (needs CALDERA_CAP_INSTALL, checked by the caller): op as in CALDERA_SYS_INSTALL; `buf` is a kernel buffer (caldera_install_disks or caldera_install_status). 0 callback: E_NOSYS. */
    INT64 (*install)(caldera_process *p, UINT32 op, void *buf, UINT64 arg);
} caldera_sys_ops;

/* Run one syscall for `p`. `args` are x0-x5. Returns the value for x0. */
INT64 caldera_syscall(caldera_process *p, UINT64 number, const UINT64 args[6], const caldera_sys_ops *ops);
#endif
