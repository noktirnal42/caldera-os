#ifndef CALDERA_GFX_WINSRV_H
#define CALDERA_GFX_WINSRV_H
#include <stdint.h>
/* The window server's table: windows owned by user programs. Each client window is a pixel buffer the kernel owns (the client copies its picture in with
 * PRESENT; there is no shared memory yet) plus a bounded queue of input events in window-body coordinates. Pure bookkeeping: the buffer memory comes from a
 * caller-supplied allocator, so the host test runs it on malloc and the kernel on physical pages. The compositor draws the buffers; a client can only touch its
 * own windows (the owner process id is checked on every call). */
#define WIN_MAX 8
#define WIN_MAX_PER_OWNER 2
#define WIN_MAX_W 640
#define WIN_MAX_H 480
#define WIN_MIN_W 64
#define WIN_MIN_H 48
#define WIN_QUEUE 32
#define WIN_TITLE 24
enum { WIN_EV_POINTER_MOVE = 1, WIN_EV_POINTER_DOWN = 2, WIN_EV_POINTER_UP = 3, WIN_EV_KEY = 4, WIN_EV_RESIZE = 5 };    /* RESIZE: x, y = the size the user gave the window body */
typedef struct { uint32_t kind; int32_t x, y, button_or_key; uint32_t mods; } win_event;     /* x, y relative to the window body; key as in input_core.h */
typedef struct {
    int used; uint32_t owner, id; int w, h; uint32_t *px; char title[WIN_TITLE]; uint64_t uva;      /* uva: where the owner has the picture mapped (0 if not) */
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
int winsrv_close(winsrv *s, uint32_t id, uint32_t owner);                                /* 1 if it existed */
unsigned winsrv_close_owner(winsrv *s, uint32_t owner);                                  /* every window of a process that has gone; returns how many */
int winsrv_push_event(winsrv *s, uint32_t id, const win_event *e);                       /* 1 queued; 0 if the queue was full (counted) or no such window */
int winsrv_pop_event(winsrv *s, uint32_t id, uint32_t owner, win_event *out);            /* 1 and filled, 0 none, -1 no such window (e.g. closed) */
#define WIN_ANY_OWNER 0xFFFFFFFFu
#endif
