#!/usr/bin/env python3
"""The desktop terminal in QEMU (see test-term.sh). usage: test-term.py LOG QMP_SOCKET OUTDIR"""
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
def screens():
    """every dump the terminal logged, as {row: text}"""
    out, cur = [], {}
    for l in lines():
        m = re.search(r"term: row (\d+): (.*)$", l)
        if m: cur[int(m.group(1))] = m.group(2); continue
        m = re.search(r"term: cursor (\d+),(\d+)", l)
        if m: out.append((cur, (int(m.group(1)), int(m.group(2))))); cur = {}
    return out
def wait_screen(pred, what, since=0, timeout=40):
    end = time.time() + timeout
    while time.time() < end:
        ss = screens()
        for rows, cur in ss[since:]:
            if pred(rows, cur): ok(True, what); return len(ss)
        time.sleep(0.3)
    ok(False, f"timed out: {what} (last screen: {screens()[-1] if screens() else None})"); return len(screens())
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
def wait_text(t, what, timeout=150):
    end = time.time() + timeout
    while time.time() < end:
        if any(t in l for l in lines()): return True
        time.sleep(0.3)
    ok(False, f"timed out: {what}"); return False
wait_text("compositor: desktop session: system disk mounted", "the desktop session", 150)
wait_text("term: window", "the terminal to open its window", 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.0)
n = wait_screen(lambda r, c: any(t.startswith("caldera$") for t in r.values()), "the shell prompts in the terminal window")
q.type("echo hello world"); q.tap("ret")
n = wait_screen(lambda r, c: "caldera$ echo hello world" in r.values() and "hello world" in r.values() and any(r.get(i) == "hello world" and r.get(i + 1, "").startswith("caldera$") for i in r), "a typed command runs: echo, its output, a fresh prompt", n)
q.type("ls /bin | head -n 3"); q.tap("ret")
n = wait_screen(lambda r, c: any(all(r.get(i + k, "").endswith(".ELF") for k in range(3)) and len({r.get(i), r.get(i + 1), r.get(i + 2)}) == 3 and r.get(i + 3, "").startswith("caldera$") and r.get(i - 1, "").startswith("caldera$ ls /bin | head") for i in r), "a pipeline works through the pty (ls | head: exactly three program names, then the prompt; the order is the directory's, which depends on how the image was built)", n)
q.type("seq 40"); q.tap("ret")
n = wait_screen(lambda r, c: "40" in r.values() and "39" in r.values() and sum(1 for t in r.values() if t.isdigit()) >= 20, "40 lines of output scroll the grid", n)
q.move(300, 200, 800, 600); time.sleep(0.5)
s_live = shot("term-0-live")
q.wheel(True, 4); time.sleep(1.2)
s_back = shot("term-1-scrollback")
def region_diff(a, b, box):
    ca, cb = a.crop(box), b.crop(box); return sum(1 for x, y in zip(ca.getdata(), cb.getdata()) if x != y)
box = (92, 112, 92 + 492, 112 + 252)
ok(region_diff(s_live, s_back, box) > 500, f"the wheel scrolls the history: the window picture changed ({region_diff(s_live, s_back, box)} pixels differ)")
ok(any(abs(p[0] - 0x2C) < 4 and abs(p[1] - 0x24) < 4 and abs(p[2] - 0x20) < 4 for p in s_back.crop((92 + 492 - 70, 112 + 2, 92 + 492 - 4, 112 + 11)).getdata()), "the SCROLLBACK marker is shown while looking at history")
q.wheel(False, 6); time.sleep(1.0)
s_again = shot("term-2-live-again")
ok(region_diff(s_live, s_again, box) < 50, f"wheeling back down returns to the live screen ({region_diff(s_live, s_again, box)} pixels differ from before)")
q.type("sleep 30"); q.tap("ret"); time.sleep(1.5)
n0 = len(screens())
q.tap("c", "ctrl")
wait_screen(lambda r, c: any(t == "caldera$" or t.startswith("caldera$") for t in list(r.values())[-3:]) and any("sleep 30" in t for t in r.values()), "Ctrl-C interrupts a running command and the prompt returns", n0, 30)
s_end = shot("term-3-end")
ok(sum(1 for p in s_end.crop(box).getdata() if p == (0xE9, 0xEC, 0xE8)) > 150 or sum(1 for p in s_end.crop(box).getdata() if p[0] > 0xC0 and p[1] > 0xC0) > 150, "the window picture contains rendered text pixels")
before = sum("term: close requested" in l for l in lines())
w = (90, 90, 494, 276)
q.move(w[0] + w[2] - 12, w[1] + 6, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
end = time.time() + 20
while time.time() < end and sum("term: close requested" in l for l in lines()) <= before: time.sleep(0.3)
ok(sum("term: close requested" in l for l in lines()) > before, "the close box asks the terminal, which ends its shell and exits")
print("terminal test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
