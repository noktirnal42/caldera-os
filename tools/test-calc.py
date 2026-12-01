#!/usr/bin/env python3
"""Calculator test driver (see test-calc.sh). usage: test-calc.py LOG QMP_SOCKET OUTDIR"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input, gen_calc_vectors as ref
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
    ok(False, f"timed out: {what} (wanted {t!r}; last: {[l for l in lines() if 'calc:' in l][-3:]})"); return False
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
OX, OY = 91, 111
def btn(r, c): return OX + 8 + c * 62 + 28, OY + 96 + r * 46 + 20
GRID = [["C", "(", ")", "/"], ["7", "8", "9", "*"], ["4", "5", "6", "-"], ["1", "2", "3", "+"], ["0", ".", "<", "="]]
POS = {GRID[r][c]: (r, c) for r in range(5) for c in range(4)}
def click_key(k):
    x, y = btn(*POS[k]); q.move(x, y); time.sleep(0.12); q.button(True); time.sleep(0.05); q.button(False); time.sleep(0.08)
def expect(expr, via):
    code, v = ref.evaluate(expr)
    want = f"calc: {expr} = {ref.fmt(v)}" if code == 0 else f"calc: {expr} -> " + {1: "SYNTAX ERROR", 2: "DIVIDE BY ZERO", 3: "NUMBER TOO LARGE", 4: "NOTHING TO CALCULATE"}[code]
    n = count(want); via(expr); return wait(want, f"{via.__name__}: {expr} -> {want[6:]}", n)
def by_buttons(expr):
    for ch in expr: click_key(ch)
    click_key("=")
def by_keys(expr):
    q.type(expr); q.tap("ret")
wait("compositor: desktop session: system disk mounted", "the desktop session", 0, 150)
wait("calc: window", "the calculator to open its window", 0, 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.5)
s0 = shot("calc-0-start")
ok(expect("12+3", by_buttons), "clicking buttons evaluates 12+3")
click_key("C")
ok(expect("7*8-6", by_buttons), "precedence through the buttons")
click_key("C")
ok(expect("2*(3+4)", by_keys), "typed keys with parentheses")
for expr in ["10/4", "1/3", "0.1+0.2", "5/0", "-3*-3", "(1+2", "9223372036854*1000", "2.5*4"]:
    ok(expect(expr, by_keys), f"typed {expr}")
    q.tap("esc"); time.sleep(0.1)
# a result is continued by an operator, and replaced by a digit
n = count("calc: 15*2 = 30")
for ch in "3*5": q.type(ch)
q.tap("ret"); wait("calc: 3*5 = 15", "3*5", 0, 20)
q.type("*"); q.type("2"); q.tap("ret"); ok(wait("calc: 15*2 = 30", "an operator continues from the result (15*2)", n, 20), "the result is continued")
q.type("7"); q.tap("ret"); ok(wait("calc: 7 = 7", "a digit starts a new expression", 0, 20), "a digit after a result starts over")
for ch in "123": q.type(ch)
q.tap("backspace"); q.type("9"); q.tap("ret"); ok(wait("calc: 129 = 129", "Backspace edits", 0, 20), "Backspace deletes the last character")
time.sleep(0.5); s1 = shot("calc-1-result")
def bright(im, box, thr=0xC0): return sum(1 for p in im.crop(box).getdata() if p[0] > thr and p[1] > thr and p[2] > thr)
ok(bright(s1, (OX + 100, OY + 40, OX + 240, OY + 70)) > 40, "the big result line is drawn")
ok(bright(s1, (OX + 8, OY + 96, OX + 240, OY + 96 + 5 * 46)) > 300, "the button grid is drawn")
before = count("calc: close requested")
q.move(90 + 254 - 12, 96, 800, 600); time.sleep(0.3); q.button(True); time.sleep(0.2); q.button(False)
end = time.time() + 15
while time.time() < end and count("calc: close requested") <= before: time.sleep(0.3)
ok(count("calc: close requested") > before, "the close box asks the program, which exits")
print("calculator test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
