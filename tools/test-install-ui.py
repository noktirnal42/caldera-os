#!/usr/bin/env python3
"""See test-install-ui.sh. usage: test-install-ui.py cancel|install LOG QMP OUTDIR"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
from PIL import Image
MODE, LOG, SOCK, OUT = sys.argv[1:5]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def text(): return open(LOG, errors="replace").read().replace("\r", "")
def wait(t, what, timeout=150, start=0):
    end = time.time() + timeout
    while time.time() < end:
        if t in text()[start:]: ok(True, what); return True
        time.sleep(0.4)
    ok(False, f"timed out: {what}"); return False
def shot(name):
    p = os.path.join(OUT, f"{MODE}-{name}.ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(p.replace(".ppm", ".png")); os.remove(p); return im
def orange(im, box): return sum(1 for p in im.crop(box).getdata() if p[0] > 0xE0 and 0x50 < p[1] < 0x80 and p[2] < 0x40)
wait("compositor: desktop session: system disk mounted", "the desktop session", 150)
wait("install: window", "the installer program opened its window", 60)
wait("install: 1 blank disk(s)", "exactly one blank disk is offered (the test disks, the system disk and the ESP are not blank, so they are not)", 30)
q = qemu_input.Qemu(SOCK); time.sleep(1.5); q.move(300, 200); time.sleep(0.5)
s1 = shot("1-choose")
ok(orange(s1, (0, 0, 800, 600)) > 200, "the choose screen is drawn (ember accents visible)")
if MODE == "cancel":
    q.tap("ret"); time.sleep(1.0); s2 = shot("2-confirm")
    q.tap("ret"); time.sleep(0.8)                                   # Enter without the word
    s3 = shot("3-no-word")
    ok(sum(1 for a, b in zip(s2.getdata(), s3.getdata()) if a != b) > 50, "Enter without the word changes the screen (a reminder is shown) and nothing starts")
    ok("install: start" not in text(), "no start was requested from the kernel")
    q.type("er"); time.sleep(0.5); q.tap("esc"); time.sleep(0.8)    # a partly typed word, then back
    ok("install: start" not in text(), "Esc leaves the confirmation without starting")
    s4 = shot("4-back")
    ok(sum(1 for a, b in zip(s1.getdata(), s4.getdata()) if a != b) < 600, "the choose screen is back (the typed letters were forgotten)")
    print("installer UI cancel scenario " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
q.tap("ret"); time.sleep(1.0); shot("2-confirm")
q.type("erase"); time.sleep(0.6); shot("3-typed")
n = len(text()); q.tap("ret")
wait("install: start disk", "the person confirmed: the program asked the kernel to start", 20, n)
wait("install: stage 6", "progress is shown: the system volume is being copied", 90)
time.sleep(0.8); shot("4-running")
wait("install: done,", "the kernel reported the installation done", 150)
time.sleep(1.2); s5 = shot("5-done")
ok("installer: done: both volumes written and checked clean" in text() or "installer: done: both volumes written and checked clean" in text().replace("CALDERA ARM64: ", ""), "the kernel's own log says both volumes were checked clean")
ok(sum(1 for p in s5.getdata() if p[0] < 0xC0 and p[1] > 0xC0 and p[2] > 0xB0) > 200, "the done screen shows the mineral-green completion bar")
print("installer UI install scenario " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
