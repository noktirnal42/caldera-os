#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/gfx/winsrv.h"
static int unmaps; static void unm(const win_client *c) { assert(c->uva); ++unmaps; }
static long live, allocs; static void *al(uint64_t b) { if (allocs < 0) return 0; ++live; return calloc(1, (size_t)b); } static void rel(void *p, uint64_t b) { (void)b; --live; free(p); }
int main(void) {
    winsrv s; winsrv_init(&s, al, rel); s.unmap = unm;
    assert(winsrv_create(&s, 5, 10, 10, "x") == 0 && winsrv_create(&s, 5, WIN_MAX_W + 1, 100, "x") == 0 && winsrv_create(&s, 5, 100, WIN_MAX_H + 1, "x") == 0 && winsrv_create(&s, 0, 100, 100, "x") == 0 && winsrv_create(&s, WIN_ANY_OWNER, 100, 100, "x") == 0);
    uint32_t a = winsrv_create(&s, 5, 320, 200, "ONE"), b = winsrv_create(&s, 5, 64, 48, "TWO"); assert(a && b && a != b && live == 2);
    { uint32_t ex[WIN_MAX_PER_OWNER]; int k = 0;                                           /* WIN_MAX_PER_OWNER per process, and no more */
      while (k < WIN_MAX_PER_OWNER - 2) { ex[k] = winsrv_create(&s, 5, 100, 100, "X"); assert(ex[k]); ++k; }
      assert(winsrv_create(&s, 5, 100, 100, "THREE") == 0 && winsrv_create(&s, 6, 100, 100, "OTHER") != 0);   /* another process is not affected */
      for (int i = 0; i < k; ++i) assert(winsrv_close(&s, ex[i], 5));
      assert(winsrv_close_owner(&s, 6) == 1 && live == 2); }
    { uint32_t r5 = winsrv_create(&s, 5, 100, 60, "ROLE"); assert(r5 && winsrv_get(&s, r5, 5)->role == 0);                                /* roles: only the owner, only known roles, bars must be thin */
      { unsigned g0 = s.generation; assert(winsrv_set_role(&s, r5, 5, 3, -20, 40) && s.generation != g0); }
      assert(winsrv_set_role(&s, r5, 5, 3, -20, 40) && winsrv_get(&s, r5, 5)->role == 3 && winsrv_get(&s, r5, 5)->role_x == -20 && winsrv_get(&s, r5, 5)->role_y == 40);
      assert(!winsrv_set_role(&s, r5, 6, 1, 0, 0) && !winsrv_set_role(&s, r5, 5, 5, 0, 0) && !winsrv_set_role(&s, r5, 5, -1, 0, 0) && !winsrv_set_role(&s, 999, 5, 1, 0, 0) && winsrv_get(&s, r5, 5)->role == 3);
      uint32_t tall = winsrv_create(&s, 5, 100, WIN_MAX_BAR_H + 1, "TALL"); assert(tall && !winsrv_set_role(&s, tall, 5, 1, 0, 0) && !winsrv_set_role(&s, tall, 5, 2, 0, 0) && winsrv_set_role(&s, tall, 5, 3, 0, 0) && winsrv_set_role(&s, tall, 5, 4, 0, 0));
      assert(winsrv_create(&s, 5, WIN_MIN_W - 1, 60, "x") == 0 && winsrv_create(&s, 5, 60, WIN_MIN_H - 1, "x") == 0);
      assert(winsrv_close(&s, tall, 5) && winsrv_close(&s, r5, 5)); }
    { uint32_t big = winsrv_create(&s, 7, WIN_MAX_W, WIN_MAX_H, "BIG"); assert(big && (uint64_t)WIN_MAX_W * WIN_MAX_H * 4 <= WIN_UVA_SPAN && winsrv_close(&s, big, 7)); }   /* the largest picture fits one address-space span */
    assert(s.w[0].px[0] == 0x0E1012u && strcmp(winsrv_get(&s, a, 5)->title, "ONE") == 0);
    assert(!winsrv_get(&s, a, 6) && winsrv_get(&s, a, WIN_ANY_OWNER) && !winsrv_get(&s, 99, WIN_ANY_OWNER) && !winsrv_get(&s, 0, 5));      /* another process cannot reach it */
    win_event e = { WIN_EV_KEY, 1, 2, 'x', 0 }, o; assert(winsrv_pop_event(&s, a, 5, &o) == 0 && winsrv_pop_event(&s, a, 6, &o) == -1);
    for (int i = 0; i < WIN_QUEUE; ++i) { e.button_or_key = i; assert(winsrv_push_event(&s, a, &e) == 1); }
    assert(winsrv_push_event(&s, a, &e) == 0 && winsrv_get(&s, a, 5)->dropped == 1 && !winsrv_push_event(&s, 77, &e));
    for (int i = 0; i < WIN_QUEUE; ++i) { assert(winsrv_pop_event(&s, a, 5, &o) == 1 && o.button_or_key == i); }
    assert(winsrv_pop_event(&s, a, 5, &o) == 0);
    { uint32_t r1 = winsrv_create(&s, 9, 100, 80, "R"); assert(r1 && live == 3); unsigned gg = s.generation; assert(winsrv_resize(&s, r1, 9, 200, 150) && winsrv_get(&s, r1, 9)->w == 200 && winsrv_get(&s, r1, 9)->h == 150 && s.generation != gg && live == 3 && winsrv_get(&s, r1, 9)->px[200 * 150 - 1] == 0x0E1012u);
      assert(!winsrv_resize(&s, r1, 9, 10, 10) && !winsrv_resize(&s, r1, 9, WIN_MAX_W + 1, 100) && !winsrv_resize(&s, r1, 8, 100, 100) && !winsrv_resize(&s, 99, 9, 100, 100) && winsrv_get(&s, r1, 9)->w == 200);
      allocs = -1; assert(!winsrv_resize(&s, r1, 9, 100, 100) && winsrv_get(&s, r1, 9)->w == 200 && live == 3); allocs = 0; assert(winsrv_close(&s, r1, 9) && live == 2); }
    /* a mapped picture is taken out of its owner\'s address space before it is freed or replaced; unmapped ones are not reported */
    { uint32_t m1 = winsrv_create(&s, 12, 100, 80, "M"); winsrv_get(&s, m1, 12)->uva = 0x1000000; unmaps = 0;
      assert(winsrv_resize(&s, m1, 12, 120, 90) && unmaps == 1 && winsrv_get(&s, m1, 12)->uva == 0); assert(winsrv_close(&s, m1, 12) && unmaps == 1);
      uint32_t m2 = winsrv_create(&s, 13, 100, 80, "N"); winsrv_get(&s, m2, 13)->uva = 0x1200000; assert(winsrv_close_owner(&s, 13) == 1 && unmaps == 2); }
    unsigned g = s.generation; assert(winsrv_close(&s, a, 6) == 0 && winsrv_close(&s, a, 5) == 1 && s.generation != g && live == 1 && winsrv_pop_event(&s, a, 5, &o) == -1);   /* closed: the client learns */
    uint32_t c = winsrv_create(&s, 7, 100, 100, "C"); assert(c && live == 2); assert(winsrv_close_owner(&s, 5) == 1 && live == 1 && winsrv_close_owner(&s, 5) == 0);
    allocs = -1; assert(winsrv_create(&s, 8, 100, 100, "D") == 0); allocs = 0;               /* out of memory */
    for (uint32_t o2 = 20; o2 < 40; ++o2) winsrv_create(&s, o2, 64, 48, "f"); assert(winsrv_create(&s, 99, 64, 48, "g") == 0);        /* a full table */
    for (uint32_t o2 = 1; o2 < 200; ++o2) winsrv_close_owner(&s, o2); assert(live == 0);
    srand(3); for (int i = 0; i < 100000; ++i) { uint32_t ow = 1 + rand() % 6; int k = rand() % 4; if (k == 0) winsrv_create(&s, ow, 64 + rand() % 600, 48 + rand() % 400, "r"); else if (k == 1) winsrv_close(&s, 1 + rand() % 40, ow); else if (k == 2) { win_event ev = { 1, 0, 0, 0, 0 }; winsrv_push_event(&s, 1 + rand() % 40, &ev); } else winsrv_pop_event(&s, 1 + rand() % 40, ow, &o); }
    for (uint32_t o2 = 1; o2 < 10; ++o2) winsrv_close_owner(&s, o2); assert(live == 0);        /* nothing leaked */
    printf("window server table test passed\n"); return 0;
}
