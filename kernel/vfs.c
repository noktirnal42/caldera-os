#include "vfs.h"

static void zero(void *p, UINT64 n) { UINT8 *b = p; for (UINT64 i = 0; i < n; ++i) b[i] = 0; }
static UINT32 slen(const char *s) { UINT32 n = 0; while (s[n]) ++n; return n; }

void caldera_vfs_set_console_input(caldera_vfs *v, int (*read)(void *, void *, UINT32), const void *key) { v->console_read = read; v->console_key = key; }

void caldera_vfs_set_sockets(caldera_vfs *v, int (*read)(void *, int, void *, UINT32), int (*write)(void *, int, const void *, UINT32), void (*close)(void *, int), const void *key) {
    v->sock_read = read; v->sock_write = write; v->sock_close = close; v->sock_key = key;
}

void caldera_vfs_init(caldera_vfs *v, const caldera_vfs_ops *ops, void (*console_write)(void *, const char *, UINT32), void (*wake)(void *, const void *), void *hook_ctx) {
    zero(v, sizeof *v);
    v->ops = *ops;
    v->console_write = console_write; v->wake = wake; v->hook_ctx = hook_ctx;
}

void caldera_fdtable_init(caldera_fdtable *t) { for (UINT32 i = 0; i < CALDERA_MAX_FDS; ++i) t->obj[i] = -1; }

static void wake(caldera_vfs *v, const void *key) { if (v->wake) v->wake(v->hook_ctx, key); }

static int alloc_object(caldera_vfs *v) {
    for (UINT32 i = 0; i < CALDERA_VFS_OBJECTS; ++i)
        if (v->objects[i].kind == VFS_FREE) { zero(&v->objects[i], sizeof v->objects[i]); v->objects[i].refs = 1; v->objects[i].pipe = -1; return (int)i; }
    return CALDERA_E_MFILE;
}

static int alloc_fd(const caldera_fdtable *t, int from) {
    for (int i = from; i < (int)CALDERA_MAX_FDS; ++i) if (t->obj[i] < 0) return i;
    return CALDERA_E_MFILE;
}

/* Drop one reference; the last one releases the object and, for a pipe end, tells the other end. */
static void release(caldera_vfs *v, int o) {
    caldera_vfs_object *ob = &v->objects[o];
    if (ob->refs == 0 || --ob->refs) return;
    if (ob->kind == VFS_PIPE_READ || ob->kind == VFS_PIPE_WRITE) {
        caldera_vfs_pipe *p = &v->pipes[ob->pipe];
        if (ob->kind == VFS_PIPE_READ) --p->readers; else --p->writers;
        if (!p->readers && !p->writers) p->in_use = 0;
        wake(v, p);                                            /* readers see end-of-file, writers see a broken pipe */
    }
    if (ob->kind == VFS_SOCKET && v->sock_close) v->sock_close(v->hook_ctx, ob->pipe);
    ob->kind = VFS_FREE;
}

static caldera_vfs_object *get(caldera_vfs *v, caldera_fdtable *t, int fd) {
    if (fd < 0 || fd >= (int)CALDERA_MAX_FDS || t->obj[fd] < 0) return 0;
    return &v->objects[t->obj[fd]];
}

int caldera_vfs_make_socket(caldera_vfs *v, caldera_fdtable *t, int id) {
    int fd = alloc_fd(t, 0), o = fd < 0 ? fd : alloc_object(v);
    if (fd < 0 || o < 0) { if (v->sock_close) v->sock_close(v->hook_ctx, id); return fd < 0 ? fd : o; }
    v->objects[o].kind = VFS_SOCKET; v->objects[o].flags = CALDERA_O_RDWR; v->objects[o].pipe = id;
    t->obj[fd] = o;
    return fd;
}
int caldera_vfs_socket_id(caldera_vfs *v, caldera_fdtable *t, int fd) {
    caldera_vfs_object *o = get(v, t, fd);
    return o && o->kind == VFS_SOCKET ? o->pipe : CALDERA_E_BADHANDLE;
}

