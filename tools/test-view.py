#!/usr/bin/env python3
"""Image viewer test driver (see test-view.sh). modes: make OUTDIR | run LOG QMP OUTDIR"""
import os, sys, time, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image, ImageDraw
BG = (0x0E, 0x10, 0x12)
def card(w, h):
    im = Image.new("RGB", (w, h)); px = im.load()
    for y in range(h):
        for x in range(w): px[x, y] = (x * 255 // max(1, w - 1), y * 255 // max(1, h - 1), (x * y) % 256)
    dr = ImageDraw.Draw(im); dr.rectangle([w // 8, h // 8, w // 2, h // 2], fill=(255, 128, 0), outline=(255, 255, 255)); dr.ellipse([w // 2, h // 3, w - 10, h - 10], fill=(20, 200, 90)); dr.line([0, 0, w, h], fill=(0, 0, 0), width=3)
    return im
if sys.argv[1] == "make":
    out = sys.argv[2]
    card(300, 200).save(f"{out}/A.PNG")
    rg = Image.new("RGBA", (200, 160)); p = rg.load()
    for y in range(160):
        for x in range(200): p[x, y] = (255 - x, (y * 3) % 256, x + y if x + y < 256 else 255, (x * 255) // 199)
    rg.save(f"{out}/B.PNG")
    pal = card(120, 90).quantize(16); pal.save(f"{out}/C.PNG", bits=4, optimize=True)
    big = card(1600, 1100); big.save(f"{out}/D.PNG", optimize=True)
    data = open(f"{out}/D.PNG", "rb").read(); open(f"{out}/E.PNG", "wb").write(data[:len(data) // 2])
    sys.exit(0)
import qemu_input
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
    ok(False, f"timed out: {what} (wanted {t!r}; last: {[l for l in lines() if 'view:' in l][-3:]})"); return False
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
def expected(name, scale):
    im = Image.open(f"{OUT}/{name}.PNG").convert("RGBA"); w, h = im.size; px = im.load(); ow, oh = w // scale, h // scale; out = Image.new("RGB", (ow, oh)); op = out.load()
    for by in range(oh):
        for bx in range(ow):
            sr = sg = sb = 0
            for dy in range(scale):
                for dx in range(scale):
                    r, g, b, a = px[bx * scale + dx, by * scale + dy]
                    if a != 255: r, g, b = ((c * a + bgc * (255 - a)) // 255 for c, bgc in zip((r, g, b), BG))
                    sr += r; sg += g; sb += b
            d = scale * scale; op[bx, by] = (sr // d, sg // d, sb // d)
    return out
OX, OY = 91, 111
def compare(label, name, scale, shotname):
    exp = expected(name, scale); w, h = exp.size; time.sleep(1.2); s = shot(shotname)
    got = s.crop((OX, OY, OX + w, OY + h)); diff = sum(1 for a, b in zip(got.getdata(), exp.getdata()) if a != b)
    ok(diff == 0, f"{label}: the window shows exactly what an independent decode gives ({w}x{h} pixels, {diff} differ)")
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("view: window", "the viewer to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.0); q.move(780, 580, 800, 600)
ok(wait("view: opened A.PNG (300x200, scale 1)", "A.PNG opened", 0, 5), "A.PNG (RGB) opened at full size")
ok(count("5 images in the folder") >= 1, "the viewer found the 5 images in the folder")
compare("RGB image", "A", 1, "view-0-rgb")
n = count("view: opened"); q.tap("right"); wait("view: opened B.PNG (200x160, scale 1)", "B.PNG", 0, 30); compare("RGBA image blended over the dark background", "B", 1, "view-1-rgba")
q.tap("right"); wait("view: opened C.PNG (120x90, scale 1)", "C.PNG", 0, 30); compare("4-bit palette image", "C", 1, "view-2-palette")
q.tap("right"); wait("view: opened D.PNG (1600x1100, scale 3)", "D.PNG", 0, 90); compare("1600x1100 image shrunk by 3 (box average)", "D", 3, "view-3-large")
q.tap("right"); ok(wait("view: error E.PNG: FILE TRUNCATED", "the truncated file", 0, 90), "a truncated PNG is reported as such instead of crashing")
time.sleep(1.0); s4 = shot("view-4-error")
ok(sum(1 for p in s4.crop((OX, OY, OX + 320, OY + 90)).getdata() if p[0] > 0xE0 and p[1] < 0x90 and p[2] < 0x70) > 20, "the error is shown in the window")
q.tap("right"); ok(wait("view: opened A.PNG (300x200, scale 1)", "wraps to A.PNG", n, 30) or count("view: opened A.PNG") >= 2, "the right arrow wraps around to the first image")
time.sleep(1.0); compare("RGB image again after the error window", "A", 1, "view-5-again")
q.tap("left"); wait("view: error E.PNG", "left goes back to E", 0, 30)
before = count("view: close requested")
q.move(90 + 322 - 12, 96, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
end = time.time() + 20
while time.time() < end and count("view: close requested") <= before: time.sleep(0.3)
ok(count("view: close requested") > before or count("view: window closed") > 0, "the close box closes the viewer")
print("image viewer test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
