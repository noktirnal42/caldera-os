#ifndef CALDERA_GFX_WINSRV_H
#define CALDERA_GFX_WINSRV_H
#include <stdint.h>
/* The window server's table: windows owned by user programs. Each client window is a pixel buffer the kernel owns (the client copies its picture in with
 * PRESENT; there is no shared memory yet) plus a bounded queue of input events in window-body coordinates. Pure bookkeeping: the buffer memory comes from a
 * caller-supplied allocator, so the host test runs it on malloc and the kernel on physical pages. The compositor draws the buffers; a client can only touch its
 * own windows (the owner process id is checked on every call). */
#define WIN_MAX 16
#define WIN_MAX_PER_OWNER 8
#define WIN_MAX_W 2048                      /* a picture may be as large as 2048 x 1536 (12 MiB) */
#define WIN_MAX_H 1536
#define WIN_UVA_BASE 0x1000000ULL           /* where a mapped picture lives in its owner: base + slot * span; every picture fits one span */
#define WIN_UVA_SPAN 0x1000000ULL
#define WIN_MIN_W 16
#define WIN_MIN_H 16
#define WIN_QUEUE 32
#define WIN_TITLE 24
enum { WIN_EV_POINTER_MOVE = 1, WIN_EV_POINTER_DOWN = 2, WIN_EV_POINTER_UP = 3, WIN_EV_KEY = 4, WIN_EV_RESIZE = 5,    /* RESIZE: x, y = the size the user gave the window body */
       WIN_EV_SCROLL = 6, WIN_EV_FOCUS = 7, WIN_EV_CLOSE = 8 };         /* see CALDERA_WINEV_* in abi.h; the numbers are the same */
typedef struct { uint32_t kind; int32_t x, y, button_or_key; uint32_t mods; } win_event;     /* x, y relative to the window body; key as in input_core.h */
typedef struct {
    int used; uint32_t owner, id; int w, h; uint32_t *px; char title[WIN_TITLE]; uint64_t uva;      /* uva: where the owner has the picture mapped (0 if not) */
    int role, role_x, role_y;                                                                         /* WM_ROLE_* the owner asked for (and the popup position); the compositor applies it */
    win_event q[WIN_QUEUE]; unsigned head, count, dropped;
} win_client;
typedef struct {
    win_client w[WIN_MAX]; uint32_t next_id; unsigned generation;                        /* generation changes whenever a picture or the set of windows changes */
    void *(*alloc)(uint64_t bytes); void (*release)(void *p, uint64_t bytes);
    void (*unmap)(const win_client *c);              /* called before a mapped picture is freed or replaced: take it out of the owner's address space */
} winsrv;
void winsrv_init(winsrv *s, void *(*alloc)(uint64_t), void (*release)(void *, uint64_t));
/* A new window for `owner`: its id (> 0), or 0 if the size is out of range, the owner or the table is full, or memory ran out. The picture starts dark. */
uint32_t winsrv_create(winsrv *s, uint32_t owner, int w, int h, const char *title);
win_client *winsrv_get(winsrv *s, uint32_t id, uint32_t owner);                         /* 0 unless the window exists and belongs to `owner` (owner 0xFFFFFFFF: the compositor, any) */
void winsrv_touch(winsrv *s);
/* Give a window a new picture size (the old picture is dropped, the new one starts dark). 1 on success, 0 if the size is out of range, memory ran out, or it is not the owner's window. */
int winsrv_resize(winsrv *s, uint32_t id, uint32_t owner, int w, int h);
/* Ask for a role (0 normal, 1 bar, 2 dock, 3 popup, 4 modal). 0 if the window is not the owner's or the role is out of range. A bar needs a picture at most WIN_MAX_BAR_H high, a dock at most WIN_MAX_BAR_H. */
#define WIN_MAX_BAR_H 200
int winsrv_set_role(winsrv *s, uint32_t id, uint32_t owner, int role, int x, int y);
int winsrv_close(winsrv *s, uint32_t id, uint32_t owner);                                /* 1 if it existed */
unsigned winsrv_close_owner(winsrv *s, uint32_t owner);                                  /* every window of a process that has gone; returns how many */
int winsrv_push_event(winsrv *s, uint32_t id, const win_event *e);                       /* 1 queued; 0 if the queue was full (counted) or no such window */
int winsrv_pop_event(winsrv *s, uint32_t id, uint32_t owner, win_event *out);            /* 1 and filled, 0 none, -1 no such window (e.g. closed) */
#define WIN_ANY_OWNER 0xFFFFFFFFu
#endif
