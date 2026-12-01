#!/usr/bin/env python3
"""A user-space desktop program in QEMU: /BIN/GDEMO.ELF (started by the desktop session when /ETC/GUI.ON exists) opens a window through the window syscall; injected tablet
and keyboard events reach it through the compositor, and it answers on the console. usage: test-gui.py LOG QMP_SOCKET OUTDIR"""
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
    ok(False, f"timed out: {what} (wanted {text!r}; last gdemo/compositor lines: {[l for l in lines() if 'gdemo' in l or 'compositor' in l][-4:]})"); return False
def step(action, text, what):
    before = count(text); t0 = time.time(); action(); t1 = time.time()
    if wait(text, what, before, 60): ok(True, what + f" ({time.time() - t1:.1f}s to answer)")
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
def click(x, y): q.move(x, y); time.sleep(.2); q.button(True); time.sleep(.2); q.button(False)

wait("compositor: desktop session: system disk mounted", "the desktop session to mount the system disk", 0, 150)
wait("gdemo: window", "gdemo to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); os.makedirs(OUT, exist_ok=True); time.sleep(1.5)
ok(any("compositor: window opened: GDEMO" in l for l in lines()), "the compositor shows the program's window")
s0 = shot("gui-0-opened")
# window: wm position 90,90, picture 320x200 at (91,111); the button is at (20,52)-(150,84) inside the picture
bx, by = 91 + 85, 111 + 68
px = s0.getpixel((111, 179)); ok(all(abs(u - v) < 24 for u, v in zip(px, (0xFF, 0xB1, 0x4A))), f"the program's own drawing is on screen (the focused toolkit button's magma outline at its left edge: {px})")
step(lambda: click(bx, by), "gdemo: button clicked 1", "a click on the program's button reaches the program (pointer events in window coordinates)")
step(lambda: click(bx, by), "gdemo: button clicked 2", "and again")
step(lambda: click(91 + 27, 111 + 101), "gdemo: checkbox on", "a click on the toolkit check box toggles it")
step(lambda: click(91 + 27, 111 + 101), "gdemo: checkbox off", "and again")
step(lambda: click(91 + 160, 111 + 124), "gdemo: slider 50", "pressing the middle of the slider sets it to 50 (the pointer position in window coordinates)")
step(lambda: q.drag(91 + 160, 111 + 124, 91 + 300, 111 + 124), "gdemo: slider 100", "dragging the slider to its end clamps at 100")
click(91 + 30, 111 + 173)
step(lambda: (q.type("hello"), q.tap("ret")), "gdemo: text 'hello'", "typed keys reach the focused program and it echoes them")
step(lambda: (q.type("abx"), q.tap("backspace"), q.type("c"), q.tap("ret")), "gdemo: text 'abc'", "backspace works in the program")
before = len([l for l in lines() if "compositor:" in l and "moved GDEMO" in l])
step(lambda: q.drag(200, 100, 300, 160), "compositor: moved GDEMO 190,150", "the window can be moved like any other (title bar drag by +100,+60)")
s1 = shot("gui-1-moved")
step(lambda: q.drag(190 + 322 - 6, 150 + 222 - 6, 190 + 322 - 6 + 40, 150 + 222 - 6 + 30), "gdemo: resized 360x230", "dragging the window corner by (+40,+30) tells the program its new size (it asks the kernel for a bigger picture and redraws)")
step(lambda: click(bx + 100, by + 60), "gdemo: button clicked 3", "after the move the click lands on the button at its new place")
click(176 + 100, 111 + 60 + 150 - 111 + 0)   # (no-op position inside the window, keeps focus)
w = (190, 150, 362, 252)
step(lambda: click(w[0] + w[2] - 12, w[1] + 6), "gdemo: close requested, exiting", "the close box asks the program to close, and it exits")
ok(any("compositor: close requested GDEMO" in l for l in lines()), "the compositor logged the close request")
s2 = shot("gui-2-closed")
print("user-space window test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
