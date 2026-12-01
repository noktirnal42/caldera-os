#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/input_core.h"

/* The US keyboard, written key by key (Linux key code, plain character, shifted character) separately from the compact tables in input_core.c: the two must agree exactly. */
static const struct { unsigned code; char plain, shifted; } US[] = {
    {2,'1','!'},{3,'2','@'},{4,'3','#'},{5,'4','$'},{6,'5','%'},{7,'6','^'},{8,'7','&'},{9,'8','*'},{10,'9','('},{11,'0',')'},{12,'-','_'},{13,'=','+'},
    {16,'q','Q'},{17,'w','W'},{18,'e','E'},{19,'r','R'},{20,'t','T'},{21,'y','Y'},{22,'u','U'},{23,'i','I'},{24,'o','O'},{25,'p','P'},{26,'[','{'},{27,']','}'},
    {30,'a','A'},{31,'s','S'},{32,'d','D'},{33,'f','F'},{34,'g','G'},{35,'h','H'},{36,'j','J'},{37,'k','K'},{38,'l','L'},{39,';',':'},{40,'\'','"'},{41,'`','~'},
    {43,'\\','|'},{44,'z','Z'},{45,'x','X'},{46,'c','C'},{47,'v','V'},{48,'b','B'},{49,'n','N'},{50,'m','M'},{51,',','<'},{52,'.','>'},{53,'/','?'},{57,' ',' '},
    {28,'\n','\n'},{14,8,8},{15,'\t','\t'},{1,27,27},{111,127,127},
    {71,'7','7'},{72,'8','8'},{73,'9','9'},{74,'-','-'},{75,'4','4'},{76,'5','5'},{77,'6','6'},{78,'+','+'},{79,'1','1'},{80,'2','2'},{81,'3','3'},{82,'0','0'},{83,'.','.'},
    {55,'*','*'},{96,'\n','\n'},{98,'/','/'},
};
static input_t in;
static input_event e;
static void press(unsigned code) { input_feed(&in, 0, EV_KEY, code, 1); }
static void release(unsigned code) { input_feed(&in, 0, EV_KEY, code, 0); }
static void syn(void) { input_feed(&in, 0, EV_SYN, 0, 0); }
static int next_key(void) { assert(input_pop(&in, &e) && e.kind == INPUT_EV_KEY); return e.key; }
static void drain(void) { while (input_pop(&in, &e)) {} }

