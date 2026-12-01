#ifndef CALDERA_VFS_H
#define CALDERA_VFS_H
#include "../bootloader/uefi.h"
#include "abi.h"
#include "tty.h"

/* A small VFS: per-process file-descriptor tables over a shared pool of open-file objects, so duplicated and inherited
 * descriptors share one offset (as on Unix). Objects are the console, files and directories on a backing filesystem reached
 * through caldera_vfs_ops, and pipes. Nothing here sleeps: an operation that would block returns CALDERA_E_AGAIN with a wait
 * key, the caller sleeps on the key and retries, and the VFS calls the waker whenever pipe state changes. Not thread-safe:
 * the caller serialises (the kernel runs system calls with IRQs masked). */
#define CALDERA_VFS_OBJECTS 192u
#define CALDERA_VFS_PIPES 12u
#define CALDERA_VFS_PIPE_BYTES 4096u
#define CALDERA_VFS_PTYS 4u
#define CALDERA_VFS_PTY_OUT 1024u

typedef struct {
    UINT64 size;
    int is_dir;
    INT64 mtime, ctime;                  /* seconds since 1970 UTC, 0 if unknown */
} caldera_vfs_stat;
typedef struct {
    char name[256];
    UINT32 size;
    int is_dir;
    INT64 mtime;
} caldera_vfs_dirent;

/* The backing filesystem. Every call returns 0 or a CALDERA_E_* error (negative). `readdir` returns 1 with *out filled for the
 * index-th entry, 0 past the end. `create` makes an empty file or empties an existing one. Paths are absolute. */
typedef struct {
    void *ctx;
    int (*stat)(void *ctx, const char *path, caldera_vfs_stat *st);
    int (*read)(void *ctx, const char *path, UINT64 offset, void *buf, UINT32 length, UINT32 *done);
    int (*write_at)(void *ctx, const char *path, UINT64 offset, const void *data, UINT32 length, UINT32 *done);
    int (*create)(void *ctx, const char *path);
    int (*mkdir)(void *ctx, const char *path);
    int (*remove)(void *ctx, const char *path);
    int (*readdir)(void *ctx, const char *dir, UINT32 index, caldera_vfs_dirent *out);
    int (*rename)(void *ctx, const char *from, const char *to);       /* 0 or CALDERA_E_*; `to` does not exist (the VFS removes a replaced file first); 0 callback: E_NOSYS */
} caldera_vfs_ops;

typedef enum { VFS_FREE = 0, VFS_CONSOLE, VFS_FILE, VFS_DIR, VFS_PIPE_READ, VFS_PIPE_WRITE, VFS_SOCKET, VFS_PTY_MASTER, VFS_PTY_SLAVE } caldera_vfs_kind;
typedef struct {
    caldera_vfs_kind kind;
    UINT32 refs, flags;
    UINT64 offset;                       /* files; for a directory, the next entry index */
    int pipe;                            /* pipe objects */
    char path[CALDERA_PATH_MAX];
} caldera_vfs_object;
typedef struct { UINT8 data[CALDERA_VFS_PIPE_BYTES]; UINT32 head, count, readers, writers; int in_use; } caldera_vfs_pipe;

struct caldera_vfs;
/* A pseudo-terminal: bytes the master writes go through the line discipline to the slave's reads (echo goes back to the master);
 * bytes the slave writes (with \n becoming \r\n) go to the master's reads. */
typedef struct {
    caldera_tty tty;
    UINT8 out[CALDERA_VFS_PTY_OUT]; UINT32 head, count;
    UINT32 masters, slaves; int in_use;
    UINT32 fg_pid, owner_pid; int intr_pending;
    struct caldera_vfs *vfs;
} caldera_vfs_pty;
typedef struct caldera_vfs {
    caldera_vfs_ops ops;
    void (*console_write)(void *ctx, const char *text, UINT32 length);
    void (*wake)(void *ctx, const void *key);
    void *hook_ctx;
    int (*console_read)(void *ctx, void *buf, UINT32 length);   /* bytes, 0 = end of file, -1 = nothing yet (reader sleeps on console_key) */
    const void *console_key;
    /* Sockets (set by the kernel's network service): read/write return bytes, 0 for end of stream, CALDERA_E_AGAIN to sleep on sock_key, or an error. */
    int (*sock_read)(void *ctx, int id, void *buf, UINT32 length);
    int (*sock_write)(void *ctx, int id, const void *buf, UINT32 length);
    void (*sock_close)(void *ctx, int id);
    const void *sock_key;
    int (*sock_ready)(void *ctx, int id, UINT32 events);    /* poll: the CALDERA_POLL* bits that hold for socket `id` */
    int (*console_ready)(void *ctx);                      /* poll: 1 if a console read would not block */
    caldera_vfs_object objects[CALDERA_VFS_OBJECTS];
    caldera_vfs_pipe pipes[CALDERA_VFS_PIPES];
    caldera_vfs_pty ptys[CALDERA_VFS_PTYS];
    /* Interrupt delivery for a pty (kernel hook): 1 if done or the target is gone, 0 to try again later. */
    int (*signal)(void *ctx, UINT32 owner_pid, UINT32 target_pid);
} caldera_vfs;