int caldera_fdtable_std(caldera_vfs *v, caldera_fdtable *t) {
    caldera_fdtable_init(t);
    int o = alloc_object(v);
    if (o < 0) return o;
    v->objects[o].kind = VFS_CONSOLE;
    v->objects[o].flags = CALDERA_O_RDWR;
    v->objects[o].refs = 3;
    t->obj[0] = t->obj[1] = t->obj[2] = o;
    return 0;
}

int caldera_fdtable_inherit(caldera_vfs *v, caldera_fdtable *child, const caldera_fdtable *parent, UINT32 count) {
    caldera_fdtable_init(child);
    if (count > CALDERA_MAX_FDS) count = CALDERA_MAX_FDS;
    for (UINT32 i = 0; i < count; ++i)
        if (parent->obj[i] >= 0) { child->obj[i] = parent->obj[i]; ++v->objects[parent->obj[i]].refs; }
    return 0;
}

void caldera_fdtable_close_all(caldera_vfs *v, caldera_fdtable *t) {
    for (UINT32 i = 0; i < CALDERA_MAX_FDS; ++i) if (t->obj[i] >= 0) { release(v, t->obj[i]); t->obj[i] = -1; }
}

static int valid_path(const char *p) {
    if (!p || p[0] != '/') return 0;
    return slen(p) < CALDERA_PATH_MAX;
}

int caldera_vfs_open(caldera_vfs *v, caldera_fdtable *t, const char *path, UINT32 flags) {
    if (!v || !t) return CALDERA_E_INVAL;
    if (!path || path[0] != '/') return CALDERA_E_INVAL;
    if (slen(path) >= CALDERA_PATH_MAX) return CALDERA_E_NAMETOOLONG;
    if ((flags & CALDERA_O_ACCMODE) == 3) return CALDERA_E_INVAL;
    int fd = alloc_fd(t, 0);
    if (fd < 0) return fd;
    caldera_vfs_stat st;
    int r = v->ops.stat(v->ops.ctx, path, &st);
    int exists = r == 0;
    if (r != 0 && r != CALDERA_E_NOENT) return r;
    if (!exists && !(flags & CALDERA_O_CREAT)) return CALDERA_E_NOENT;
    if (exists && (flags & CALDERA_O_CREAT) && (flags & CALDERA_O_EXCL)) return CALDERA_E_EXIST;
    if (exists && st.is_dir) {
        if ((flags & CALDERA_O_ACCMODE) != CALDERA_O_RDONLY || (flags & CALDERA_O_TRUNC)) return CALDERA_E_ISDIR;   /* directories are read-only */
    } else if (flags & CALDERA_O_DIRECTORY) return CALDERA_E_NOTDIR;
    int o = alloc_object(v);
    if (o < 0) return o;
    if (exists && st.is_dir) v->objects[o].kind = VFS_DIR;
    else {
        if (!exists || ((flags & CALDERA_O_TRUNC) && (flags & CALDERA_O_ACCMODE) != CALDERA_O_RDONLY)) {
            r = v->ops.create(v->ops.ctx, path);                         /* new file, or emptied by O_TRUNC */
            if (r != 0) { v->objects[o].kind = VFS_FREE; return r; }
        }
        v->objects[o].kind = VFS_FILE;
    }
    v->objects[o].flags = flags;
    for (UINT32 i = 0; i <= slen(path); ++i) v->objects[o].path[i] = path[i];
    t->obj[fd] = o;
    return fd;
}

int caldera_vfs_close(caldera_vfs *v, caldera_fdtable *t, int fd) {
    if (!get(v, t, fd)) return CALDERA_E_BADHANDLE;
    release(v, t->obj[fd]);
    t->obj[fd] = -1;
    return 0;
}

