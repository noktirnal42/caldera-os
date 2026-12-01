#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../kernel/usb_hid.h"
#include "../kernel/input_core.h"
/* HID keyboard usages (USB HID Usage Tables, Keyboard page) with the character each produces unshifted and shifted on a US layout, written out key by key. The reports
 * go through hid_usage_to_linux and then input_core's own US layout: the two tables were written separately and must agree for every key. */
static const struct { unsigned usage; char plain, shifted; } K[] = {
    {4,'a','A'},{5,'b','B'},{6,'c','C'},{7,'d','D'},{8,'e','E'},{9,'f','F'},{10,'g','G'},{11,'h','H'},{12,'i','I'},{13,'j','J'},{14,'k','K'},{15,'l','L'},{16,'m','M'},{17,'n','N'},{18,'o','O'},{19,'p','P'},{20,'q','Q'},{21,'r','R'},{22,'s','S'},{23,'t','T'},{24,'u','U'},{25,'v','V'},{26,'w','W'},{27,'x','X'},{28,'y','Y'},{29,'z','Z'},
    {30,'1','!'},{31,'2','@'},{32,'3','#'},{33,'4','$'},{34,'5','%'},{35,'6','^'},{36,'7','&'},{37,'8','*'},{38,'9','('},{39,'0',')'},{40,'\n','\n'},{41,27,27},{42,8,8},{43,'\t','\t'},{44,' ',' '},{45,'-','_'},{46,'=','+'},{47,'[','{'},{48,']','}'},{49,'\\','|'},{51,';',':'},{52,'\'','"'},{53,'`','~'},{54,',','<'},{55,'.','>'},{56,'/','?'},
};
static input_t in; static input_event e;
static void feed(const hid_event *ev, int n) { for (int i = 0; i < n; ++i) input_feed(&in, 0, ev[i].type, ev[i].code, ev[i].value); }
int main(void) {
    hid_event ev[HID_MAX_EVENTS]; hid_state ks; memset(&ks, 0, sizeof ks); input_init(&in, 800, 600);
    for (unsigned i = 0; i < sizeof K / sizeof K[0]; ++i) {
        uint8_t down[8] = { 0, 0, (uint8_t)K[i].usage, 0, 0, 0, 0, 0 }, up[8] = { 0 }, shift[8] = { 2, 0, (uint8_t)K[i].usage, 0, 0, 0, 0, 0 };
        feed(ev, hid_keyboard_report(&ks, down, 8, ev)); feed(ev, hid_keyboard_report(&ks, up, 8, ev));
        assert(input_pop(&in, &e) && e.kind == INPUT_EV_KEY && e.key == K[i].plain && !input_pop(&in, &e));
        feed(ev, hid_keyboard_report(&ks, shift, 8, ev)); feed(ev, hid_keyboard_report(&ks, up, 8, ev));
        assert(input_pop(&in, &e) && e.kind == INPUT_EV_KEY && e.key == K[i].shifted && !input_pop(&in, &e));
    }
    { static const struct { unsigned usage; int linux_code; } N[] = { {82,103},{81,108},{80,105},{79,106},{74,102},{77,107},{75,104},{78,109},{73,110},{76,111},{58,59},{59,60},{60,61},{61,62},{62,63},{63,64},{64,65},{65,66},{66,67},{67,68},{68,87},{69,88},{84,98},{85,55},{88,96},{98,82},{99,83},{89,79},{97,73} };
      for (unsigned i = 0; i < sizeof N / sizeof N[0]; ++i) assert(hid_usage_to_linux(N[i].usage) == N[i].linux_code);          /* navigation, function and keypad keys: Linux input-event-codes.h values */
      assert(hid_usage_to_linux(0) == 0 && hid_usage_to_linux(3) == 0 && hid_usage_to_linux(200) == 0); }
    /* reports: rollover, releases, modifiers, phantom, short, garbage */
    { hid_state s; memset(&s, 0, sizeof s); uint8_t a[8] = { 0, 0, 4, 5, 0, 0, 0, 0 }; int n = hid_keyboard_report(&s, a, 8, ev); assert(n == 3 && ev[0].code == 30 && ev[0].value == 1 && ev[1].code == 48 && ev[2].type == EV_SYN);
      uint8_t b[8] = { 0, 0, 5, 6, 0, 0, 0, 0 }; n = hid_keyboard_report(&s, b, 8, ev); assert(n == 3 && ev[0].code == 30 && ev[0].value == 0 && ev[1].code == 46 && ev[1].value == 1);        /* a released, c pressed, b still held */
      assert(hid_keyboard_report(&s, b, 8, ev) == 0);                                                                                                                                         /* no change: no events */
      uint8_t ph[8] = { 0, 0, 1, 1, 1, 1, 1, 1 }; assert(hid_keyboard_report(&s, ph, 8, ev) == 0 && s.keys[0] == 5);                                                                           /* phantom: state kept */
      uint8_t m[8] = { 0x22, 0, 5, 6, 0, 0, 0, 0 }; n = hid_keyboard_report(&s, m, 8, ev); assert(n == 3 && ev[0].code == 42 && ev[0].value == 1 && ev[1].code == 54 && ev[1].value == 1);     /* left and right shift */
      assert(hid_keyboard_report(&s, b, 7, ev) == 0 && hid_keyboard_report(&s, b, 0, ev) == 0); }
    { hid_state s; memset(&s, 0, sizeof s); uint8_t neg[3] = { 0, 0xFD, 0x03 }; int nn = hid_mouse_report(&s, neg, 3, ev); assert(nn == 3 && ev[0].code == REL_X && ev[0].value == -3 && ev[1].code == REL_Y && ev[1].value == 3); }
    { hid_state s; memset(&s, 0, sizeof s); uint8_t r[4] = { 1, 5, 0xFB, 0xFF }; int n = hid_mouse_report(&s, r, 4, ev); assert(n == 5 && ev[0].code == BTN_LEFT && ev[0].value == 1 && ev[1].type == EV_REL && ev[1].code == REL_X && ev[1].value == 5 && ev[2].code == REL_Y && ev[2].value == -5 && ev[3].code == REL_WHEEL && ev[3].value == -1);
      uint8_t r2[3] = { 6, 0, 0 }; n = hid_mouse_report(&s, r2, 3, ev); assert(n == 4 && ev[0].code == BTN_LEFT && ev[0].value == 0 && ev[1].code == BTN_RIGHT && ev[2].code == BTN_MIDDLE); assert(hid_mouse_report(&s, r2, 2, ev) == 0); }
    { hid_state s; memset(&s, 0, sizeof s); uint8_t r[6] = { 1, 0x34, 0x12, 0xFF, 0x7F, 0 }; int n = hid_tablet_report(&s, r, 6, ev); assert(n == 4 && ev[0].code == BTN_LEFT && ev[1].type == EV_ABS && ev[1].code == ABS_X && ev[1].value == 0x1234 && ev[2].code == ABS_Y && ev[2].value == 0x7FFF && ev[3].type == EV_SYN);
      assert(hid_tablet_report(&s, r, 5, ev) == 0); }
    srand(2); for (int i = 0; i < 300000; ++i) { hid_state s; memset(&s, 0, sizeof s); uint8_t r[10]; for (int k = 0; k < 10; ++k) r[k] = (uint8_t)rand(); unsigned l = (unsigned)(rand() % 11); assert(hid_keyboard_report(&s, r, l, ev) <= HID_MAX_EVENTS); assert(hid_mouse_report(&s, r, l, ev) <= HID_MAX_EVENTS); assert(hid_tablet_report(&s, r, l, ev) <= HID_MAX_EVENTS); }
    printf("usb hid test passed (%u keys agree with the US layout, reports decoded)\n", (unsigned)(sizeof K / sizeof K[0]));
    return 0;
}
