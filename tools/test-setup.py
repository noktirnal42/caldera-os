#!/usr/bin/env python3
"""See test-setup.sh. usage: test-setup.py first|again LOG QMP OUTDIR"""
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
    p = os.path.join(OUT, f"{name}.ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); Image.open(p).convert("RGB").save(p.replace(".ppm", ".png")); os.remove(p)
wait("compositor: desktop session: system disk mounted", "the installed system's desktop session", 150)
time.sleep(6)
if MODE == "again":
    ok("started /BIN/SETUP.ELF" not in text(), "the assistant did not start on the second boot")
    ok("setup: window" not in text(), "no setup window was opened")
    print("setup second boot " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
wait("started /BIN/SETUP.ELF", "the kernel started the setup assistant", 30)
wait("setup: window", "the assistant opened its window", 30)
q = qemu_input.Qemu(SOCK); time.sleep(1.5); q.move(300, 200); time.sleep(0.5)
shot("setup-1-welcome")
q.tap("ret"); wait("setup: page 1", "Enter moves to the time zone page", 15); time.sleep(0.5)
q.type("berlin"); time.sleep(0.8); shot("setup-2-zone")
q.tap("ret"); wait("setup: page 2", "Enter chooses the filtered zone and moves to the name page", 15); time.sleep(0.5)
q.tap("ret"); time.sleep(0.8); shot("setup-3-name-empty")
ok("setup: page 3" not in text(), "an empty name is refused (the page does not advance)")
q.type("Test-Box"); time.sleep(0.6); shot("setup-4-name")
q.tap("ret"); wait("setup: page 3", "a valid name moves to the finish page", 15); time.sleep(0.5); shot("setup-5-finish")
q.tap("ret")
wait("setup: applied zone Europe/Berlin name test-box -> ok", "finishing applied the zone and the name", 30)
time.sleep(1.0); shot("setup-6-done")
print("setup first boot " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