int caldera_vfs_read(caldera_vfs *v, caldera_fdtable *t, int fd, void *buf, UINT32 length, const void **key) {
    caldera_vfs_object *o = get(v, t, fd);
    if (!o) return CALDERA_E_BADHANDLE;
    if (!buf && length) return CALDERA_E_FAULT;
    if (length == 0) return 0;
    if (o->kind == VFS_CONSOLE) {
        if (!v->console_read) return 0;                                    /* no input device attached: end of file */
        int r = v->console_read(v->hook_ctx, buf, length);
        if (r < 0) { if (key) *key = v->console_key; return CALDERA_E_AGAIN; }
        return r;
    }
    if (o->kind == VFS_SOCKET) {
        if (!v->sock_read) return CALDERA_E_NONET;
        int r = v->sock_read(v->hook_ctx, o->pipe, buf, length);
        if (r == CALDERA_E_AGAIN && key) *key = v->sock_key;
        return r;
    }
    if (o->kind == VFS_DIR) return CALDERA_E_ISDIR;
    if (o->kind == VFS_PIPE_WRITE || (o->kind == VFS_FILE && (o->flags & CALDERA_O_ACCMODE) == CALDERA_O_WRONLY)) return CALDERA_E_PERM;
    if (o->kind == VFS_PIPE_READ) {
        caldera_vfs_pipe *p = &v->pipes[o->pipe];
        if (p->count == 0) {
            if (p->writers == 0) return 0;                                 /* every writer closed: end of file */
            if (key) *key = p;
            return CALDERA_E_AGAIN;
        }
        UINT32 n = p->count < length ? p->count : length;
        UINT8 *out = buf;
        for (UINT32 i = 0; i < n; ++i) out[i] = p->data[(p->head + i) % CALDERA_VFS_PIPE_BYTES];
        p->head = (p->head + n) % CALDERA_VFS_PIPE_BYTES; p->count -= n;
        wake(v, p);                                                        /* a blocked writer may now fit */
        return (int)n;
    }
    UINT32 done = 0;
    int r = v->ops.read(v->ops.ctx, o->path, o->offset, buf, length, &done);
    if (r != 0) return r;
    o->offset += done;
    return (int)done;
}

int caldera_vfs_write(caldera_vfs *v, caldera_fdtable *t, int fd, const void *data, UINT32 length, const void **key) {
    caldera_vfs_object *o = get(v, t, fd);
    if (!o) return CALDERA_E_BADHANDLE;
    if (!data && length) return CALDERA_E_FAULT;
    if (o->kind == VFS_SOCKET) {
        if (!v->sock_write) return CALDERA_E_NONET;
        if (length == 0) return 0;
        int r = v->sock_write(v->hook_ctx, o->pipe, data, length);
        if (r == CALDERA_E_AGAIN && key) *key = v->sock_key;
        return r;
    }
    if (o->kind == VFS_DIR) return CALDERA_E_ISDIR;
    if (o->kind == VFS_PIPE_READ || (o->kind == VFS_FILE && (o->flags & CALDERA_O_ACCMODE) == CALDERA_O_RDONLY)) return CALDERA_E_PERM;
    if (length == 0) return 0;
    if (o->kind == VFS_CONSOLE) { if (v->console_write) v->console_write(v->hook_ctx, data, length); return (int)length; }
    if (o->kind == VFS_PIPE_WRITE) {
        caldera_vfs_pipe *p = &v->pipes[o->pipe];
        if (p->readers == 0) return CALDERA_E_PIPE;                        /* nobody will ever read this */
        UINT32 room = CALDERA_VFS_PIPE_BYTES - p->count;
        if (room == 0) { if (key) *key = p; return CALDERA_E_AGAIN; }
        UINT32 n = room < length ? room : length;
        const UINT8 *in = data;
        for (UINT32 i = 0; i < n; ++i) p->data[(p->head + p->count + i) % CALDERA_VFS_PIPE_BYTES] = in[i];
        p->count += n;
        wake(v, p);
        return (int)n;
    }
    if (o->flags & CALDERA_O_APPEND) {
        caldera_vfs_stat st;
        int r = v->ops.stat(v->ops.ctx, o->path, &st);
        if (r != 0) return r;
        o->offset = st.size;
    }
    UINT32 done = 0;
    int r = v->ops.write_at(v->ops.ctx, o->path, o->offset, data, length, &done);
    if (r != 0) return r;
    o->offset += done;
    return (int)done;
}