typedef struct { int obj[CALDERA_MAX_FDS]; } caldera_fdtable;      /* index into the object pool, -1 = closed */

void caldera_vfs_init(caldera_vfs *v, const caldera_vfs_ops *ops, void (*console_write)(void *ctx, const char *text, UINT32 length),
                      void (*wake)(void *ctx, const void *key), void *hook_ctx);
void caldera_fdtable_init(caldera_fdtable *t);                     /* all closed */
/* Attach a console input source. Without one, reads from the console see end-of-file. */
void caldera_vfs_set_console_input(caldera_vfs *v, int (*read)(void *ctx, void *buf, UINT32 length), const void *key);
void caldera_vfs_set_sockets(caldera_vfs *v, int (*read)(void *, int, void *, UINT32), int (*write)(void *, int, const void *, UINT32), void (*close)(void *, int), const void *key);
/* A descriptor for network socket `id`; closes the socket itself if no descriptor is available. */
void caldera_vfs_set_ready_hooks(caldera_vfs *v, int (*sock_ready)(void *, int, UINT32), int (*console_ready)(void *));
/* Which of the CALDERA_POLL* bits hold for fd right now (CALDERA_POLLNVAL if it is not open). Never blocks. `events` selects POLLIN/POLLOUT. */
/* Pseudo-terminals. openpty: fds[0] master, fds[1] slave. setfg: the slave descriptor's foreground process (owner = the caller's pid). */
int caldera_vfs_openpty(caldera_vfs *v, caldera_fdtable *t, int fds[2]);
int caldera_vfs_pty_setfg(caldera_vfs *v, caldera_fdtable *t, int slave_fd, UINT32 owner_pid, UINT32 pid);
void caldera_vfs_set_signal_hook(caldera_vfs *v, int (*signal)(void *, UINT32, UINT32));
UINT32 caldera_vfs_poll_ready(caldera_vfs *v, caldera_fdtable *t, int fd, UINT32 events);
int caldera_vfs_make_socket(caldera_vfs *v, caldera_fdtable *t, int id);
int caldera_vfs_socket_id(caldera_vfs *v, caldera_fdtable *t, int fd);   /* the socket id behind fd, or CALDERA_E_BADHANDLE if fd is not a socket */
int caldera_fdtable_std(caldera_vfs *v, caldera_fdtable *t);       /* descriptors 0, 1 and 2 on the console */
/* The child shares the parent's objects for descriptors [0, count). A program starter passes 3 (stdin, stdout, stderr) so a child never
 * holds, for example, the write end of its own input pipe, which would keep it from ever seeing end-of-file. */
int caldera_fdtable_inherit(caldera_vfs *v, caldera_fdtable *child, const caldera_fdtable *parent, UINT32 count);
void caldera_fdtable_close_all(caldera_vfs *v, caldera_fdtable *t);

int caldera_vfs_open(caldera_vfs *v, caldera_fdtable *t, const char *path, UINT32 flags);   /* fd or error */
int caldera_vfs_close(caldera_vfs *v, caldera_fdtable *t, int fd);
/* Transfers return the byte count (0 = end of file / nothing) or an error. CALDERA_E_AGAIN means sleep on *key and retry. */
int caldera_vfs_read(caldera_vfs *v, caldera_fdtable *t, int fd, void *buf, UINT32 length, const void **key);
int caldera_vfs_write(caldera_vfs *v, caldera_fdtable *t, int fd, const void *data, UINT32 length, const void **key);
INT64 caldera_vfs_lseek(caldera_vfs *v, caldera_fdtable *t, int fd, INT64 offset, int whence);
int caldera_vfs_fstat(caldera_vfs *v, caldera_fdtable *t, int fd, caldera_vfs_stat *st);
int caldera_vfs_stat_path(caldera_vfs *v, const char *path, caldera_vfs_stat *st);
int caldera_vfs_readdir(caldera_vfs *v, caldera_fdtable *t, int fd, caldera_vfs_dirent *out);
int caldera_vfs_mkdir(caldera_vfs *v, const char *path);
int caldera_vfs_unlink(caldera_vfs *v, const char *path);
/* Move or rename. Descriptors that are open on the object (or, for a directory, below it) follow it. flags: CALDERA_RENAME_REPLACE. */
int caldera_vfs_rename(caldera_vfs *v, const char *from, const char *to, UINT32 flags);
int caldera_vfs_make_pipe(caldera_vfs *v, caldera_fdtable *t, int fds[2]);
int caldera_vfs_dup2(caldera_vfs *v, caldera_fdtable *t, int old_fd, int new_fd);   /* returns new_fd */
UINT32 caldera_vfs_objects_in_use(const caldera_vfs *v);
#endif
