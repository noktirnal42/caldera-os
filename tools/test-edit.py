#!/usr/bin/env python3
"""Text editor test driver (see test-edit.sh). modes: initial OUTFILE | run LOG QMP OUTDIR INITIALFILE | verify SAVED EXPECTED"""
import os, sys, time, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_edit_vectors as ref
def initial_text():
    lines = ["line %02d: the quick brown fox jumps over the lazy dog" % i for i in range(1, 41)]
    lines[4] = "line 05:\tindented with a tab"
    return ("\n".join(lines) + "\n").encode()
if sys.argv[1] == "initial": open(sys.argv[2], "wb").write(initial_text()); sys.exit(0)
if sys.argv[1] == "verify":
    got = open(sys.argv[2], "rb").read(); want = open(sys.argv[3], "rb").read()
    print(("ok:   " if got == want else "FAIL: ") + f"the saved file on the disk equals the reference model's result ({len(got)} bytes, expected {len(want)})")
    if got != want:
        import difflib; print("\n".join(list(difflib.unified_diff(want.decode("latin1").split("\n"), got.decode("latin1").split("\n"), "expected", "saved", lineterm=""))[:12]))
    sys.exit(0 if got == want else 1)
import qemu_input
from PIL import Image
LOG, SOCK, OUT = sys.argv[2], sys.argv[3], sys.argv[4]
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
    ok(False, f"timed out: {what} (wanted {t!r}; last: {[l for l in lines() if 'edit:' in l][-3:]})"); return False
def last_cursor():
    m = None
    for l in lines():
        x = re.search(r"edit: cursor (\d+),(\d+) top (\d+) left (\d+) len (\d+) dirty (\d)", l)
        if x: m = tuple(int(v) for v in x.groups())
    return m
def settle(what, before):
    wait("edit: cursor", what, before, 20); time.sleep(0.2); return last_cursor()
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("edit: window", "the editor to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.5)
data = initial_text()
ok(any("edit: opened /NOTES.TXT (existing, %d bytes, 41 lines)" % len(data) in l for l in lines()), "the editor opened /NOTES.TXT from the disk")
E = ref.Ed(data, 65536)                                        # the reference model follows every keystroke
ok(E.tabs == 1, "(the reference expands the tab on load, as the editor reports)")
def typed(text):
    for ch in text:
        if ch == "\n": q.tap("ret")
        else: q.type(ch)
        E.insert(ord(ch))
def do(label, fn, model=None):
    n = count("edit: cursor"); fn()
    if model: model()
    c = settle(label, n); return c
def expect(c, label):
    ok(c is not None and (c[0], c[1]) == (E.l, E.c), f"{label}: cursor at line {E.l + 1}, column {E.c + 1} (editor says {None if c is None else (c[0] + 1, c[1] + 1)})")
n0 = count("edit: cursor")
c = do("ctrl-end", lambda: q.tap("end", "ctrl"), E.tend); expect(c, "Ctrl-End goes to the end of the text")
c = do("type", lambda: typed("END ADDED\nsecond"), None); expect(c, "typing and Enter at the end")
c = do("ctrl-home", lambda: q.tap("home", "ctrl"), E.tstart); expect(c, "Ctrl-Home goes to the start")
c = do("type top", lambda: typed("TOP:"), None); expect(c, "typing at the start")
def down2_end_bs(): q.tap("down"); q.tap("down"); q.tap("end"); [q.tap("backspace") for _ in range(3)]; q.type("!")
def model_down2():
    E.page(1); E.page(1); E.end(); [E.backspace() for _ in range(3)]; E.insert(ord("!"))
c = do("down", down2_end_bs, model_down2); expect(c, "Down, Down, End, three Backspaces and a character")
s0 = shot("edit-0-top")
c = do("pgdn", lambda: q.tap("pgdn"), lambda: E.page(24)); expect(c, "Page Down moves a screenful and keeps the column")
c = do("type at", lambda: typed("@"), None); expect(c, "typing after the page jump")
top, left = c[2], c[3]
tline, tcol = top + 3, 7
x = 91 + 40 + tcol * 6 - 1; y = 111 + 24 + 1 + 3 * 10 + 5
n = count("edit: cursor"); q.move(x, y, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.1); q.button(False)
E.click(tline, tcol); c = settle("click", n); expect(c, "a mouse click puts the cursor on the clicked character")
c = do("type hash", lambda: typed("#"), None); expect(c, "typing at the clicked place")
n = count("edit: cursor"); q.move(300, 250, 800, 600); time.sleep(0.2); q.wheel(True, 3); c = settle("wheel", n)
ok(c is not None and c[2] == max(0, top - 9), f"the wheel scrolls the view by three lines per notch and leaves the cursor alone (top {top} -> {None if c is None else c[2]})")
s1 = shot("edit-1-scrolled")
n = count("edit: saved")
q.tap("s", "ctrl"); wait("edit: saved /NOTES.TXT", "Ctrl-S to save", n, 20)
expected = E.text().encode("latin1"); open(os.path.join(OUT, "expected.txt"), "wb").write(expected)
ok(any(f"edit: saved /NOTES.TXT, {len(expected)} bytes" in l for l in lines()), f"the editor saved {len(expected)} bytes, the size the reference model predicts")
c = do("after save", lambda: q.tap("end"), E.end)
ok(c is not None and c[5] == 0, "the file is no longer marked modified after saving")
s2 = shot("edit-2-saved")
q.type("z"); E.insert(ord("z")); time.sleep(0.6)
n = count("edit: close requested with unsaved changes")
q.move(90 + 482 - 12, 96, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
wait("edit: close requested with unsaved changes", "the close box warns about unsaved changes instead of quitting", n, 15)
time.sleep(0.8); ok(count("edit: window closed") == 0 and count("edit: close requested\n") == 0, "the program is still running after the first close request")
q.move(90 + 482 - 12, 96, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
end = time.time() + 15
while time.time() < end and not (count("edit: window closed") or any(l.endswith("edit: close requested") for l in lines())): time.sleep(0.3)
ok(bool(count("edit: window closed") or any(l.endswith("edit: close requested") for l in lines())), "a second close click closes it, discarding the unsaved 'z' (the disk keeps the saved text)")
E.backspace()                                                    # the 'z' was never saved
open(os.path.join(OUT, "expected.txt"), "wb").write(expected)
print("text editor test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