int main(void) {
    input_init(&in, 800, 600);
    assert(in.x == 400 && in.y == 300 && !input_pop(&in, &e));

    /* ---- the exact layout ---- */
    for (unsigned i = 0; i < sizeof US / sizeof US[0]; ++i) {
        press(US[i].code); release(US[i].code); assert(next_key() == US[i].plain);
        press(42); press(US[i].code); release(US[i].code); release(42); assert(next_key() == US[i].shifted);
    }
    { int mapped = 0; for (unsigned code = 1; code < 128; ++code) { press(code); release(code); if (input_pop(&in, &e)) ++mapped; }
      assert(mapped == (int)(sizeof US / sizeof US[0]) + 12 + 9 && "only the table, F1-F12 and nine navigation keys produce events"); drain(); press(58); release(58); drain(); }          /* (the sweep toggled caps lock once: toggle it back) */
    /* ---- keyboard: US layout, every printable character is reachable, shift and caps lock behave ---- */
    int seen[128] = {0};
    for (unsigned code = 1; code < 128; ++code) {
        press(code); release(code);
        if (input_pop(&in, &e)) { assert(e.kind == INPUT_EV_KEY && e.key > 0); if (e.key < 128) ++seen[e.key]; }
        press(42); press(code); release(code); release(42);                              /* with left shift */
        while (input_pop(&in, &e)) if (e.kind == INPUT_EV_KEY && e.key < 128) ++seen[e.key];
    }
    for (int c = 32; c < 127; ++c) assert(seen[c] >= 1);                                  /* all 95 printable ASCII characters can be typed */
    press(30); release(30); assert(next_key() == 'a');
    press(54); press(30); release(30); release(54); assert(next_key() == 'A');          /* right shift */
    press(58); release(58); press(30); release(30); assert(next_key() == 'A');          /* caps lock on */
    press(42); press(30); release(30); release(42); assert(next_key() == 'a');          /* shift undoes caps for letters */
    press(42); press(2); release(2); release(42); assert(next_key() == '!');            /* but not for symbols: shift-1 is '!' */
    press(58); release(58); press(2); release(2); assert(next_key() == '1');            /* caps lock does not shift digits; caps is now off again */
    press(30); release(30); assert(next_key() == 'a');
    press(28); release(28); assert(next_key() == '\n'); press(14); release(14); assert(next_key() == 8);
    press(15); release(15); assert(next_key() == '\t'); press(57); release(57); assert(next_key() == ' ');
    press(103); release(103); assert(next_key() == INPUT_KEY_UP); press(59); release(59); assert(next_key() == INPUT_KEY_F1);
    press(88); release(88); assert(next_key() == INPUT_KEY_F1 + 11);
    drain();
    /* modifiers ride along: Alt-Tab */
    press(56); press(15); assert(input_pop(&in, &e) && e.key == '\t' && (e.mods & INPUT_MOD_ALT)); release(15); release(56);
    press(29); press(46); assert(input_pop(&in, &e) && e.key == 'c' && (e.mods & INPUT_MOD_CTRL)); release(46); release(29);
    /* a lone modifier press makes no event; a repeat of a held key repeats it; a repeat of a key never pressed is ignored; a duplicate press is ignored */
    press(42); assert(!input_pop(&in, &e)); release(42);
    press(30); input_feed(&in, 0, EV_KEY, 30, 2); input_feed(&in, 0, EV_KEY, 30, 2); press(30); release(30); assert(next_key() == 'a' && next_key() == 'a' && next_key() == 'a' && !input_pop(&in, &e));
    input_feed(&in, 0, EV_KEY, 31, 2); assert(!input_pop(&in, &e));
    release(99); release(99); assert(!input_pop(&in, &e));
    /* a stuck modifier cannot outlive its release */
    press(42); release(42); press(30); release(30); assert(next_key() == 'a');
    /* unknown codes and out-of-range codes do nothing and do not crash */
    press(0); press(200); press(255); press(256); press(100000); release(100000); input_feed(&in, 0, 99, 1, 1); input_feed(&in, 9, EV_KEY, 30, 1); input_feed(&in, 0, EV_ABS, 5, 1); assert(!input_pop(&in, &e));
    memset(in.keys, 0, sizeof in.keys);

    /* ---- absolute pointer: the full range maps onto the whole screen, exactly ---- */
    input_feed(&in, 0, EV_ABS, ABS_X, 0); input_feed(&in, 0, EV_ABS, ABS_Y, 0); syn();
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_MOVE && e.x == 0 && e.y == 0);
    input_feed(&in, 0, EV_ABS, ABS_X, 32767); input_feed(&in, 0, EV_ABS, ABS_Y, 32767); syn();
    assert(input_pop(&in, &e) && e.x == 799 && e.y == 599);
    input_feed(&in, 0, EV_ABS, ABS_X, 16384); input_feed(&in, 0, EV_ABS, ABS_Y, 16384); syn();
    assert(input_pop(&in, &e) && e.x == 399 && e.y == 299);             /* floor(16384 * 799 / 32767) */
    input_feed(&in, 0, EV_ABS, ABS_X, 99999); input_feed(&in, 0, EV_ABS, ABS_Y, -5); syn();         /* out of range is clamped */
    assert(input_pop(&in, &e) && e.x == 799 && e.y == 0);
    syn(); assert(!input_pop(&in, &e));                                                                  /* no change: no event */
    input_set_abs_range(&in, 1, 0, 100, 1123); input_set_abs_range(&in, 1, 1, -50, 50);                  /* another device with its own ranges */
    input_feed(&in, 1, EV_ABS, ABS_X, 100); input_feed(&in, 1, EV_ABS, ABS_Y, -50); syn(); assert(input_pop(&in, &e) && e.x == 0 && e.y == 0);
    input_feed(&in, 1, EV_ABS, ABS_X, 1123); input_feed(&in, 1, EV_ABS, ABS_Y, 50); syn(); assert(input_pop(&in, &e) && e.x == 799 && e.y == 599);
    input_set_abs_range(&in, 1, 0, 5, 5); input_set_abs_range(&in, 9, 0, 0, 1);                           /* a bad range is ignored */
    assert(in.abs_min[1][0] == 100 && in.abs_max[1][0] == 1123);

    /* ---- buttons: the event carries the position of the same frame, in order: move, then press ---- */
    drain();
    input_feed(&in, 0, EV_ABS, ABS_X, 8192); input_feed(&in, 0, EV_ABS, ABS_Y, 8192); input_feed(&in, 0, EV_KEY, BTN_LEFT, 1); syn();
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_MOVE && e.x == 199 && e.y == 149);
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_DOWN && e.button == 0 && e.x == 199 && e.y == 149);
    input_feed(&in, 0, EV_KEY, BTN_LEFT, 1); syn(); assert(!input_pop(&in, &e));                         /* a repeated press */
    input_feed(&in, 0, EV_KEY, BTN_LEFT, 0); syn(); assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_UP && e.button == 0);
    input_feed(&in, 0, EV_KEY, BTN_LEFT, 0); syn(); assert(!input_pop(&in, &e));                         /* a release with no press */
    input_feed(&in, 0, EV_KEY, BTN_RIGHT, 1); input_feed(&in, 0, EV_KEY, BTN_MIDDLE, 1); syn();
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_DOWN && e.button == 1); assert(input_pop(&in, &e) && e.button == 2);
    input_feed(&in, 0, EV_KEY, BTN_RIGHT, 0); input_feed(&in, 0, EV_KEY, BTN_MIDDLE, 0); syn(); drain();
    input_feed(&in, 0, EV_KEY, BTN_TOUCH, 1); syn(); assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_DOWN && e.button == 0);   /* a touch is a left click */
    input_feed(&in, 0, EV_KEY, BTN_TOUCH, 0); syn(); assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_UP);
    input_feed(&in, 0, EV_KEY, BTN_LEFT, 1); input_feed(&in, 0, EV_KEY, BTN_LEFT, 0); input_feed(&in, 0, EV_KEY, BTN_LEFT, 1); syn();          /* a quick click-release-click in one frame keeps its order */
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_DOWN); assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_UP); assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_DOWN);
    input_feed(&in, 0, EV_KEY, BTN_LEFT, 0); syn(); drain();

    /* ---- relative pointer ---- */
    input_set_pointer(&in, 100, 100);
    input_feed(&in, 2, EV_REL, REL_X, 15); input_feed(&in, 2, EV_REL, REL_Y, -7); syn();
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_POINTER_MOVE && e.x == 115 && e.y == 93);
    input_feed(&in, 2, EV_REL, REL_X, -5000); input_feed(&in, 2, EV_REL, REL_Y, 5000); syn();            /* a huge jump is limited and the pointer stays on screen */
    assert(input_pop(&in, &e) && e.x == 0 && e.y == 599);
    assert(in.x >= 0 && in.y >= 0 && in.x < 800 && in.y < 600);
    input_feed(&in, 2, EV_REL, REL_X, -10); syn(); assert(!input_pop(&in, &e));                         /* already at the left edge: nothing changes */
    input_set_pointer(&in, -50, 99999); assert(in.x == 0 && in.y == 599);
    /* scrolling */
    input_feed(&in, 2, EV_REL, REL_WHEEL, 1); input_feed(&in, 2, EV_REL, REL_WHEEL, 2); syn();
    assert(input_pop(&in, &e) && e.kind == INPUT_EV_SCROLL && e.dz == 3);
    input_feed(&in, 2, EV_REL, REL_WHEEL, -100000); syn(); assert(input_pop(&in, &e) && e.dz == -64);

    /* ---- the queue is bounded and counts what it drops; a device that never sends SYN cannot lose button transitions or run away ---- */
    drain(); in.dropped = 0;
    for (int i = 0; i < INPUT_QUEUE + 40; ++i) { press(30); release(30); }
    assert(in.count == INPUT_QUEUE && in.dropped == 40);
    drain();
    for (int i = 0; i < 100; ++i) input_feed(&in, 0, EV_KEY, BTN_LEFT, i & 1 ? 0 : 1);
    syn(); int downs = 0, ups = 0; while (input_pop(&in, &e)) { downs += e.kind == INPUT_EV_POINTER_DOWN; ups += e.kind == INPUT_EV_POINTER_UP; }
    assert(downs + ups + (int)in.dropped >= 90 && downs - ups >= 0 && downs - ups <= 1);

    /* ---- fuzz: random events from random devices never break the invariants (run under ASan/UBSan) ---- */
    srand(7); unsigned long long pops = 0;
    input_init(&in, 1280, 800);
    for (long i = 0; i < 3000000; ++i) {
        unsigned type = (unsigned)(rand() % 5), code = (unsigned)(rand() % 3 == 0 ? rand() % 700 : rand() % 130), dev = (unsigned)(rand() % 6);
        int value = rand() % 7 == 0 ? (int)(((unsigned)rand() << 16) ^ (unsigned)rand()) : rand() % 40000 - 3000;
        if (type == 4) { type = EV_SYN; code = 0; }
        input_feed(&in, dev, type, code, value);
        assert(in.x >= 0 && in.x < 1280 && in.y >= 0 && in.y < 800 && in.count <= INPUT_QUEUE && in.npend <= INPUT_PENDING_BUTTONS);
        if (rand() % 3 == 0) while (input_pop(&in, &e)) {
            ++pops;
            assert(e.x >= 0 && e.x < 1280 && e.y >= 0 && e.y < 800 && e.kind >= INPUT_EV_POINTER_MOVE && e.kind <= INPUT_EV_KEY);
            if (e.kind == INPUT_EV_KEY) assert(e.key > 0 && (e.key < 128 || (e.key >= INPUT_KEY_UP && e.key < INPUT_KEY_F1 + 12)));
            if (e.kind == INPUT_EV_POINTER_DOWN || e.kind == INPUT_EV_POINTER_UP) assert(e.button >= 0 && e.button <= 2);
        }
    }
    assert(pops > 1000);

    /* software key repeat: nothing before the delay, then every interval while held; releasing stops; non-producing keys don't repeat */
    { input_t r; input_init(&r, 800, 600); input_event ev;
      input_feed(&r, 0, EV_KEY, 16, 1);                                    /* press 'q' (keycode 16) */
      assert(input_pop(&r, &ev) && ev.key == 'q'); assert(!input_pop(&r, &ev));
      input_tick(&r, 100); assert(!input_pop(&r, &ev));                    /* too soon */
      input_tick(&r, INPUT_REPEAT_DELAY_MS); assert(input_pop(&r, &ev) && ev.key == 'q'); assert(!input_pop(&r, &ev));
      input_tick(&r, INPUT_REPEAT_DELAY_MS + 10); assert(!input_pop(&r, &ev));   /* not yet another interval */
      input_tick(&r, INPUT_REPEAT_DELAY_MS + INPUT_REPEAT_INTERVAL_MS); assert(input_pop(&r, &ev) && ev.key == 'q');
      int n = 0; while (input_pop(&r, &ev)) ++n; assert(n == 0);
      input_feed(&r, 0, EV_KEY, 16, 0);                                    /* release */
      input_tick(&r, INPUT_REPEAT_DELAY_MS + 10 * INPUT_REPEAT_INTERVAL_MS); assert(!input_pop(&r, &ev));
      /* a held modifier alone never repeats */
      input_feed(&r, 0, EV_KEY, 42, 1);                                    /* left shift */
      input_tick(&r, 1000); assert(!input_pop(&r, &ev));
      /* repeat uses current modifiers: shift+q repeats 'Q' */
      input_feed(&r, 0, EV_KEY, 16, 1); assert(input_pop(&r, &ev) && ev.key == 'Q');
      input_tick(&r, 1000 + INPUT_REPEAT_DELAY_MS); assert(input_pop(&r, &ev) && ev.key == 'Q');
      /* releasing the other key disarms */
      input_feed(&r, 0, EV_KEY, 16, 0); input_tick(&r, 100000); assert(!input_pop(&r, &ev)); }

    printf("input core test passed (%llu events decoded)\n", pops);
    return 0;
}
