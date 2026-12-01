#include "process.h"

#define PAGE CALDERA_PT_PAGE
#define MAX_IMAGE_PAGES 32u

static UINT32 next_pid = 1;

static UINT64 owned_alloc(void *ctx) {
    caldera_process *p = ctx;
    if (p->block_count >= CALDERA_PROC_BLOCKS) return 0;
    UINT64 page = caldera_pmm_alloc(p->pmm);
    if (!page) return 0;
    p->blocks[p->block_count].base = page;
    p->blocks[p->block_count++].pages = 1;
    return page;
}

static UINT64 owned_block(caldera_process *p, UINT64 pages) {
    if (p->block_count >= CALDERA_PROC_BLOCKS) return 0;
    UINT64 base = caldera_pmm_alloc_contiguous(p->pmm, pages);
    if (!base) return 0;
    p->blocks[p->block_count].base = base;
    p->blocks[p->block_count++].pages = pages;
    return base;
}

void caldera_process_destroy(caldera_process *p) {
    if (!p || !p->pmm) return;
    for (UINT32 i = 0; i < p->block_count; ++i) caldera_pmm_free_range(p->pmm, p->blocks[i].base, p->blocks[i].pages);
    p->block_count = 0;
    p->pt.root = 0;
    p->pmm = 0;
    if (p->state == PROC_READY) p->state = PROC_KILLED;
}

static void copy_bytes(UINT64 dst, UINT64 src, UINT64 n) {
    volatile UINT8 *d = (volatile UINT8 *)(UINTN)dst;
    const volatile UINT8 *s = (const volatile UINT8 *)(UINTN)src;
    for (UINT64 i = 0; i < n; ++i) d[i] = s[i];
}

int caldera_process_create(caldera_process *p, caldera_pmm *pmm, const caldera_pt *kernel_pt,
                           const caldera_mair_index *mair, const void *image, UINT64 image_size,
                           UINT64 arg, UINT32 flags) {
    if (!p || !pmm || !kernel_pt || !mair || !image) return 0;
    UINT8 *z = (UINT8 *)p;
    for (UINT64 i = 0; i < sizeof *p; ++i) z[i] = 0;
    p->task = -1;
    p->pmm = pmm;
    caldera_fdtable_init(&p->fds);
    p->cwd[0] = '/';
    /* Validate the header before touching any memory. */
    if (image_size < sizeof(caldera_user_header)) return 0;
    caldera_user_header h;
    copy_bytes((UINT64)(UINTN)&h, (UINT64)(UINTN)image, sizeof h);
    if (h.magic != CALDERA_USER_MAGIC || h.text_size < PAGE || (h.text_size & (PAGE - 1)) || (h.data_size & (PAGE - 1)) ||
        h.text_size / PAGE > MAX_IMAGE_PAGES || h.data_size / PAGE > MAX_IMAGE_PAGES ||
        h.entry_offset >= h.text_size || (h.entry_offset & 3) || h.entry_offset < sizeof h) return 0;
    if (CALDERA_USER_BASE + (UINT64)h.text_size + h.data_size > CALDERA_USER_GUARD) return 0; /* must leave the guard and stack */
    UINT64 text_bytes = image_size < h.text_size ? image_size : h.text_size;
    UINT64 data_bytes = image_size > h.text_size ? image_size - h.text_size : 0;
    if (data_bytes > h.data_size) data_bytes = h.data_size;

    if (!caldera_pt_fork(kernel_pt, &p->pt, owned_alloc, p, CALDERA_USER_BASE)) goto fail;
    p->user_rw_attrs = caldera_pt_attrs(CALDERA_PT_USER_RW, mair);
    UINT64 text = owned_block(p, h.text_size / PAGE);
    UINT64 data = h.data_size ? owned_block(p, h.data_size / PAGE) : 0;
    UINT64 stack = owned_block(p, CALDERA_USER_STACK_PAGES);
    if (!text || (h.data_size && !data) || !stack) goto fail;
    copy_bytes(text, (UINT64)(UINTN)image, text_bytes);
    if (data_bytes) copy_bytes(data, (UINT64)(UINTN)image + h.text_size, data_bytes);
    if (!caldera_pt_map(&p->pt, CALDERA_USER_BASE, text, h.text_size, caldera_pt_attrs(CALDERA_PT_USER_RX, mair)) ||
        (h.data_size && !caldera_pt_map(&p->pt, CALDERA_USER_BASE + h.text_size, data, h.data_size, caldera_pt_attrs(CALDERA_PT_USER_RW, mair))) ||
        !caldera_pt_map(&p->pt, CALDERA_USER_STACK_BASE, stack, CALDERA_USER_STACK_PAGES * PAGE, caldera_pt_attrs(CALDERA_PT_USER_RW, mair)))
        goto fail;
    p->stack_pa = stack;
    p->pid = next_pid++;
    p->flags = flags;
    p->entry = CALDERA_USER_BASE + h.entry_offset;
    p->user_sp = CALDERA_USER_TOP;
    p->arg = arg;
    p->state = PROC_READY;
    return 1;
fail:
    caldera_process_destroy(p);
    p->state = PROC_FREE;
    return 0;
}

