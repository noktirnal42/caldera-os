#!/usr/bin/env python3
"""See test-launch.sh. usage: test-launch.py LOG QMP OUTDIR"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
from PIL import Image
LOG, SOCK, OUT = sys.argv[1:4]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def text(): return open(LOG, errors="replace").read().replace("\r", "")
def wait(t, what, timeout=60, start=0):
    end = time.time() + timeout
    while time.time() < end:
        if t in text()[start:]: ok(True, what); return True
        time.sleep(0.4)
    ok(False, f"timed out: {what}"); return False
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); Image.open(p).convert("RGB").save(p.replace(".ppm", ".png")); os.remove(p)
wait("compositor: desktop session: system disk mounted", "the desktop session", 150)
wait("launch: window", "the launcher opened its window", 30)
wait("3 package(s)", "it found the three installed packages", 10)
q = qemu_input.Qemu(SOCK); time.sleep(1.5); q.move(300, 200); time.sleep(0.5); shot("launch-1-list")
# start each package by selecting it through the keyboard: Down, then Enter
results = {}
def focus_launcher():                                # the launched programs take the focus: click the launcher's title bar
    q.move(110, 99); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False); time.sleep(0.5)
for step in range(3):
    focus_launcher(); n = len(text()); q.tap("ret"); time.sleep(0.3)
    end = time.time() + 10
    while time.time() < end and "launch: start" not in text()[n:]: time.sleep(0.2)
    line = [l for l in text()[n:].split("\n") if "launch: start" in l]
    name = line[0].split("start ")[1].split(" ")[0] if line else "?"
    time.sleep(4); results[name] = text()[n:]
    focus_launcher(); q.tap("down"); time.sleep(0.5)
ok(set(results) == {"GDOK", "GDNO", "BADP"}, f"all three packages were started from the launcher ({sorted(results)})")
r = results.get("GDOK", "")
ok("pkg: starting /APPS/GDOK/GDOK.ELF with capabilities: debug,gui" in r, "GDOK is started with exactly debug,gui (its signed manifest)")
ok("gdemo: window" in r and "could not open a window" not in r, "GDOK opened its window: the gui capability was granted")
r = results.get("GDNO", "")
ok("with capabilities: debug" in r and "debug,gui" not in r, "GDNO is started with only debug")
ok("could not open a window (error -2)" in r, "GDNO's window request was REFUSED by the kernel (permission): the program is the same, the capability is not")
r = results.get("BADP", "")
ok("MODIFIED" in r and "does not verify" in r, "BADP, changed after signing, is detected and not started")
ok("BADP.ELF with capabilities" not in r, "BADP was never started")
shot("launch-2-after")
print("launcher screen test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
