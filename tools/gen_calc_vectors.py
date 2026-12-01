#!/usr/bin/env python3
"""Independent reference for the calculator model (user/cmodel.c): Python's unbounded integers evaluate the same grammar and rounding rule (every * and / truncates toward zero at 6 decimals), so any
disagreement in the C code's hand-written 128-bit arithmetic, range checks, parsing or formatting shows up. usage: gen_calc_vectors.py OUT [cases] [seed]
Line format: "EXPR<TAB>CODE<TAB>VALUE<TAB>TEXT" where CODE is 0 ok, 1 syntax, 2 divide by zero, 3 range, 4 empty; VALUE is the scaled integer and TEXT its formatted form (ok only)."""
import random, sys
SCALE = 10**6; LIM = 2**63 - 1
class E(Exception):
    def __init__(self, code): self.code = code
def fmt(v):
    sign = "-" if v < 0 else ""; a = abs(v); w, f = divmod(a, SCALE)
    return sign + str(w) + (("." + ("%06d" % f).rstrip("0")) if f else "")
def evaluate(s):
    pos = [0]
    def peek():
        while pos[0] < len(s) and s[pos[0]] == " ": pos[0] += 1
        return s[pos[0]] if pos[0] < len(s) else ""
    def number():
        st = pos[0]; dot = False
        while pos[0] < len(s):
            c = s[pos[0]]
            if c.isdigit() and c in "0123456789": pos[0] += 1
            elif c == "." and not dot: dot = True; pos[0] += 1
            else: break
        tok = s[st:pos[0]]
        if not any(ch in "0123456789" for ch in tok): raise E(1)
        w, _, f = tok.partition(".")
        if len(f) > 6: raise E(1)
        v = int(w or "0") * SCALE + int((f + "000000")[:6])
        if v > LIM: raise E(3)
        return v
    def primary():
        if peek() == "(":
            pos[0] += 1; v = expr()
            if peek() != ")": raise E(1)
            pos[0] += 1; return v
        return number()
    def unary():
        c = peek()
        if c == "-": pos[0] += 1; return -unary()
        if c == "+": pos[0] += 1; return unary()
        return primary()
    def chk(v):
        if abs(v) > LIM: raise E(3)
        return v
    def term():
        v = unary()
        while True:
            op = peek()
            if op not in ("*", "/"): return v
            pos[0] += 1; r = unary()
            sg = -1 if (v < 0) != (r < 0) else 1
            if op == "*": v = chk(sg * (abs(v) * abs(r) // SCALE))
            else:
                if r == 0: raise E(2)
                v = chk(sg * (abs(v) * SCALE // abs(r)))
    def expr():
        v = term()
        while True:
            op = peek()
            if op not in ("+", "-"): return v
            pos[0] += 1; r = term(); v = chk(v + r if op == "+" else v - r)
    try:
        if peek() == "": return 4, 0
        v = expr()
        if peek() != "": raise E(1)
        return 0, v
    except E as e: return e.code, 0
def gen(rnd, depth=0):
    r = rnd.random()
    if depth > 3 or r < 0.35:
        k = rnd.random()
        if k < 0.5: return str(rnd.randrange(0, 1000))
        if k < 0.8: return "%d.%0*d" % (rnd.randrange(0, 100000), rnd.randrange(1, 7), 0) if False else str(rnd.randrange(0, 100)) + "." + str(rnd.randrange(0, 10**rnd.randrange(1, 7))).zfill(rnd.randrange(1, 7))[:6]
        if k < 0.9: return str(rnd.randrange(10**rnd.randrange(1, 15)))
        return rnd.choice(["0", "0.000001", "9223372.036854", "9223372036854.775807", "9223372036854.775808", "1", "2", "3"])
    if r < 0.5: return "(" + gen(rnd, depth + 1) + ")"
    if r < 0.58: return "-" + gen(rnd, depth + 1)
    return gen(rnd, depth + 1) + rnd.choice([" ", ""]) + rnd.choice("+-*/") + rnd.choice([" ", ""]) + gen(rnd, depth + 1)
def corrupt(rnd, s):
    k = rnd.randrange(6)
    if not s: return rnd.choice(["", " ", "+", ")", "."])
    i = rnd.randrange(len(s))
    if k == 0: return s[:i] + s[i + 1:]
    if k == 1: return s[:i] + rnd.choice("()+-*/.. x") + s[i:]
    if k == 2: return s + rnd.choice(["(", ")", "+", ".", "*", "1.1234567", "/0", " 5"])
    if k == 3: return s[:i] + "/0" + s[i:]
    if k == 4: return s[:i] + "99999999999999999999" + s[i:]
    return s[:i] + s[i:i + 1].replace("(", ")")
def main():
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 3000; rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
    fixed = ["", " ", "1", "-1", "1+1", "2*3+4", "2+3*4", "(2+3)*4", "10/4", "10/3", "-10/3", "1/3*3", "0.1+0.2", "1/0", "0/0", "(", ")", "()", "1+", "*2", "--1", "-(-1)", "+-+1", "1.5.2", ".5", "5.", ".", "0.1234567",
             "9223372036854.775807", "9223372036854.775808", "9223372036854.775807+0", "-9223372036854.775807", "-9223372036854.775807-0.000001", "9223372036854.775807*1", "3037000.5*3037000.5", "3037000.5*3037001", "4611686018427.387904*2",
             "9223372036854.775807/0.000001", "9223372036854.775807/0.5", "9223372036854.775807*0.000001", "0.000001*0.000001", "0.000001/2", "-0.000001/2", "1000000*1000000*1000000", "999999999999*999999999999", "1 2", "1/0)", "(1/0", "99999999999999999999999",
             "0.0000001/0", "1/0.0000001", "2*(3+4)*5", "((((1))))", "1-1-1", "8/2/2", "2*3/4*5"]
    cases = fixed + [corrupt(rnd, gen(rnd)) if rnd.random() < 0.3 else gen(rnd) for _ in range(n)]
    with open(sys.argv[1], "w") as f:
        for e in cases:
            if "\t" in e or "\n" in e: continue
            code, v = evaluate(e); f.write("%s\t%d\t%d\t%s\n" % (e, code, v, fmt(v) if code == 0 else ""))
if __name__ == "__main__": main()
