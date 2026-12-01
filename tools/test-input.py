#!/usr/bin/env python3
"""End-to-end check of the live desktop in QEMU: real keyboard, tablet and mouse events are injected through QMP and the result is verified two ways,
from the guest's serial log (what the compositor says it did) and from screendumps of the framebuffer. usage: test-input.py LOG QMP_SOCKET OUTDIR"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
from PIL import Image

LOG, SOCK, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []
def ok(cond, msg):
    print(("ok:   " if cond else "FAIL: ") + msg)
    if not cond: failures.append(msg)
def notes():
    try: lines = open(LOG, errors="replace").read().replace("\r", "").split("\n")
    except OSError: return []
    return [l.split("compositor: ", 1)[1] for l in lines if "CALDERA ARM64: compositor: " in l]
def wait_for(pred, what, timeout=25):
    end = time.time() + timeout
    while time.time() < end:
        for n in notes():
            if pred(n): return n
        time.sleep(0.1)
    ok(False, f"timed out waiting for: {what} (last notes: {notes()[-4:]})"); return None
def expect(action, text, what, timeout=25):
    """run `action`, then require a NEW compositor note equal to `text`"""
    before = len(notes()); action()
    end = time.time() + timeout
    while time.time() < end:
        new = notes()[before:]
        if text in new: ok(True, what); return True
        time.sleep(0.1)
    ok(False, f"{what}: wanted {text!r}, got {notes()[before:]}"); return False
def shot(name):
    path = os.path.join(OUT, name + ".ppm"); q.screendump(path)
    for _ in range(50):
        if os.path.exists(path) and os.path.getsize(path) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(path).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(path); return im
def similar(a, b, box, tol=14):
    """fraction of pixels in `box` (of image a) whose counterpart in b differs by at most tol per channel"""
    x0, y0, x1, y1 = box; good = total = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            pa, pb = a.getpixel((x, y)), b.getpixel((x, y)); total += 1
            good += all(abs(u - v) <= tol for u, v in zip(pa, pb))
    return good / total
def near(p, rgb, tol=10): return all(abs(u - v) <= tol for u, v in zip(p, rgb))

wait_for(lambda n: n.startswith("running at 800x600, input devices: 3"), "the compositor to start with a keyboard, a tablet and a mouse", 120)
q = qemu_input.Qemu(SOCK)
os.makedirs(OUT, exist_ok=True)
time.sleep(1.5)
shot0 = shot("input-0-start")
ok(near(shot0.getpixel((2, 2)), (0x10, 0x12, 0x14), 0x30) or shot0.getpixel((2, 2))[0] < 0x40, "the first frame shows the desktop (dark top bar)")

# NOTE: QMP injects the release (mouse device) and the next move (tablet device) at the same instant; with no per-event time stamps the guest cannot tell which came first and reads the tablet first, so each
# click below is followed by a settle time (see CHANGELOG: tried a per-tick input task and a timestamped queue; the order of two events that arrive within one tick on two devices is not recoverable).
# -- pointer: focus, move, resize, close, dock. The layout (800x600): VAULT 24,62 320x264; FIELD 360,62 248x264; CLIMATE 624,62 152x264; title bars 20 px tall.
expect(lambda: (q.move(60, 72), time.sleep(.2), q.button(True), time.sleep(.2), q.button(False), time.sleep(.6)), "focus VAULT", "a click on VAULT's title bar focuses it (tablet)")
expect(lambda: q.drag(100, 72, 200, 180), "moved VAULT 124,170", "dragging VAULT's title bar by (+100,+108) with the tablet moves the window exactly there")
def rel_drag():                                                    # grab with the tablet, then move with the RELATIVE mouse
    q.move(140, 180); time.sleep(.2); q.button(True); time.sleep(.2)
    for _ in range(4): q.rel(10, 5); time.sleep(.1)
    q.button(False)
expect(rel_drag, "moved VAULT 164,190", "dragging by (+40,+20) with the relative mouse moves it exactly that far")
expect(lambda: q.drag(602, 320, 652, 350), "resized FIELD 298,294", "dragging FIELD's corner by (+50,+30) resizes it")
expect(lambda: (q.move(763, 72), time.sleep(.2), q.button(True), time.sleep(.2), q.button(False)), "closed CLIMATE", "the close box closes CLIMATE")
expect(lambda: (q.move(504, 570), time.sleep(.2), q.button(True), time.sleep(.2), q.button(False)), "opened CLIMATE", "the sixth dock tile opens CLIMATE again")
expect(lambda: (q.move(374, 570), time.sleep(.2), q.button(True), time.sleep(.2), q.button(False)), "focus FIELD", "the second dock tile focuses FIELD")
expect(lambda: (q.move(160, 100), time.sleep(.2), q.button(True), time.sleep(.2), q.button(False)), "focus desktop", "a click on the empty desktop clears focus")
expect(lambda: (q.move(450, 260), time.sleep(.2), q.button(True), time.sleep(.2), q.button(False)), "focus FIELD", "a click inside FIELD focuses it")
shot_moved = shot("input-1-windows")

# -- the pixels agree with the log: VAULT's title bar is now at (164,190), where it was at (24,62)
ok(similar(shot_moved, shot0, (30, 100, 90, 140)) < 0.6, "the area VAULT left no longer looks like VAULT")
def crop_diff(im_a, ax, ay, im_b, bx, by, w, h, tol=40):
    good = 0
    for yy in range(h):
        for xx in range(w): good += all(abs(u - v) <= tol for u, v in zip(im_a.getpixel((ax + xx, ay + yy)), im_b.getpixel((bx + xx, by + yy))))
    return good / (w * h)
ok(crop_diff(shot_moved, 164 + 4, 190 + 3, shot0, 24 + 4, 62 + 3, 90, 14) > 0.9, "VAULT's title bar (icon and text) is drawn at its new place exactly as at the old one")

# -- keyboard: every printable ASCII character through QEMU's own key mapping (an independent oracle for ours)
ascii_all = "".join(chr(c) for c in range(32, 127))
chunks = [ascii_all[i:i + 24] for i in range(0, len(ascii_all), 24)]
for chunk in chunks:
    expect(lambda c=chunk: (q.type(c), q.tap("ret")), "line: " + chunk, f"typed {chunk!r} arrives intact")
expect(lambda: (q.type("abcx"), q.tap("backspace"), q.type("d"), q.tap("ret")), "line: abcd", "backspace removes the last character")
expect(lambda: (q.tap("caps_lock"), q.type("hello"), q.tap("caps_lock"), q.type("world"), q.tap("ret")), "line: helloworld".replace("hello", "hello".upper()), "caps lock shifts letters")
expect(lambda: (q.tap("a", "ctrl"), q.tap("b", "alt"), q.type("z"), q.tap("ret")), "line: z", "Ctrl and Alt combinations are not typed as text")
shot_typed = shot("input-2-typed")
changed = (1 - similar(shot_typed, shot_moved, (370, 175, 640, 330))) * 270 * 155
ok(changed > 300, f"the typed text is visible in FIELD ({changed:.0f} pixels changed)")
expect(lambda: (q.key("alt", True), q.key("tab", True), q.key("tab", False), q.key("alt", False)), "focus VAULT", "Alt-Tab brings the bottom window (VAULT) to the front")
time.sleep(1)
q.move(700, 500); time.sleep(1)
shot_end = shot("input-3-end")
px = shot_end.getpixel((700 + 3, 500 + 8))
ok(near(px, (0xE9, 0xEC, 0xE8), 14), f"the mouse cursor is drawn at the pointer (fill pixel {px})")
ok(near(shot_end.getpixel((700, 500)), (0x10, 0x12, 0x14), 14), "and has its dark outline")
final = notes()
ok(not any("failed" in n or "could not" in n for n in final), "the compositor reported no errors")
print("live desktop input test " + ("FAILED" if failures else "passed"))
sys.exit(1 if failures else 0)
