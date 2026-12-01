#!/usr/bin/env python3
"""Activity monitor test driver (see test-mon.sh). usage: test-mon.py LOG QMP_SOCKET OUTDIR"""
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
def wait(t, what, before=0, timeout=30):
    end = time.time() + timeout
    while time.time() < end:
        if count(t) > before: return True
        time.sleep(0.2)
    ok(False, f"timed out: {what} (wanted {t!r}; last: {[l for l in lines() if 'mon:' in l][-3:]})"); return False
def dumps():
    out, cur = [], None
    for l in lines():
        m = re.search(r"mon: (\d+) processes, sorted by (\d)", l)
        if m: cur = {"n": int(m.group(1)), "sort": int(m.group(2)), "rows": []}; out.append(cur); continue
        m = re.search(r"mon: row (\d+): (\d+) (\S+) (\S+)$", l)
        if m and cur is not None: cur["rows"].append((int(m.group(2)), m.group(3), m.group(4)))
    return out
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
def click(x, y): q.move(x, y); time.sleep(0.15); q.button(True); time.sleep(0.06); q.button(False)
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("mon: window", "the monitor to open its window", 0, 60)
wait("term: window", "the terminal to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(2.0)
MX, MY = 118 + 1, 114 + 20 + 1                       # the monitor is the second window: cascaded by (28, 24); picture origin inside the frame
d0 = dumps()[0]
ok(d0["n"] >= 3 and any(n == "MON.ELF" for _, _, n in d0["rows"]) and any(n == "TERM.ELF" for _, _, n in d0["rows"]), f"the list shows the running programs ({[n for _, _, n in d0['rows']]})")
ok([p for p, _, _ in d0["rows"]] == sorted(p for p, _, _ in d0["rows"]), "the default order is by pid")
s0 = shot("mon-0-start")
def bright(im, box, thr=0xC0): return sum(1 for p in im.crop(box).getdata() if p[0] > thr and p[1] > thr and p[2] > thr)
ok(bright(s0, (MX + 56, MY + 4, MX + 200, MY + 18)) > 20, "the uptime is drawn in the header")
click(100, 100); time.sleep(0.5)                       # the terminal's title bar (left of the monitor window): it takes the focus
wait("term: row 0: caldera$", "the shell prompt in the terminal", 0, 40) or None
q.type("sleep 40"); q.tap("ret"); time.sleep(2.5)
click(MX + 470, MY + 300); time.sleep(0.5)               # an empty part of the monitor window that the terminal (now in front) does not cover: raises and focuses it
n = len(dumps()); q.type("3"); time.sleep(1.0)
d = dumps()[n] if len(dumps()) > n else None
ok(d is not None and d["sort"] == 2 and any(nm.lower() == "sleep.elf" for _, _, nm in d["rows"]), f"a command started in the terminal shows up in the monitor ({[nm for _, _, nm in d['rows']] if d else None})")
names = [nm for _, _, nm in d["rows"]] if d else []
ok(names == sorted(names, key=str.lower), "pressing 3 sorts by name, ignoring case")
n = len(dumps()); q.type("2"); time.sleep(0.8)
ok(len(dumps()) > n and dumps()[n]["sort"] == 1, "pressing 2 sorts by memory")
n = len(dumps()); click(MX + 8, MY + 72); time.sleep(0.6)      # the PID heading
ok(len(dumps()) > n and dumps()[n]["sort"] == 0 and [p for p, _, _ in dumps()[n]["rows"]] == sorted(p for p, _, _ in dumps()[n]["rows"]), "clicking the PID heading sorts by pid")
n = len(dumps()); click(MX + 160, MY + 72); time.sleep(0.6)    # the MEMORY heading
ok(len(dumps()) > n and dumps()[n]["sort"] == 1, "clicking the MEMORY heading sorts by memory")
before = count("mon: selected")
click(MX + 100, MY + 92 + 14 * 1 + 7)
ok(wait("mon: selected", "a click on a row selects it", before, 15), "clicking a row selects that process")
s1 = shot("mon-1-sorted")
ok(bright(s1, (MX + 8, MY + 92, MX + 480, MY + 92 + 14 * 6), 0x90) > 300, "the process table is drawn")
before = count("mon: close requested")
click(118 + 502 - 12, 114 + 6); time.sleep(0.3)
end = time.time() + 15
while time.time() < end and count("mon: close requested") <= before: time.sleep(0.3)
ok(count("mon: close requested") > before, "the close box asks the program, which exits")
print("activity monitor test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
