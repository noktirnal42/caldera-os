#include "winsrv.h"
static void zero(void *p, uint64_t n) { unsigned char *b = p; while (n--) *b++ = 0; }
void winsrv_init(winsrv *s, void *(*alloc)(uint64_t), void (*release)(void *, uint64_t)) { zero(s, sizeof *s); s->next_id = 1; s->alloc = alloc; s->release = release; }
uint32_t winsrv_create(winsrv *s, uint32_t owner, int w, int h, const char *title) {
    if (w < WIN_MIN_W || h < WIN_MIN_H || w > WIN_MAX_W || h > WIN_MAX_H || owner == 0 || owner == WIN_ANY_OWNER) return 0;
    int mine = 0, slot = -1; for (int i = 0; i < WIN_MAX; ++i) { if (s->w[i].used) mine += s->w[i].owner == owner; else if (slot < 0) slot = i; }
    if (slot < 0 || mine >= WIN_MAX_PER_OWNER) return 0;
    uint64_t bytes = (uint64_t)w * (uint64_t)h * 4;
    uint32_t *px = s->alloc ? (uint32_t *)s->alloc(bytes) : 0; if (!px) return 0;
    for (uint64_t i = 0; i < (uint64_t)w * (uint64_t)h; ++i) px[i] = 0x0E1012u;
    win_client *c = &s->w[slot]; zero(c, sizeof *c);
    c->used = 1; c->owner = owner; c->id = s->next_id++; c->w = w; c->h = h; c->px = px;
    for (int i = 0; i < WIN_TITLE - 1 && title && title[i]; ++i) c->title[i] = title[i];
    ++s->generation; return c->id;
}
win_client *winsrv_get(winsrv *s, uint32_t id, uint32_t owner) {
    if (!id) return 0;
    for (int i = 0; i < WIN_MAX; ++i) if (s->w[i].used && s->w[i].id == id) return owner == WIN_ANY_OWNER || s->w[i].owner == owner ? &s->w[i] : 0;
    return 0;
}
void winsrv_touch(winsrv *s) { ++s->generation; }
static void drop(winsrv *s, win_client *c) { if (c->uva && s->unmap) s->unmap(c); if (c->px && s->release) s->release(c->px, (uint64_t)c->w * (uint64_t)c->h * 4); zero(c, sizeof *c); ++s->generation; }
int winsrv_resize(winsrv *s, uint32_t id, uint32_t owner, int w, int h) {
    win_client *c = winsrv_get(s, id, owner); if (!c || w < WIN_MIN_W || h < WIN_MIN_H || w > WIN_MAX_W || h > WIN_MAX_H) return 0;
    uint32_t *px = s->alloc ? (uint32_t *)s->alloc((uint64_t)w * (uint64_t)h * 4) : 0; if (!px) return 0;
    for (uint64_t i = 0; i < (uint64_t)w * (uint64_t)h; ++i) px[i] = 0x0E1012u;
    if (c->uva && s->unmap) s->unmap(c);
    c->uva = 0;
    if (c->px && s->release) s->release(c->px, (uint64_t)c->w * (uint64_t)c->h * 4);
    c->px = px; c->w = w; c->h = h; ++s->generation; return 1;
}
int winsrv_set_role(winsrv *s, uint32_t id, uint32_t owner, int role, int x, int y) {
    win_client *c = winsrv_get(s, id, owner); if (!c || role < 0 || role > 4) return 0;
    if ((role == 1 || role == 2) && c->h > WIN_MAX_BAR_H) return 0;
    c->role = role; c->role_x = x; c->role_y = y; ++s->generation; return 1;
}
int winsrv_close(winsrv *s, uint32_t id, uint32_t owner) { win_client *c = winsrv_get(s, id, owner); if (!c) return 0; drop(s, c); return 1; }
unsigned winsrv_close_owner(winsrv *s, uint32_t owner) { unsigned n = 0; for (int i = 0; i < WIN_MAX; ++i) if (s->w[i].used && s->w[i].owner == owner) { drop(s, &s->w[i]); ++n; } return n; }
int winsrv_push_event(winsrv *s, uint32_t id, const win_event *e) {
    win_client *c = winsrv_get(s, id, WIN_ANY_OWNER); if (!c) return 0;
    if (c->count >= WIN_QUEUE) { ++c->dropped; return 0; }
    c->q[(c->head + c->count++) % WIN_QUEUE] = *e; return 1;
}
int winsrv_pop_event(winsrv *s, uint32_t id, uint32_t owner, win_event *out) {
    win_client *c = winsrv_get(s, id, owner); if (!c) return -1;
    if (!c->count) return 0;
    *out = c->q[c->head]; c->head = (c->head + 1) % WIN_QUEUE; --c->count; return 1;
}