int caldera_process_create_elf(caldera_process *p, caldera_pmm *pmm, const caldera_pt *kernel_pt,
                               const caldera_mair_index *mair, const void *file, UINT64 size, UINT64 arg, UINT32 flags) {
    if (!p || !pmm || !kernel_pt || !mair || !file) return 0;
    UINT8 *z = (UINT8 *)p;
    for (UINT64 i = 0; i < sizeof *p; ++i) z[i] = 0;
    p->task = -1;
    p->pmm = pmm;
    caldera_fdtable_init(&p->fds);
    p->cwd[0] = '/';
    caldera_elf_image elf;
    if (caldera_elf_parse(file, size, CALDERA_USER_BASE, CALDERA_USER_GUARD, &elf) != ELF_OK) return 0;   /* nothing allocated yet */
    if (!caldera_pt_fork(kernel_pt, &p->pt, owned_alloc, p, CALDERA_USER_BASE)) goto fail;
    p->user_rw_attrs = caldera_pt_attrs(CALDERA_PT_USER_RW, mair);
    for (UINT32 i = 0; i < elf.segment_count; ++i) {
        const caldera_elf_segment *s = &elf.segments[i];
        UINT64 pages = (s->memsz + PAGE - 1) / PAGE;
        UINT64 mem = owned_block(p, pages);                                          /* zeroed: the bss and any padding are already zero */
        if (!mem) goto fail;
        copy_bytes(mem, (UINT64)(UINTN)file + s->offset, s->filesz);
        caldera_pt_kind kind = (s->flags & ELF_PF_X) ? CALDERA_PT_USER_RX : (s->flags & ELF_PF_W) ? CALDERA_PT_USER_RW : CALDERA_PT_USER_RO;
        if (!caldera_pt_map(&p->pt, s->vaddr, mem, pages * PAGE, caldera_pt_attrs(kind, mair))) goto fail;
    }
    UINT64 stack = owned_block(p, CALDERA_USER_STACK_PAGES);
    if (!stack || !caldera_pt_map(&p->pt, CALDERA_USER_STACK_BASE, stack, CALDERA_USER_STACK_PAGES * PAGE, caldera_pt_attrs(CALDERA_PT_USER_RW, mair))) goto fail;
    p->stack_pa = stack;
    p->pid = next_pid++;
    p->flags = flags;
    p->entry = elf.entry;
    p->user_sp = CALDERA_USER_TOP;
    p->arg = arg;
    p->state = PROC_READY;
    return 1;
fail:
    caldera_process_destroy(p);
    p->state = PROC_FREE;
    return 0;
}

int caldera_process_set_args(caldera_process *p, UINT32 argc, const char *args, UINT32 args_len) {
    if (!p || p->state != PROC_READY || !p->stack_pa || argc > CALDERA_MAX_ARGS || args_len > CALDERA_ARGS_BYTES || (!args && args_len)) return 0;
    UINT32 offs[CALDERA_MAX_ARGS], pos = 0;
    for (UINT32 i = 0; i < argc; ++i) {                                    /* every argument must be terminated inside the blob */
        offs[i] = pos;
        while (pos < args_len && args[pos]) ++pos;
        if (pos >= args_len) return 0;
        ++pos;
    }
    if (pos != args_len) return 0;
    UINT64 strings_va = CALDERA_USER_TOP - ((args_len + 15) & ~15ull);
    UINT64 array_bytes = ((UINT64)argc + 1) * 8, array_va = (strings_va - array_bytes) & ~15ull;
    if (array_va < CALDERA_USER_STACK_BASE + 256) return 0;                 /* leave the program some stack */
    UINT64 base_pa = p->stack_pa - CALDERA_USER_STACK_BASE;                   /* user VA -> physical, within the contiguous stack block */
    copy_bytes(base_pa + strings_va, (UINT64)(UINTN)args, args_len);
    for (UINT32 i = 0; i < argc; ++i) { UINT64 v = strings_va + offs[i]; for (int b = 0; b < 8; ++b) ((volatile UINT8 *)(UINTN)(base_pa + array_va + i * 8))[b] = (UINT8)(v >> (8 * b)); }
    for (int b = 0; b < 8; ++b) ((volatile UINT8 *)(UINTN)(base_pa + array_va + (UINT64)argc * 8))[b] = 0;
    p->user_sp = array_va;
    p->arg = argc;
    p->arg1 = argc ? array_va : 0;
    return 1;
}

int caldera_process_grant(caldera_process *p, UINT32 slot, caldera_channel *channel, UINT32 rights) {
    if (!p || p->state != PROC_READY || slot >= CALDERA_PROC_HANDLES || !channel ||
        !rights || (rights & ~(CALDERA_RIGHT_SEND | CALDERA_RIGHT_RECV))) return 0;
    p->handles[slot].channel = channel;
    p->handles[slot].rights = rights;
    return 1;
}

/* Walk one page; require EL0 access (and write permission when asked). Returns the kernel-visible address. */
static int user_page(const caldera_process *p, UINT64 uva, int write, UINT64 *kernel_addr) {
    UINT64 pa, attrs;
    if (!p || !p->pt.root || !caldera_pt_translate(&p->pt, uva, &pa, &attrs)) return 0;
    if (!(attrs & CALDERA_PT_AP_EL0)) return 0;          /* kernel-only mapping */
    if (write && (attrs & CALDERA_PT_AP_RO)) return 0;
    *kernel_addr = pa;                                    /* RAM is identity-mapped for the kernel */
    return 1;
}

static int user_range(const caldera_process *p, UINT64 uva, UINT64 n, int write) {
    if (n == 0) return 1;
    if (uva + n < uva) return 0;                          /* wraps */
    UINT64 ka;
    for (UINT64 page = uva & ~(PAGE - 1); page < uva + n; page += PAGE)
        if (!user_page(p, page, write, &ka)) return 0;
    return 1;
}

int caldera_process_map_shared(caldera_process *p, UINT64 uva, UINT64 pa, UINT64 pages) {
    if (!p || p->state != PROC_READY || !p->user_rw_attrs || !pages || pages > 4096 || ((uva | pa) & (PAGE - 1)) || uva < 0x1000000ULL || uva + pages * PAGE > 0x40000000ULL) return 0;
    return caldera_pt_map(&p->pt, uva, pa, pages * PAGE, p->user_rw_attrs);
}
void caldera_process_unmap_shared(caldera_process *p, UINT64 uva, UINT64 pages) { if (p && p->pt.root && pages) caldera_pt_unmap(&p->pt, uva, pages * PAGE); }

int caldera_process_copy_in(const caldera_process *p, void *dst, UINT64 uva, UINT64 n) {
    if (!user_range(p, uva, n, 0)) return 0;
    UINT64 done = 0;
    while (done < n) {
        UINT64 ka, va = uva + done, chunk = PAGE - (va & (PAGE - 1));
        if (chunk > n - done) chunk = n - done;
        if (!user_page(p, va, 0, &ka)) return 0;
        copy_bytes((UINT64)(UINTN)dst + done, ka, chunk);
        done += chunk;
    }
    return 1;
}

