#!/usr/bin/env python3
"""The desktop file manager in QEMU (see test-files.sh). usage: test-files.py LOG QMP_SOCKET OUTDIR"""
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
    ok(False, f"timed out: {what} (wanted {t!r}; last: {[l for l in lines() if 'files:' in l][-4:]})"); return False
def listing():
    """rows of the last directory listing the program logged: [(is_dir, name)]"""
    rows = []
    for l in lines():
        if "files: dir " in l: rows = []
        m = re.search(r"files: row (\d+): ([DF]) (.*)$", l)
        if m: rows.append((m.group(2) == "D", m.group(3)))
    return rows
def step(action, t, what, timeout=30):
    before = count(t); action()
    if wait(t, what, before, timeout): ok(True, what)
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
OX, OY = 91, 111                               # the program's picture on screen (window at 90,90; 1 px border; 20 px title)
def row_xy(r, top=0): return OX + 100, OY + 38 + (r - top) * 14 + 7
def click(x, y): q.move(x, y); time.sleep(0.15); q.button(True); time.sleep(0.06); q.button(False)
def dblclick(x, y): q.move(x, y); time.sleep(0.15); q.button(True); time.sleep(0.04); q.button(False); time.sleep(0.05); q.button(True); time.sleep(0.04); q.button(False)
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("files: window", "the file manager to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.5)
root = listing(); names = [n for _, n in root]
ok(len(root) > 5 and any(n == "PLAY" and d for d, n in root), f"the root listing is shown ({[n for _, n in root][:8]})")
dirs = [n for d, n in root if d]; ok(dirs == sorted(dirs, key=str.lower) and any(not d for d, _ in root) and all(d for d, _ in root[:len(dirs)]), f"folders come first and are in order: {dirs}")
s0 = shot("files-0-root")
di = names.index("PLAY")
step(lambda: click(*row_xy(di)), "files: selected PLAY", "a click selects the PLAY row")
step(lambda: dblclick(*row_xy(di)), "files: dir /PLAY: 31 entries", "a double-click opens the folder (30 files + 1 subfolder)")
play = listing(); ok(play[0] == (True, "KEEP") and play[1][1] == "f00.txt" and len(play) == 31, f"inside: folder first, then the files in order ({play[:3]})")
s1 = shot("files-1-play"); ok(s1.getpixel((OX + 520 - 6, OY + 38 + 10)) != s1.getpixel((OX + 520 - 6, OY + 38 + 200)), "the scrollbar thumb is drawn (the list is longer than the window)")
step(lambda: (q.move(300, 250, 800, 600), time.sleep(0.2), q.wheel(False, 1)), "files: top 3", "the wheel scrolls the list by three rows")
step(lambda: q.wheel(False, 20), "files: top 14", "scrolling stops at the end (31 rows, 17 visible)")
step(lambda: q.wheel(True, 20), "files: top 0", "and back to the top")
step(lambda: q.tap("end"), "files: selected f29.txt", "End selects the last entry (and scrolls it into view)")
step(lambda: q.tap("home"), "files: selected KEEP", "Home selects the first")
q.tap("down"); q.tap("down"); time.sleep(0.5)
q.tap("down"); time.sleep(0.5)
ok(count("files: selected f02.txt") >= 1, "the arrow keys move the selection")
q.tap("f2"); time.sleep(0.4)
for _ in range(8): q.tap("backspace")                  # the prompt starts with the current name
q.type("renamed.txt"); time.sleep(0.6)
s2 = shot("files-2-renaming")
band = s2.crop((OX + 4, OY + 300 - 18, OX + 300, OY + 300 - 4)); ok(sum(1 for p in band.getdata() if p[0] > 0xC0) > 60, "the status line shows the rename prompt with the typed name")
step(lambda: q.tap("ret"), "files: renamed f02.txt -> renamed.txt", "Enter in the rename prompt renames through the rename syscall")
ok(any(n == "renamed.txt" for _, n in listing()) and not any(n == "f02.txt" for _, n in listing()), "the list shows the new name, sorted into place, and the old one is gone")
q.tap("n", "ctrl"); time.sleep(0.4); q.type("sub")
step(lambda: q.tap("ret"), "files: created sub", "Ctrl-N, a name and Enter create a folder")
step(lambda: q.tap("delete"), "files: delete requested", "Delete asks for confirmation first")
step(lambda: q.tap("delete"), "files: deleted sub", "a second Delete removes the (empty) folder")
step(lambda: q.tap("backspace"), "files: dir /: ", "Backspace goes up to the root")
ri = [n for _, n in listing()].index("PLAY")
click(*row_xy(ri)); time.sleep(0.4)
step(lambda: (q.tap("delete"), time.sleep(0.4), q.tap("delete")), "files: delete failed", "deleting a folder with files in it is refused")
s3 = shot("files-3-end")
before = count("files: close requested")
q.move(90 + 522 - 12, 96, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
end = time.time() + 15
while time.time() < end and count("files: close requested") <= before: time.sleep(0.3)
ok(count("files: close requested") > before, "the close box asks the program, which exits")
print("file manager test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
