#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/bootcfg.h"

static int parse(const char *s, caldera_bootcfg *c) { return bootcfg_parse(s, strlen(s), c); }
#define H64 "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
int main(void) {
    caldera_bootcfg c;
    /* parsing */
    assert(parse("caldera-boot 1\nactive A\n", &c) == 0 && c.active == 'A' && !c.trial && c.tries == 0);
    assert(parse("caldera-boot 1\r\nactive B\r\ntrial A\r\ntries 3\r\nfailed B\r\nhash A " H64 "\r\nhash B " H64 "\r\n", &c) == 0 && c.active == 'B' && c.trial == 'A' && c.tries == 3 && c.failed == 'B' && c.has_hash[0] && c.has_hash[1] && c.hash[0][0] == 0x01);
    assert(parse("caldera-boot 1\nactive A\ntries 5\n", &c) == 0 && c.tries == 0);                       /* tries without a trial are dropped */
    assert(parse("", &c) == BOOTCFG_E_HEADER && parse("\n\n", &c) == BOOTCFG_E_HEADER && parse("caldera-boot 2\nactive A\n", &c) == BOOTCFG_E_HEADER);
    assert(parse("caldera-boot 1\n", &c) == BOOTCFG_E_MISSING);
    assert(parse("caldera-boot 1\nactive A", &c) == BOOTCFG_E_SYNTAX);                                      /* truncated: no final newline */
    assert(parse("caldera-boot 1\nactive C\n", &c) == BOOTCFG_E_VALUE && parse("caldera-boot 1\nactive AB\n", &c) == BOOTCFG_E_VALUE);
    assert(parse("caldera-boot 1\nactive A\nactive B\n", &c) == BOOTCFG_E_VALUE);
    assert(parse("caldera-boot 1\nactive A\ntrial A\n", &c) == BOOTCFG_E_VALUE);                            /* a slot cannot be on trial against itself */
    assert(parse("caldera-boot 1\nactive A\ntrial B\ntries 10\n", &c) == BOOTCFG_E_VALUE && parse("caldera-boot 1\nactive A\ntrial B\ntries x\n", &c) == BOOTCFG_E_VALUE);
    assert(parse("caldera-boot 1\nactive A\nhash A abcd\n", &c) == BOOTCFG_E_VALUE && parse("caldera-boot 1\nactive A\nhash C " H64 "\n", &c) == BOOTCFG_E_VALUE);
    assert(parse("caldera-boot 1\nactive A\nhash A " H64 "\nhash A " H64 "\n", &c) == BOOTCFG_E_VALUE);
    assert(parse("caldera-boot 1\nactive A\nbogus x\n", &c) == BOOTCFG_E_SYNTAX && parse("caldera-boot 1\nactive A\nactive\n", &c) == BOOTCFG_E_SYNTAX);
    assert(parse("caldera-boot 1\nactive A\n\x01\n", &c) == BOOTCFG_E_SYNTAX);
    { char big[700]; memset(big, 'x', sizeof big); assert(bootcfg_parse(big, sizeof big, &c) == BOOTCFG_E_TOO_BIG); }

    /* format / parse round trip */
    { caldera_bootcfg a; bootcfg_default(&a); uint8_t h[32]; for (int i = 0; i < 32; ++i) h[i] = (uint8_t)(i * 9 + 1);
      assert(bootcfg_stage(&a, 'B', h, 3) == 0); a.failed = 'A'; char buf[BOOTCFG_MAX_BYTES]; size_t n = bootcfg_format(&a, buf, sizeof buf); assert(n > 20 && n < BOOTCFG_MAX_BYTES);
      caldera_bootcfg b; assert(bootcfg_parse(buf, n, &b) == 0 && b.active == 'A' && b.trial == 'B' && b.tries == 3 && b.failed == 'A' && b.has_hash[1] && !memcmp(b.hash[1], h, 32) && !b.has_hash[0]);
      assert(bootcfg_format(&a, buf, 20) == 0); }

    /* the boot rule */
    { caldera_bootcfg a; bootcfg_default(&a); bootcfg_choice ch = bootcfg_choose(&a); assert(ch.slot == 'A' && !ch.trial && !ch.must_write); }          /* no trial: boot A, nothing to write */
    { caldera_bootcfg a; bootcfg_default(&a); assert(bootcfg_stage(&a, 'A', 0, 2) < 0 && bootcfg_stage(&a, 'C', 0, 2) < 0 && bootcfg_stage(&a, 'B', 0, 0) < 0 && bootcfg_stage(&a, 'B', 0, 10) < 0);
      assert(bootcfg_stage(&a, 'B', 0, 2) == 0);
      bootcfg_choice c1 = bootcfg_choose(&a); assert(c1.slot == 'B' && c1.trial && c1.must_write && a.tries == 1);                              /* a try is spent BEFORE the jump */
      bootcfg_choice c2 = bootcfg_choose(&a); assert(c2.slot == 'B' && c2.trial && a.tries == 0);
      bootcfg_choice c3 = bootcfg_choose(&a); assert(c3.slot == 'A' && !c3.trial && c3.must_write && !a.trial && a.failed == 'B');                  /* exhausted: rolled back, A boots */
      bootcfg_choice c4 = bootcfg_choose(&a); assert(c4.slot == 'A' && !c4.must_write); }
    { caldera_bootcfg a; bootcfg_default(&a); bootcfg_stage(&a, 'B', 0, 3); bootcfg_choose(&a);                                                  /* confirm after a healthy boot */
      assert(bootcfg_confirm(&a, 'A') == 0 && a.trial == 'B');                                                                                     /* confirming the wrong slot changes nothing */
      assert(bootcfg_confirm(&a, 'B') == 1 && a.active == 'B' && !a.trial && !a.failed && a.tries == 0);
      assert(bootcfg_confirm(&a, 'B') == 0);
      bootcfg_choice ch = bootcfg_choose(&a); assert(ch.slot == 'B' && !ch.must_write); }
    { caldera_bootcfg a; bootcfg_default(&a); bootcfg_stage(&a, 'B', 0, 3);                                                                          /* a slot that fails to load or verify */
      assert(bootcfg_slot_failed(&a, 'B') == 'A' && !a.trial && a.failed == 'B');
      assert(bootcfg_slot_failed(&a, 'A') == 0);                                                                                                    /* nothing left to try */
      bootcfg_stage(&a, 'B', 0, 3); assert(bootcfg_slot_failed(&a, 'A') == 'B' && a.trial == 'B'); }                                               /* damaged active slot: the trial is the last hope */

    /* property: whatever sequence of events happens, the config stays valid, and a trial that never confirms always ends on the active slot after at most `tries` boots */
    srand(5);
    for (int it = 0; it < 200000; ++it) {
        caldera_bootcfg a; bootcfg_default(&a); if (rand() & 1) a.active = 'B';
        char other = a.active == 'A' ? 'B' : 'A';
        if (rand() % 3) assert(bootcfg_stage(&a, other, rand() & 1 ? (const uint8_t *)"0123456789abcdef0123456789abcdef" : 0, 1 + (unsigned)(rand() % 9)) == 0);
        unsigned tries0 = a.trial ? a.tries : 0; unsigned boots_of_trial = 0; char act0 = a.active;
        for (int step = 0; step < 14; ++step) {
            int op = rand() % 4;
            if (op == 0) { bootcfg_choice ch = bootcfg_choose(&a); if (ch.trial) ++boots_of_trial; assert(ch.slot == a.active || ch.slot == a.trial); }
            else if (op == 1) { char slot = rand() & 1 ? 'A' : 'B'; bootcfg_slot_failed(&a, slot); }
            else if (op == 2) { if (a.trial && rand() % 4 == 0) { bootcfg_confirm(&a, a.trial); break; } }
            else { char buf[BOOTCFG_MAX_BYTES]; size_t n = bootcfg_format(&a, buf, sizeof buf); caldera_bootcfg b; assert(n && bootcfg_parse(buf, n, &b) == 0 && b.active == a.active && b.trial == a.trial && b.tries == a.tries); }
            assert((a.active == 'A' || a.active == 'B') && a.trial != a.active && a.tries <= BOOTCFG_MAX_TRIES && (a.trial || a.tries == 0));
            assert(boots_of_trial <= tries0);                                                                        /* never more trial boots than were granted */
        }
        (void)act0;
    }
    /* a trial that never confirms: after exactly `tries` boots of it, the next boot is the active slot */
    for (unsigned t = 1; t <= 9; ++t) { caldera_bootcfg a; bootcfg_default(&a); bootcfg_stage(&a, 'B', 0, t); unsigned trial_boots = 0; for (int i = 0; i < 20; ++i) { bootcfg_choice ch = bootcfg_choose(&a); if (ch.trial) ++trial_boots; else break; } assert(trial_boots == t && a.active == 'A' && !a.trial); }
    /* fuzz */
    for (int it = 0; it < 100000; ++it) { char buf[300]; size_t n = (size_t)(rand() % 300); for (size_t i = 0; i < n; ++i) buf[i] = (char)(it & 1 ? "ABab01 \nhashactivetrial"[rand() % 22] : rand()); caldera_bootcfg f; if (bootcfg_parse(buf, n, &f) == 0) { assert(f.active == 'A' || f.active == 'B'); assert(f.trial != f.active); } }
    puts("boot slot tests passed");
    return 0;
}