int caldera_process_copy_out(const caldera_process *p, UINT64 uva, const void *src, UINT64 n) {
    if (!user_range(p, uva, n, 1)) return 0;
    UINT64 done = 0;
    while (done < n) {
        UINT64 ka, va = uva + done, chunk = PAGE - (va & (PAGE - 1));
        if (chunk > n - done) chunk = n - done;
        if (!user_page(p, va, 1, &ka)) return 0;
        copy_bytes(ka, (UINT64)(UINTN)src + done, chunk);
        done += chunk;
    }
    return 1;
}

static caldera_handle *lookup(caldera_process *p, UINT64 h) {
    if (h >= CALDERA_PROC_HANDLES || !p->handles[h].channel) return 0;
    return &p->handles[h];
}

/* Copy a NUL-terminated string from user memory byte by byte (it may end anywhere). Returns its length, or an error. */
static int copy_user_string(const caldera_process *p, UINT64 uva, char *out, UINT32 capacity) {
    for (UINT32 n = 0;; ++n) {
        if (n >= capacity) return CALDERA_E_NAMETOOLONG;
        if (!caldera_process_copy_in(p, &out[n], uva + n, 1)) return CALDERA_E_FAULT;
        if (out[n] == 0) return (int)n;
    }
}

/* A path argument: copied from user memory, resolved against the working directory into an absolute normalised path. */
static int user_path(const caldera_process *p, UINT64 uva, char *out) {
    char raw[CALDERA_PATH_MAX];
    int n = copy_user_string(p, uva, raw, sizeof raw);
    if (n < 0) return n;
    int r = caldera_path_resolve(p->cwd, raw, out, CALDERA_PATH_MAX);
    return r == PATH_E_TOO_LONG ? CALDERA_E_NAMETOOLONG : r != PATH_OK ? CALDERA_E_INVAL : 0;
}

/* Sleep until woken. While asleep the process is at a point where it may be killed without leaving anything half done. */
static int safe_block(caldera_process *p, const caldera_sys_ops *ops, const void *key) {
    p->safe_wait = 1;
    int r = ops->block(key);
    p->safe_wait = 0;
    return r;
}

#define IO_CHUNK 512u
#define IO_MAX 65536u            /* one system call moves at most this much, so it cannot hold the CPU for long */

static INT64 sys_read(caldera_process *p, const caldera_sys_ops *ops, UINT64 fd, UINT64 buf, UINT64 len) {
    if (len > IO_MAX) len = IO_MAX;
    if (!user_range(p, buf, len, 1)) return CALDERA_E_FAULT;                       /* the whole destination, up front */
    UINT8 bounce[IO_CHUNK];
    UINT64 total = 0;
    while (total < len) {
        UINT32 n = len - total < IO_CHUNK ? (UINT32)(len - total) : IO_CHUNK;
        const void *key = 0;
        int r = caldera_vfs_read(ops->vfs, &p->fds, (int)fd, bounce, n, &key);
        if (r == CALDERA_E_AGAIN) {
            if (total) break;                                                      /* return what we have rather than sleeping */
            if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN;
            continue;
        }
        if (r < 0) return total ? (INT64)total : r;
        if (r == 0) break;
        if (!caldera_process_copy_out(p, buf + total, bounce, (UINT32)r)) return total ? (INT64)total : CALDERA_E_FAULT;
        total += (UINT32)r;
        if ((UINT32)r < n) break;                                                  /* a short read: that is all there is for now */
    }
    return (INT64)total;
}

static INT64 sys_write(caldera_process *p, const caldera_sys_ops *ops, UINT64 fd, UINT64 buf, UINT64 len) {
    if (len > IO_MAX) len = IO_MAX;
    if (!user_range(p, buf, len, 0)) return CALDERA_E_FAULT;
    UINT8 bounce[IO_CHUNK];
    UINT64 total = 0;
    while (total < len) {
        UINT32 n = len - total < IO_CHUNK ? (UINT32)(len - total) : IO_CHUNK;
        if (!caldera_process_copy_in(p, bounce, buf + total, n)) return total ? (INT64)total : CALDERA_E_FAULT;
        UINT32 off = 0;
        while (off < n) {                                                           /* a pipe may take only part of a chunk */
            const void *key = 0;
            int r = caldera_vfs_write(ops->vfs, &p->fds, (int)fd, bounce + off, n - off, &key);
            if (r == CALDERA_E_AGAIN) { if (!key || !ops->block || !safe_block(p, ops, key)) return total + off ? (INT64)(total + off) : CALDERA_E_AGAIN; continue; }
            if (r < 0) return total + off ? (INT64)(total + off) : r;
            off += (UINT32)r;
        }
        total += n;
    }
    return (INT64)total;
}


