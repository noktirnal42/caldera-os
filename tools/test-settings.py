#!/usr/bin/env python3
"""The desktop settings app in QEMU (see test-settings.sh). usage: test-settings.py LOG QMP_SOCKET OUTDIR"""
import os, sys, time, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
from PIL import Image
LOG, SOCK, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def lines():
    try: return open(LOG, errors="replace").read().replace("\r", "").split("\n")
    except OSError: return []
def count(t): return sum(t in l for l in lines())
def wait(t, what, before=0, timeout=40):
    end = time.time() + timeout
    while time.time() < end:
        if count(t) > before: return True
        time.sleep(0.2)
    ok(False, f"timed out: {what} (wanted {t!r}; last: {[l for l in lines() if 'settings:' in l][-3:]})"); return False
def step(action, t, what, timeout=30):
    before = count(t); action()
    if wait(t, what, before, timeout): ok(True, what)
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
OX, OY = 91, 111
def click(x, y): q.move(x, y); time.sleep(0.15); q.button(True); time.sleep(0.06); q.button(False)
def dblclick(x, y): q.move(x, y); time.sleep(0.15); q.button(True); time.sleep(0.04); q.button(False); time.sleep(0.05); q.button(True); time.sleep(0.04); q.button(False)
def bright(im, box, thr=0xC0): return sum(1 for p in im.crop(box).getdata() if p[0] > thr and p[1] > thr and p[2] > thr)
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("settings: window", "settings to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.5)
m = [re.search(r"settings: window \d+ open, (\d+) zones, saved zone (\S+)", l) for l in lines()]; m = [x for x in m if x][0]
ok(int(m.group(1)) >= 60, f"it found the installed time zones ({m.group(1)}) and the saved zone is {m.group(2)}")
s0 = shot("settings-0-time")
ok(bright(s0, (OX + 124, OY + 26, OX + 330, OY + 46)) > 150, "the local time is drawn large at the top of the Date & Time page")
for ch in "kolk": q.type(ch); time.sleep(0.05)
time.sleep(0.5); s1 = shot("settings-1-filter")
ok(bright(s1, (OX + 124, OY + 146, OX + 420, OY + 164), 0x90) > 20 and bright(s1, (OX + 124, OY + 168, OX + 250, OY + 288), 0x90) < 5, "typing filters the zone list down to one row")
step(lambda: q.tap("ret"), "settings: zone Asia/Kolkata -> IST UTC+05:30", "Enter applies the zone through tz and the kernel (IST, UTC+05:30)")
time.sleep(1.2); s2 = shot("settings-2-kolkata")
ok(any("settings: zone Asia/Kolkata" in l for l in lines()), "the zone was applied")
for _ in range(5): q.tap("backspace")
q.tap("esc"); time.sleep(0.3)
for ch in "zzzz": q.type(ch); time.sleep(0.05)
time.sleep(0.5); s3 = shot("settings-3-nomatch")
ok(bright(s3, (OX + 124, OY + 146, OX + 330, OY + 170), 0x50) > 20, "a filter that matches nothing says so")
for _ in range(4): q.tap("backspace")
for ch in "tokyo": q.type(ch); time.sleep(0.05)
time.sleep(0.4)
step(lambda: dblclick(OX + 200, OY + 150 + 7), "settings: zone Asia/Tokyo -> JST UTC+09:00", "a double-click on the zone row applies it (JST, UTC+09:00)")
step(lambda: q.tap("f2"), "settings: page 1", "F2 switches to the Network page")
time.sleep(0.8); s4 = shot("settings-4-network")
ok(sum(1 for p in s4.crop((OX + 124, OY + 40, OX + 480, OY + 70)).getdata() if p[0] > 0xC0 and p[1] < 0x90 and p[2] < 0x70) > 40, "the Network page says plainly that the network service is not running in the desktop session (an error line in the ember colour)")
step(lambda: click(OX + 50, OY + 30 + 2 * 22 + 10), "settings: page 2", "a click on About in the sidebar switches page")
time.sleep(0.8); s5 = shot("settings-5-about")
ok(bright(s5, (OX + 124, OY + 40, OX + 480, OY + 170), 0x90) > 200, "the About page shows version, uptime, memory, processes and screen size")
step(lambda: q.tap("f1"), "settings: page 0", "F1 returns to Date & Time")
before = count("settings: close requested")
q.move(90 + 502 - 12, 96, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
end = time.time() + 15
while time.time() < end and count("settings: close requested") <= before: time.sleep(0.3)
ok(count("settings: close requested") > before, "the close box asks the program, which exits")
print("settings test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