INT64 caldera_vfs_lseek(caldera_vfs *v, caldera_fdtable *t, int fd, INT64 offset, int whence) {
    caldera_vfs_object *o = get(v, t, fd);
    if (!o) return CALDERA_E_BADHANDLE;
    if (o->kind != VFS_FILE) return o->kind == VFS_DIR ? CALDERA_E_ISDIR : CALDERA_E_PIPE;   /* pipes and the console cannot seek */
    INT64 base;
    if (whence == CALDERA_SEEK_SET) base = 0;
    else if (whence == CALDERA_SEEK_CUR) base = (INT64)o->offset;
    else if (whence == CALDERA_SEEK_END) {
        caldera_vfs_stat st;
        int r = v->ops.stat(v->ops.ctx, o->path, &st);
        if (r != 0) return r;
        base = (INT64)st.size;
    } else return CALDERA_E_INVAL;
    if ((offset > 0 && base > 0x7FFFFFFFFFFFFFFFll - offset) || base + offset < 0) return CALDERA_E_INVAL;   /* overflow or before the start */
    o->offset = (UINT64)(base + offset);
    return (INT64)o->offset;
}

int caldera_vfs_fstat(caldera_vfs *v, caldera_fdtable *t, int fd, caldera_vfs_stat *st) {
    caldera_vfs_object *o = get(v, t, fd);
    if (!o || !st) return o ? CALDERA_E_FAULT : CALDERA_E_BADHANDLE;
    if (o->kind == VFS_FILE || o->kind == VFS_DIR) return v->ops.stat(v->ops.ctx, o->path, st);
    st->size = o->kind == VFS_PIPE_READ || o->kind == VFS_PIPE_WRITE ? v->pipes[o->pipe].count : 0;
    st->is_dir = 0;
    return 0;
}

int caldera_vfs_stat_path(caldera_vfs *v, const char *path, caldera_vfs_stat *st) {
    if (!valid_path(path) || !st) return CALDERA_E_INVAL;
    return v->ops.stat(v->ops.ctx, path, st);
}

int caldera_vfs_readdir(caldera_vfs *v, caldera_fdtable *t, int fd, caldera_vfs_dirent *out) {
    caldera_vfs_object *o = get(v, t, fd);
    if (!o) return CALDERA_E_BADHANDLE;
    if (o->kind != VFS_DIR) return CALDERA_E_NOTDIR;
    if (!out) return CALDERA_E_FAULT;
    int r = v->ops.readdir(v->ops.ctx, o->path, (UINT32)o->offset, out);
    if (r == 1) ++o->offset;
    return r;
}

int caldera_vfs_mkdir(caldera_vfs *v, const char *path) {
    if (!valid_path(path)) return CALDERA_E_INVAL;
    return v->ops.mkdir(v->ops.ctx, path);
}

int caldera_vfs_unlink(caldera_vfs *v, const char *path) {
    if (!valid_path(path) || path[1] == 0) return CALDERA_E_INVAL;          /* never the root */
    return v->ops.remove(v->ops.ctx, path);
}