static INT64 net_syscall(caldera_process *p, UINT64 nr, const UINT64 a[6], const caldera_sys_ops *ops) {
    const caldera_net_ops *n = ops->net;
    caldera_vfs *v = ops->vfs;
    if (!v) return CALDERA_E_NOSYS;
    if (!n) return CALDERA_E_NONET;
    if (nr == CALDERA_SYS_SOCKET) {
        if (!(p->flags & CALDERA_CAP_NET)) return CALDERA_E_PERM;
        if (a[0] != CALDERA_SOCK_UDP && a[0] != CALDERA_SOCK_TCP && a[0] != CALDERA_SOCK_UDP6) return CALDERA_E_INVAL;
        int id = n->socket((int)a[0]);
        return id < 0 ? id : caldera_vfs_make_socket(v, &p->fds, id);
    }
    if (nr == CALDERA_SYS_PING6) {
        if (!(p->flags & CALDERA_CAP_NET)) return CALDERA_E_PERM;
        UINT8 dst[16]; if (a[1] > 60000) return CALDERA_E_INVAL; if (!caldera_process_copy_in(p, dst, a[0], 16)) return CALDERA_E_FAULT;
        const void *k6 = 0;
        for (;;) { int r = n->ping6(dst, (UINT32)a[1], &k6); if (r != CALDERA_E_AGAIN) return r; if (!k6 || !ops->block || !safe_block(p, ops, k6)) return CALDERA_E_AGAIN; }
    }
    if (nr == CALDERA_SYS_NETINFO6) {
        caldera_net6_info info; if (!user_range(p, a[0], sizeof info, 1)) return CALDERA_E_FAULT;
        n->info6(&info); return caldera_process_copy_out(p, a[0], &info, sizeof info) ? 0 : CALDERA_E_FAULT;
    }
    int id = caldera_vfs_socket_id(v, &p->fds, (int)a[0]);
    if (id < 0) return id;
    const void *key = 0;
    switch (nr) {
    case CALDERA_SYS_CONNECT6: {
        caldera_sockaddr6 to; if (!caldera_process_copy_in(p, &to, a[1], sizeof to)) return CALDERA_E_FAULT;
        if (to.port == 0 || to.port > 65535) return CALDERA_E_INVAL;
        for (;;) {
            int r = n->connect6(id, to.ip, (UINT16)to.port, &key);
            if (r != CALDERA_E_AGAIN) return r;
            if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN;
        }
    }
    case CALDERA_SYS_SENDTO6: {
        UINT8 buf[CALDERA_SOCK6_UDP_MAX]; caldera_sockaddr6 to;
        if (a[2] > CALDERA_SOCK6_UDP_MAX) return CALDERA_E_INVAL;
        if (!caldera_process_copy_in(p, &to, a[3], sizeof to) || !caldera_process_copy_in(p, buf, a[1], a[2])) return CALDERA_E_FAULT;
        if (to.port == 0 || to.port > 65535) return CALDERA_E_INVAL;
        return n->sendto6(id, buf, (UINT32)a[2], to.ip, (UINT16)to.port);
    }
    case CALDERA_SYS_RECVFROM6: {
        UINT8 buf[CALDERA_SOCK6_UDP_MAX]; UINT64 cap = a[2] > CALDERA_SOCK6_UDP_MAX ? CALDERA_SOCK6_UDP_MAX : a[2];
        if (!user_range(p, a[1], cap, 1) || (a[3] && !user_range(p, a[3], sizeof(caldera_sockaddr6), 1))) return CALDERA_E_FAULT;
        caldera_sockaddr6 from; UINT16 port = 0;
        for (;;) {
            int r = n->recvfrom6(id, buf, (UINT32)cap, from.ip, &port, &key);
            if (r == CALDERA_E_AGAIN) { if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN; continue; }
            if (r < 0) return r;
            if (!caldera_process_copy_out(p, a[1], buf, (UINT64)r)) return CALDERA_E_FAULT;
            from.port = port; if (a[3] && !caldera_process_copy_out(p, a[3], &from, sizeof from)) return CALDERA_E_FAULT;
            return r;
        }
    }
    case CALDERA_SYS_BIND:
        if (a[1] == 0 || a[1] > 65535) return CALDERA_E_INVAL;
        return n->bind(id, (UINT16)a[1]);
    case CALDERA_SYS_CONNECT:
        if (a[1] > 0xFFFFFFFFull || a[2] == 0 || a[2] > 65535) return CALDERA_E_INVAL;
        for (;;) {
            int r = n->connect(id, (UINT32)a[1], (UINT16)a[2], &key);
            if (r != CALDERA_E_AGAIN) return r;
            if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN;
        }
    case CALDERA_SYS_SENDTO: {
        UINT8 buf[CALDERA_SOCK_UDP_MAX];
        if (a[2] > CALDERA_SOCK_UDP_MAX || a[3] > 0xFFFFFFFFull || a[4] == 0 || a[4] > 65535) return CALDERA_E_INVAL;
        if (!caldera_process_copy_in(p, buf, a[1], a[2])) return CALDERA_E_FAULT;
        return n->sendto(id, buf, (UINT32)a[2], (UINT32)a[3], (UINT16)a[4]);
    }
    case CALDERA_SYS_RECVFROM: {
        UINT8 buf[CALDERA_SOCK_UDP_MAX];
        UINT64 cap = a[2] > CALDERA_SOCK_UDP_MAX ? CALDERA_SOCK_UDP_MAX : a[2];
        if (!user_range(p, a[1], cap, 1) || (a[3] && !user_range(p, a[3], sizeof(caldera_sockaddr), 1))) return CALDERA_E_FAULT;
        UINT32 ip = 0; UINT16 port = 0;
        for (;;) {
            int r = n->recvfrom(id, buf, (UINT32)cap, &ip, &port, &key);
            if (r == CALDERA_E_AGAIN) { if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN; continue; }
            if (r < 0) return r;
            if (!caldera_process_copy_out(p, a[1], buf, (UINT64)r)) return CALDERA_E_FAULT;
            if (a[3]) { caldera_sockaddr sa = { ip, port }; if (!caldera_process_copy_out(p, a[3], &sa, sizeof sa)) return CALDERA_E_FAULT; }
            return r;
        }
    }
    case CALDERA_SYS_SOCKTIMEOUT:
        if (a[1] > 0xFFFFFFFFull) return CALDERA_E_INVAL;
        return n->set_timeout(id, (UINT32)a[1]);
    case CALDERA_SYS_LISTEN:
        if (a[1] == 0 || a[1] > 65535) return CALDERA_E_INVAL;
        return n->listen(id, (UINT16)a[1]);
    case CALDERA_SYS_ACCEPT:
        for (;;) {
            int nid = -1;
            int r = n->accept(id, &nid, &key);
            if (r == CALDERA_E_AGAIN) { if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN; continue; }
            if (r < 0) return r;
            return caldera_vfs_make_socket(v, &p->fds, nid);          /* closes the new socket itself if there is no descriptor for it */
        }
    default: return CALDERA_E_NOSYS;
    }
}

