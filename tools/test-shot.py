#!/usr/bin/env python3
"""Screenshot test driver (see test-shot.sh). modes: LOG QMP OUTDIR WORK | compare OUTDIR"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image
if sys.argv[1] == "compare":
    out = sys.argv[2]; png = os.path.join(out, "SNAP.PNG"); ref = os.path.join(out, "reference.png")
    if not os.path.exists(png) or os.path.getsize(png) < 100: print("FAIL: /SNAP.PNG was not found on the disk image"); sys.exit(1)
    a = Image.open(png).convert("RGB"); b = Image.open(ref).convert("RGB")
    ok = a.size == b.size; print(("ok:   " if ok else "FAIL: ") + f"the guest's PNG is {a.size[0]}x{a.size[1]} like the display ({b.size[0]}x{b.size[1]})")
    if not ok: sys.exit(1)
    W, H = a.size; pa, pb = a.load(), b.load(); diff = 0; masked = 0
    for y in range(H):
        for x in range(W):
            if y < 30 or (300 - 10 <= x < 300 + 20 and 200 - 5 <= y < 200 + 30): masked += 1; continue    # the top bar's clock and the pointer are not part of what is compared
            if pa[x, y] != pb[x, y]: diff += 1
    good = diff == 0
    print(("ok:   " if good else "FAIL: ") + f"every pixel of the guest's screenshot equals QEMU's own screendump ({W * H - masked} pixels compared, {diff} differ; the pointer and the clock strip are masked)")
    distinct = len(set(a.getdata())) if hasattr(a, "getdata") else 0
    print(("ok:   " if distinct > 500 else "FAIL: ") + f"the screenshot is a real desktop, not a blank frame ({distinct} distinct colours)")
    sys.exit(0 if good and distinct > 500 else 1)
import qemu_input
LOG, SOCK, OUT, WORK = sys.argv[1:5]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def lines():
    try: return open(LOG, errors="replace").read().replace("\r", "").split("\n")
    except OSError: return []
def wait(t, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if any(t in l for l in lines()): return True
        time.sleep(0.2)
    return False
ok(wait("compositor: desktop session: system disk mounted", 150), "the desktop session started")
ok(wait("started /BIN/SHOT.ELF", 30), "the screenshot tool was started with only the screen right")
q = qemu_input.Qemu(SOCK); time.sleep(0.5); q.move(300, 200, 800, 600)
ok(wait("shot: wrote /SNAP.PNG (800x600,", 90), "the tool reports the screenshot: " + ([l for l in lines() if "shot: wrote" in l] or ["(nothing)"])[-1].split("shot:")[-1].strip())
p = os.path.join(OUT, "reference.ppm"); q.screendump(p)
for _ in range(50):
    if os.path.exists(p) and os.path.getsize(p) > 1000: break
    time.sleep(0.1)
time.sleep(0.3); Image.open(p).convert("RGB").save(os.path.join(OUT, "reference.png")); os.remove(p)
ok(not any("shot: this program may not" in l for l in lines()), "no permission error")
sys.exit(1 if bad else 0)
