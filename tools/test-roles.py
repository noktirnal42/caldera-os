#!/usr/bin/env python3
"""Window roles in QEMU (see test-roles.sh). usage: test-roles.py LOG QMP_SOCKET OUTDIR"""
import os, sys, time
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
def count(text): return sum(text in l for l in lines())
def wait(text, what, before=0, timeout=40):
    end = time.time() + timeout
    while time.time() < end:
        if count(text) > before: return True
        time.sleep(0.2)
    ok(False, f"timed out: {what} (wanted {text!r}; last: {[l for l in lines() if 'gbar' in l or 'compositor' in l][-4:]})"); return False
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
def near(px, want, tol=12): return all(abs(a - b) <= tol for a, b in zip(px, want))
def click(x, y): q.move(x, y); time.sleep(.2); q.button(True); time.sleep(.2); q.button(False)
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("gbar: role bar -> 0", "gbar to take the bar role", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.5)
s0 = shot("roles-0-bar"); W, H = s0.size
ok(near(s0.getpixel((5, 5)), (0x10, 0x23, 0x1C)) and near(s0.getpixel((W - 5, 8)), (0x10, 0x23, 0x1C)), f"the program's bar is drawn across the top instead of the built-in bar ({W}x{H}; pixels {s0.getpixel((5, 5))} {s0.getpixel((W - 5, 8))})")
ok(near(s0.getpixel((300, 26)), (0xFF, 0x6A, 0x2B), 90) or s0.getpixel((300, 26)) != s0.getpixel((300, 10)), f"its ember underline is there ({s0.getpixel((300, 26))})")
ok(any("gbar: role bar -> 0" in l and str(W) in l for l in lines()), "it sized itself to the screen from sysinfo")
dock_y = H - 40
ok(any(s0.getpixel((x, dock_y)) != s0.getpixel((x, dock_y - 120)) for x in range(W // 3, 2 * W // 3, 7)), "the built-in dock is still drawn (nobody took the dock role)")
before = count("gbar: popup -> 0")
click(20, 14); wait("gbar: popup -> 0", "the popup to open", before, 30)
time.sleep(1.0); s1 = shot("roles-1-popup")
ok(near(s1.getpixel((20, 50)), (0x2B, 0x21, 0x18)), f"the popup is drawn at the place it asked for, without a frame ({s1.getpixel((20, 50))})")
before = count("gbar: popup dismissed")
click(W // 2, H // 2 - 40)
wait("gbar: popup dismissed", "a click elsewhere to dismiss the popup", before, 30)
time.sleep(1.0); s2 = shot("roles-2-dismissed")
ok(not near(s2.getpixel((20, 50)), (0x2B, 0x21, 0x18), 6), "the popup is gone from the screen")
ok(near(s2.getpixel((5, 5)), (0x10, 0x23, 0x1C)), "the bar is still the program's")
print("window role test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