static INT64 sys_poll(caldera_process *p, const caldera_sys_ops *ops, const UINT64 a[6]) {
    UINT64 n = a[1];
    INT64 to = (INT64)a[2];
    if (n > CALDERA_MAX_FDS || (to > 0 && (UINT64)to > CALDERA_SLEEP_MAX_MS)) return CALDERA_E_INVAL;
    if (n && !user_range(p, a[0], n * sizeof(caldera_pollfd), 1)) return CALDERA_E_FAULT;
    if (to != 0 && (!ops->sleep_ms || (to > 0 && !ops->now_ms))) return CALDERA_E_NOSYS;
    caldera_pollfd f[CALDERA_MAX_FDS];
    if (n && !caldera_process_copy_in(p, f, a[0], n * sizeof f[0])) return CALDERA_E_FAULT;
    UINT64 deadline = to > 0 ? ops->now_ms() + (UINT64)to : 0;
    for (;;) {
        INT64 ready = 0;
        for (UINT64 i = 0; i < n; ++i) {
            f[i].revents = 0;
            if (f[i].fd < 0) continue;
            UINT32 ev = (UINT32)(UINT16)f[i].events & (CALDERA_POLLIN | CALDERA_POLLOUT);
            f[i].revents = (int16_t)caldera_vfs_poll_ready(ops->vfs, &p->fds, f[i].fd, ev);
            if (f[i].revents) ++ready;
        }
        int expired = to == 0 || (to > 0 && ops->now_ms() >= deadline);
        if (ready || expired) return !n || caldera_process_copy_out(p, a[0], f, n * sizeof f[0]) ? ready : CALDERA_E_FAULT;
        p->safe_wait = 1; int ok = ops->sleep_ms(1); p->safe_wait = 0;          /* look again after a tick: sockets, pipes and the console wake different keys */
        if (!ok) return CALDERA_E_AGAIN;
    }
}

static INT64 file_syscall(caldera_process *p, UINT64 nr, const UINT64 a[6], const caldera_sys_ops *ops) {
    caldera_vfs *v = ops->vfs;
    char path[CALDERA_PATH_MAX];
    switch (nr) {
    case CALDERA_SYS_OPEN: { int r = user_path(p, a[0], path); return r < 0 ? r : caldera_vfs_open(v, &p->fds, path, (UINT32)a[1]); }
    case CALDERA_SYS_CLOSE: return caldera_vfs_close(v, &p->fds, (int)a[0]);
    case CALDERA_SYS_READ: return sys_read(p, ops, a[0], a[1], a[2]);
    case CALDERA_SYS_WRITE: return sys_write(p, ops, a[0], a[1], a[2]);
    case CALDERA_SYS_LSEEK: return caldera_vfs_lseek(v, &p->fds, (int)a[0], (INT64)a[1], (int)a[2]);
    case CALDERA_SYS_FSTAT: case CALDERA_SYS_STAT: {
        if (!user_range(p, a[1], sizeof(caldera_user_stat), 1)) return CALDERA_E_FAULT;
        caldera_vfs_stat st;
        int r;
        if (nr == CALDERA_SYS_STAT) { int pr = user_path(p, a[0], path); r = pr < 0 ? pr : caldera_vfs_stat_path(v, path, &st); }
        else r = caldera_vfs_fstat(v, &p->fds, (int)a[0], &st);
        if (r < 0) return r;
        caldera_user_stat us = { st.size, st.is_dir ? 1u : 0u, 0, st.mtime, st.ctime };
        return caldera_process_copy_out(p, a[1], &us, sizeof us) ? 0 : CALDERA_E_FAULT;
    }
    case CALDERA_SYS_READDIR: {
        if (!user_range(p, a[1], sizeof(caldera_user_dirent), 1)) return CALDERA_E_FAULT;
        caldera_vfs_dirent e;
        int r = caldera_vfs_readdir(v, &p->fds, (int)a[0], &e);
        if (r != 1) return r;
        caldera_user_dirent ud;
        UINT32 n = 0;
        for (; e.name[n] && n < sizeof ud.name - 1; ++n) ud.name[n] = e.name[n];
        for (UINT32 i = n; i < sizeof ud.name; ++i) ud.name[i] = 0;
        ud.size = e.size; ud.is_dir = e.is_dir ? 1u : 0u; ud.mtime = e.mtime;
        return caldera_process_copy_out(p, a[1], &ud, sizeof ud) ? 1 : CALDERA_E_FAULT;
    }
    case CALDERA_SYS_RENAME: {
        char to[CALDERA_PATH_MAX];
        int r = user_path(p, a[0], path);
        if (r < 0) return r;
        r = user_path(p, a[1], to);
        return r < 0 ? r : caldera_vfs_rename(v, path, to, (UINT32)a[2]);
    }
    case CALDERA_SYS_MKDIR: { int r = user_path(p, a[0], path); return r < 0 ? r : caldera_vfs_mkdir(v, path); }
    case CALDERA_SYS_UNLINK: { int r = user_path(p, a[0], path); return r < 0 ? r : caldera_vfs_unlink(v, path); }
    case CALDERA_SYS_CHDIR: {
        int r = user_path(p, a[0], path);
        if (r < 0) return r;
        caldera_vfs_stat st;
        r = caldera_vfs_stat_path(v, path, &st);
        if (r < 0) return r;
        if (!st.is_dir) return CALDERA_E_NOTDIR;
        UINT32 n = 0; while (path[n]) { p->cwd[n] = path[n]; ++n; }
        p->cwd[n] = 0;
        return 0;
    }
    case CALDERA_SYS_GETCWD: {
        UINT32 n = 0; while (p->cwd[n]) ++n;
        if (a[1] < (UINT64)n + 1) return CALDERA_E_INVAL;                            /* the buffer cannot hold the path and its terminator */
        return caldera_process_copy_out(p, a[0], p->cwd, n + 1) ? (INT64)n : CALDERA_E_FAULT;
    }
    case CALDERA_SYS_PIPE: {
        if (!user_range(p, a[0], 8, 1)) return CALDERA_E_FAULT;
        int fds[2];
        int r = caldera_vfs_make_pipe(v, &p->fds, fds);
        if (r < 0) return r;
        int out[2] = { fds[0], fds[1] };
        if (!caldera_process_copy_out(p, a[0], out, sizeof out)) { caldera_vfs_close(v, &p->fds, fds[0]); caldera_vfs_close(v, &p->fds, fds[1]); return CALDERA_E_FAULT; }
        return 0;
    }
    case CALDERA_SYS_DUP2: return caldera_vfs_dup2(v, &p->fds, (int)a[0], (int)a[1]);
    default: return CALDERA_E_NOSYS;
    }
}

static INT64 syscall_inner(caldera_process *p, UINT64 nr, const UINT64 a[6], const caldera_sys_ops *ops);
INT64 caldera_syscall(caldera_process *p, UINT64 nr, const UINT64 a[6], const caldera_sys_ops *ops) {
    if (!p || !a || !ops) return CALDERA_E_INVAL;
    p->in_syscall = 1;
    INT64 r = syscall_inner(p, nr, a, ops);
    p->in_syscall = 0;
    return r;
}