int caldera_vfs_make_pipe(caldera_vfs *v, caldera_fdtable *t, int fds[2]) {
    if (!v || !t || !fds) return CALDERA_E_FAULT;
    int rfd = alloc_fd(t, 0);
    if (rfd < 0) return rfd;
    int wfd = alloc_fd(t, rfd + 1);
    if (wfd < 0) return wfd;
    int pi = -1;
    for (UINT32 i = 0; i < CALDERA_VFS_PIPES; ++i) if (!v->pipes[i].in_use) { pi = (int)i; break; }
    if (pi < 0) return CALDERA_E_MFILE;
    int ro = alloc_object(v);
    if (ro < 0) return ro;
    v->objects[ro].kind = VFS_PIPE_READ;                                    /* claim it so the next allocation differs */
    int wo = alloc_object(v);
    if (wo < 0) { v->objects[ro].kind = VFS_FREE; return wo; }
    zero(&v->pipes[pi], sizeof v->pipes[pi]);
    v->pipes[pi].in_use = 1; v->pipes[pi].readers = 1; v->pipes[pi].writers = 1;
    v->objects[ro].pipe = pi; v->objects[ro].flags = CALDERA_O_RDONLY;
    v->objects[wo].kind = VFS_PIPE_WRITE; v->objects[wo].pipe = pi; v->objects[wo].flags = CALDERA_O_WRONLY;
    t->obj[rfd] = ro; t->obj[wfd] = wo;
    fds[0] = rfd; fds[1] = wfd;
    return 0;
}

int caldera_vfs_dup2(caldera_vfs *v, caldera_fdtable *t, int old_fd, int new_fd) {
    if (!get(v, t, old_fd)) return CALDERA_E_BADHANDLE;
    if (new_fd < 0 || new_fd >= (int)CALDERA_MAX_FDS) return CALDERA_E_BADHANDLE;
    if (old_fd == new_fd) return new_fd;
    int o = t->obj[old_fd];
    ++v->objects[o].refs;
    if (t->obj[new_fd] >= 0) release(v, t->obj[new_fd]);                    /* whatever was there is closed first */
    t->obj[new_fd] = o;
    return new_fd;
}

UINT32 caldera_vfs_objects_in_use(const caldera_vfs *v) {
    UINT32 n = 0;
    for (UINT32 i = 0; i < CALDERA_VFS_OBJECTS; ++i) if (v->objects[i].kind != VFS_FREE) ++n;
    return n;
}

void caldera_vfs_set_ready_hooks(caldera_vfs *v, int (*sock_ready)(void *, int, UINT32), int (*console_ready)(void *)) { v->sock_ready = sock_ready; v->console_ready = console_ready; }

UINT32 caldera_vfs_poll_ready(caldera_vfs *v, caldera_fdtable *t, int fd, UINT32 events) {
    caldera_vfs_object *o = get(v, t, fd);
    if (!o) return CALDERA_POLLNVAL;
    UINT32 r = 0;
    switch (o->kind) {
    case VFS_CONSOLE:
        if (events & CALDERA_POLLOUT) r |= CALDERA_POLLOUT;
        if ((events & CALDERA_POLLIN) && (!v->console_read || !v->console_ready || v->console_ready(v->hook_ctx))) r |= CALDERA_POLLIN;   /* no input device: reads see end of file at once */
        break;
    case VFS_FILE: case VFS_DIR: r = events & (CALDERA_POLLIN | CALDERA_POLLOUT); break;
    case VFS_PIPE_READ: {
        const caldera_vfs_pipe *p = &v->pipes[o->pipe];
        if (p->writers == 0) r |= CALDERA_POLLHUP;
        if ((events & CALDERA_POLLIN) && (p->count > 0 || p->writers == 0)) r |= CALDERA_POLLIN;
        break; }
    case VFS_PIPE_WRITE: {
        const caldera_vfs_pipe *p = &v->pipes[o->pipe];
        if (p->readers == 0) r |= CALDERA_POLLERR;
        else if ((events & CALDERA_POLLOUT) && p->count < CALDERA_VFS_PIPE_BYTES) r |= CALDERA_POLLOUT;
        break; }
    case VFS_SOCKET:
        r = v->sock_ready ? (UINT32)v->sock_ready(v->hook_ctx, o->pipe, events) : events & (CALDERA_POLLIN | CALDERA_POLLOUT);
        break;
    default: r = CALDERA_POLLNVAL;
    }
    return r;
}