static INT64 syscall_inner(caldera_process *p, UINT64 nr, const UINT64 a[6], const caldera_sys_ops *ops) {
    switch (nr) {
    case CALDERA_SYS_EXIT:
        p->exit_code = (INT64)a[0];
        p->state = PROC_EXITED;
        if (ops->exit) ops->exit(p);
        return 0;
    case CALDERA_SYS_YIELD:
        if (ops->yield) ops->yield();
        return 0;
    case CALDERA_SYS_GETPID:
        return (INT64)p->pid;
    case CALDERA_SYS_DEBUG_PRINT: {
        if (!(p->flags & CALDERA_CAP_DEBUG)) return CALDERA_E_PERM;
        if (a[1] > CALDERA_DEBUG_MAX) return CALDERA_E_INVAL;
        char text[CALDERA_DEBUG_MAX];
        if (!caldera_process_copy_in(p, text, a[0], a[1])) return CALDERA_E_FAULT;
        for (UINT64 i = 0; i < a[1]; ++i)                  /* no terminal escapes from user space */
            if (text[i] != '\n' && (text[i] < 32 || text[i] > 126)) text[i] = '?';
        if (ops->console) ops->console(text, a[1]);
        return 0;
    }
    case CALDERA_SYS_CHAN_SEND: {
        caldera_handle *h = lookup(p, a[0]);
        if (!h) return CALDERA_E_BADHANDLE;
        if (!(h->rights & CALDERA_RIGHT_SEND)) return CALDERA_E_PERM;
        caldera_message m;
        if (!caldera_process_copy_in(p, &m, a[1], sizeof m)) return CALDERA_E_FAULT;
        int r = caldera_channel_send(h->channel, &m);
        if (r == 1) { if (ops->wake) ops->wake(h->channel); return 0; }
        return r == 0 ? CALDERA_E_AGAIN : CALDERA_E_INVAL;
    }
    case CALDERA_SYS_CHAN_RECV: {
        caldera_handle *h = lookup(p, a[0]);
        if (!h) return CALDERA_E_BADHANDLE;
        if (!(h->rights & CALDERA_RIGHT_RECV)) return CALDERA_E_PERM;
        if (!user_range(p, a[1], sizeof(caldera_message), 1)) return CALDERA_E_FAULT; /* check the buffer before consuming a message */
        if (a[2] & ~(UINT64)CALDERA_RECV_WAIT) return CALDERA_E_INVAL;
        for (;;) {
            caldera_message m;
            int r = caldera_channel_receive(h->channel, &m);
            if (r == 1) return caldera_process_copy_out(p, a[1], &m, sizeof m) ? 0 : CALDERA_E_FAULT;
            if (r < 0) return CALDERA_E_INVAL;
            if (!(a[2] & CALDERA_RECV_WAIT) || !ops->block || !safe_block(p, ops, h->channel)) return CALDERA_E_AGAIN;
        }
    }
    case CALDERA_SYS_SPAWN: {
        if (!(p->flags & CALDERA_CAP_SPAWN)) return CALDERA_E_PERM;
        if (!ops->spawn) return CALDERA_E_NOSYS;
        char path[CALDERA_PATH_MAX];
        int pr = user_path(p, a[0], path);                      /* may be relative to the working directory */
        if (pr < 0) return pr;
        /* argv: a NULL-terminated array of string pointers, at most 16 strings and 1 KiB in total */
        char blob[CALDERA_ARGS_BYTES];
        UINT32 argc = 0, used = 0;
        for (; a[1]; ++argc) {
            if (argc >= CALDERA_MAX_ARGS) return CALDERA_E_INVAL;
            UINT64 sp = 0;
            if (!caldera_process_copy_in(p, &sp, a[1] + (UINT64)argc * 8, 8)) return CALDERA_E_FAULT;
            if (sp == 0) break;
            int len = copy_user_string(p, sp, blob + used, CALDERA_ARGS_BYTES - used);
            if (len < 0) return len == CALDERA_E_NAMETOOLONG ? CALDERA_E_INVAL : len;
            used += (UINT32)len + 1;
        }
        UINT32 caps = (UINT32)a[2] & p->flags;                   /* a child can never have more rights than its parent */
        return ops->spawn(p, path, argc, blob, used, caps);
    }
    case CALDERA_SYS_WAIT: {
        if (!ops->wait) return CALDERA_E_NOSYS;
        if (!user_range(p, a[1], sizeof(INT64), 1)) return CALDERA_E_FAULT;           /* check the output before reaping anything */
        for (;;) {
            INT64 status = 0;
            int faulted = 0;
            const void *key = 0;
            int r = ops->wait(p, a[0], &status, &faulted, &key);
            if (r < 0) return r;
            if (r == 0) return caldera_process_copy_out(p, a[1], &status, sizeof status) ? (faulted ? 1 : 0) : CALDERA_E_FAULT;
            if (!key || !ops->block || !safe_block(p, ops, key)) return CALDERA_E_AGAIN;
        }
    }
    case CALDERA_SYS_TIME:
        return ops->now_ms ? (INT64)ops->now_ms() : CALDERA_E_NOSYS;
    case CALDERA_SYS_SLEEP:
        if (!ops->sleep_ms) return CALDERA_E_NOSYS;
        if (a[0] > CALDERA_SLEEP_MAX_MS) return CALDERA_E_INVAL;
        { p->safe_wait = 1; int ok = ops->sleep_ms(a[0]); p->safe_wait = 0; return ok ? 0 : CALDERA_E_AGAIN; }
    case CALDERA_SYS_OPENPTY: {
        if (!ops->vfs) return CALDERA_E_NOSYS;
        if (!user_range(p, a[0], 2 * sizeof(int32_t), 1)) return CALDERA_E_FAULT;
        int fds[2];
        int r = caldera_vfs_openpty(ops->vfs, &p->fds, fds);
        if (r < 0) return r;
        int32_t out[2] = { fds[0], fds[1] };
        if (!caldera_process_copy_out(p, a[0], out, sizeof out)) { caldera_vfs_close(ops->vfs, &p->fds, fds[0]); caldera_vfs_close(ops->vfs, &p->fds, fds[1]); return CALDERA_E_FAULT; }
        return 0;
    }
    case CALDERA_SYS_SETFG:
        if (!ops->vfs) return CALDERA_E_NOSYS;
        if (a[1] > 0xFFFFFFFFull) return CALDERA_E_INVAL;
        return caldera_vfs_pty_setfg(ops->vfs, &p->fds, (int)a[0], p->pid, (UINT32)a[1]);
    case CALDERA_SYS_CLOCK: {
        if (!ops->clock) return CALDERA_E_NOSYS;
        if (a[0] == CALDERA_CLOCK_GET) {
            if (!user_range(p, a[1], sizeof(caldera_clock_info), 1)) return CALDERA_E_FAULT;
            caldera_clock_info ci = {0};
            INT64 r = ops->clock(CALDERA_CLOCK_GET, 0, &ci);
            if (r < 0) return r;
            return caldera_process_copy_out(p, a[1], &ci, sizeof ci) ? 0 : CALDERA_E_FAULT;
        }
        if (a[0] == CALDERA_CLOCK_SET) {
            if (!(p->flags & CALDERA_CAP_TIME)) return CALDERA_E_PERM;
            if (a[2] != 2 && a[2] != 3) return CALDERA_E_INVAL;                    /* only NTP and manual may be claimed as sources by a program */
            UINT32 src = (UINT32)a[2];
            return ops->clock(CALDERA_CLOCK_SET, a[1], &src);
        }
        if (a[0] == CALDERA_CLOCK_ADJUST) {
            if (!(p->flags & CALDERA_CAP_TIME)) return CALDERA_E_PERM;
            if (a[2] != 2 && a[2] != 3) return CALDERA_E_INVAL;
            if ((INT64)a[1] > 86400LL * 1000000 * 365 * 100 || (INT64)a[1] < -86400LL * 1000000 * 365 * 100) return CALDERA_E_INVAL;       /* a century either way is already absurd; keeps the arithmetic safe */
            UINT32 src = (UINT32)a[2];
            return ops->clock(CALDERA_CLOCK_ADJUST, a[1], &src);
        }
        if (a[0] == CALDERA_CLOCK_INFO) {
            if (!user_range(p, a[1], sizeof(caldera_time_info), 1)) return CALDERA_E_FAULT;
            caldera_time_info ti = {0};
            INT64 r = ops->clock(CALDERA_CLOCK_INFO, 0, &ti);
            if (r < 0) return r;
            return caldera_process_copy_out(p, a[1], &ti, sizeof ti) ? 0 : CALDERA_E_FAULT;
        }
        if (a[0] == CALDERA_CLOCK_SETZONE) {
            if (!(p->flags & CALDERA_CAP_TIME)) return CALDERA_E_PERM;
            static UINT8 zone_blob[CALDERA_ZONE_MAX];                                         /* syscalls run one at a time with IRQs masked, so one buffer is enough */
            if (a[2] == 0 || a[2] > CALDERA_ZONE_MAX) return CALDERA_E_INVAL;
            if (!caldera_process_copy_in(p, zone_blob, a[1], a[2])) return CALDERA_E_FAULT;
            return ops->clock(CALDERA_CLOCK_SETZONE, a[2], zone_blob);
        }
        if (a[0] == CALDERA_CLOCK_LEAPNOTE) {
            if (!(p->flags & CALDERA_CAP_TIME)) return CALDERA_E_PERM;
            if (a[1] > 3) return CALDERA_E_INVAL;
            return ops->clock(CALDERA_CLOCK_LEAPNOTE, a[1], 0);
        }
        if (a[0] == CALDERA_CLOCK_ZONEAT) {
            caldera_zone_query q;
            if (!caldera_process_copy_in(p, &q, a[1], sizeof q)) return CALDERA_E_FAULT;
            if (!user_range(p, a[1], sizeof q, 1)) return CALDERA_E_FAULT;
            INT64 r = ops->clock(CALDERA_CLOCK_ZONEAT, 0, &q);
            if (r < 0) return r;
            return caldera_process_copy_out(p, a[1], &q, sizeof q) ? 0 : CALDERA_E_FAULT;
        }
        return CALDERA_E_INVAL;
    }
    case CALDERA_SYS_WINDOW:
        if (a[0] == CALDERA_WIN_SNAPSHOT || a[0] == CALDERA_WIN_READ) { if (!(p->flags & CALDERA_CAP_SCREEN)) return CALDERA_E_PERM; }       /* reading the screen needs its own right, not the window right */
        else if (!(p->flags & CALDERA_CAP_GUI)) return CALDERA_E_PERM;
        if (!ops->window) return CALDERA_E_NOSYS;
        if (a[0] == CALDERA_WIN_EVENT && a[3] && ops->sleep_ms && ops->now_ms) {                   /* wait for an event: poll in 5 ms steps, abandoned if the process is killed */
            UINT64 limit = a[3] > 60000 ? 60000 : a[3], start = ops->now_ms();
            for (;;) {
                INT64 r = ops->window(p, a[0], a[1], a[2], 0); if (r != 0) return r;
                if (ops->now_ms() - start >= limit) return 0;
                p->safe_wait = 1; int ok = ops->sleep_ms(5); p->safe_wait = 0; if (!ok) return CALDERA_E_AGAIN;
            }
        }
        return ops->window(p, a[0], a[1], a[2], a[3]);
    case CALDERA_SYS_BOOTSLOT: {
        if (!(p->flags & CALDERA_CAP_BOOT)) return CALDERA_E_PERM;
        if (!ops->bootslot) return CALDERA_E_NOSYS;
        if (a[0] == CALDERA_BOOT_STATUS) {
            if (!user_range(p, a[1], sizeof(caldera_bootslot_status), 1)) return CALDERA_E_FAULT;
            caldera_bootslot_status st = {0};
            INT64 r = ops->bootslot(p, CALDERA_BOOT_STATUS, &st, 0);
            if (r < 0) return r;
            return caldera_process_copy_out(p, a[1], &st, sizeof st) ? 0 : CALDERA_E_FAULT;
        }
        if (a[0] == CALDERA_BOOT_STAGE) {
            char path[CALDERA_PATH_MAX];
            int n = copy_user_string(p, a[1], path, sizeof path);
            if (n < 0) return n;
            if (a[2] < 1 || a[2] > 9) return CALDERA_E_INVAL;
            return ops->bootslot(p, CALDERA_BOOT_STAGE, path, a[2]);
        }
        if (a[0] == CALDERA_BOOT_CONFIRM) return ops->bootslot(p, CALDERA_BOOT_CONFIRM, 0, 0);
        if (a[0] == CALDERA_BOOT_STAGE_LOADER) {
            char path[CALDERA_PATH_MAX];
            int n = copy_user_string(p, a[1], path, sizeof path);
            if (n < 0) return n;
            return ops->bootslot(p, CALDERA_BOOT_STAGE_LOADER, path, 0);
        }
        return CALDERA_E_INVAL;
    }
    case CALDERA_SYS_INSTALL: {
        if (!(p->flags & CALDERA_CAP_INSTALL)) return CALDERA_E_PERM;
        if (!ops->install) return CALDERA_E_NOSYS;
        if (a[0] == CALDERA_INSTALL_LIST) {
            if (!user_range(p, a[2], sizeof(caldera_install_disks), 1)) return CALDERA_E_FAULT;
            caldera_install_disks d; for (UINT32 i = 0; i < sizeof d; ++i) ((UINT8 *)&d)[i] = 0;
            INT64 r = ops->install(p, CALDERA_INSTALL_LIST, &d, 0); if (r < 0) return r;
            return caldera_process_copy_out(p, a[2], &d, sizeof d) ? 0 : CALDERA_E_FAULT;
        }
        if (a[0] == CALDERA_INSTALL_START) { if (a[1] >= CALDERA_INSTALL_MAX_DISKS) return CALDERA_E_INVAL; return ops->install(p, CALDERA_INSTALL_START, 0, a[1]); }
        if (a[0] == CALDERA_INSTALL_STATUS) {
            if (!user_range(p, a[2], sizeof(caldera_install_status), 1)) return CALDERA_E_FAULT;
            caldera_install_status st; for (UINT32 i = 0; i < sizeof st; ++i) ((UINT8 *)&st)[i] = 0;
            INT64 r = ops->install(p, CALDERA_INSTALL_STATUS, &st, 0); if (r < 0) return r;
            return caldera_process_copy_out(p, a[2], &st, sizeof st) ? 0 : CALDERA_E_FAULT;
        }
        return CALDERA_E_INVAL;
    }
    case CALDERA_SYS_RENAME:
        return ops->vfs ? file_syscall(p, nr, a, ops) : CALDERA_E_NOSYS;
    case CALDERA_SYS_SYSINFO: {
        if (a[0] == CALDERA_SYSINFO_INFO) {
            if (!ops->sysinfo) return CALDERA_E_NOSYS;
            if (!user_range(p, a[2], sizeof(caldera_sysinfo), 1)) return CALDERA_E_FAULT;
            caldera_sysinfo si = {0};
            ops->sysinfo(&si);
            si.abi_version = CALDERA_ABI_VERSION; si.syscall_max = CALDERA_SYSCALL_MAX;
            return caldera_process_copy_out(p, a[2], &si, sizeof si) ? 0 : CALDERA_E_FAULT;
        }
        if (a[0] == CALDERA_SYSINFO_PROC) {
            if (!ops->procinfo) return CALDERA_E_NOSYS;
            if (a[1] > 0xFFFFFFFFull) return 0;
            if (!user_range(p, a[2], sizeof(caldera_procinfo), 1)) return CALDERA_E_FAULT;
            caldera_procinfo pi = {0};
            int r = ops->procinfo((UINT32)a[1], &pi);
            if (r != 1) return r;
            return caldera_process_copy_out(p, a[2], &pi, sizeof pi) ? 1 : CALDERA_E_FAULT;
        }
        return CALDERA_E_INVAL;
    }
    case CALDERA_SYS_POLL:
        return ops->vfs ? sys_poll(p, ops, a) : CALDERA_E_NOSYS;
    case CALDERA_SYS_GETRANDOM: {
        if (!ops->getrandom) return CALDERA_E_NOSYS;
        if (a[1] > CALDERA_GETRANDOM_MAX || (a[2] & ~(UINT64)CALDERA_GRND_WEAK)) return CALDERA_E_INVAL;
        if (!user_range(p, a[0], a[1], 1)) return CALDERA_E_FAULT;                       /* check the destination before consuming any randomness */
        UINT8 tmp[CALDERA_GETRANDOM_MAX];
        int r = ops->getrandom(tmp, a[1], (UINT32)a[2]);
        if (r < 0) return r;
        int ok = a[1] == 0 || caldera_process_copy_out(p, a[0], tmp, a[1]);
        for (UINT32 i = 0; i < sizeof tmp; ++i) ((volatile UINT8 *)tmp)[i] = 0;          /* do not leave random output on the kernel stack */
        return ok ? (INT64)a[1] : CALDERA_E_FAULT;
    }
    case CALDERA_SYS_KILL:
        if (!ops->kill) return CALDERA_E_NOSYS;
        if (a[0] == p->pid) return CALDERA_E_INVAL;
        return ops->kill(p, a[0]);
    case CALDERA_SYS_CONNECT6: case CALDERA_SYS_SENDTO6: case CALDERA_SYS_RECVFROM6: case CALDERA_SYS_PING6: case CALDERA_SYS_NETINFO6: case CALDERA_SYS_SOCKET: case CALDERA_SYS_BIND: case CALDERA_SYS_CONNECT: case CALDERA_SYS_SENDTO: case CALDERA_SYS_RECVFROM: case CALDERA_SYS_SOCKTIMEOUT: case CALDERA_SYS_LISTEN: case CALDERA_SYS_ACCEPT:
        return net_syscall(p, nr, a, ops);
    default:
        if (nr >= CALDERA_SYS_OPEN && nr <= CALDERA_SYS_GETCWD) return ops->vfs ? file_syscall(p, nr, a, ops) : CALDERA_E_NOSYS;
        return CALDERA_E_NOSYS;
    }
}
