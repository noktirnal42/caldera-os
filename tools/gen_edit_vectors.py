#!/usr/bin/env python3
"""Independent reference for the editor model (user/emodel.c): the text is a list of lines and the cursor a (line, column) pair, where the C code keeps one flat buffer and a byte offset.
Generates random sessions (load some bytes, then a sequence of edits and moves) and, after every operation, the expected cursor, scroll position, size and result. usage: gen_edit_vectors.py OUT [cases]
Line format: "case CAP HEXDATA" then ops "OP ARGS => ACCEPT LINE COL TOP LEFT LEN DIRTY" then "end HEXTEXT TABS REPLACED". ROWS and COLS are the scroll window used after each op."""
import random, sys
ROWS, COLS = 6, 12
def load(data, cap):
    out, col, tabs, rep, i = [], 0, 0, 0, 0
    n = len(data)
    while i < n:
        c = data[i]
        if c == 13:
            if i + 1 < n and data[i + 1] == 10: i += 1; continue
            c = 10
        if c == 9:
            sp = 4 - col % 4; tabs += 1
            for _ in range(sp):
                if len(out) < cap: out.append(32); col += 1
            i += 1; continue
        if c != 10 and (c < 32 or c > 126): c = 63; rep += 1
        if len(out) >= cap: break
        out.append(c); col = 0 if c == 10 else col + 1
        i += 1
    return bytes(out), tabs, rep
class Ed:
    def __init__(self, data, cap):
        self.cap = cap; txt, self.tabs, self.rep = load(data, cap)
        self.lines = txt.decode("latin1").split("\n"); self.l = 0; self.c = 0; self.want = None; self.top = 0; self.left = 0; self.dirty = False
    def size(self): return sum(len(x) for x in self.lines) + len(self.lines) - 1
    def text(self): return "\n".join(self.lines)
    def insert(self, ch):
        if not (ch == 10 or 32 <= ch <= 126) or self.size() >= self.cap: return 0
        ln = self.lines[self.l]
        if ch == 10: self.lines[self.l:self.l + 1] = [ln[:self.c], ln[self.c:]]; self.l += 1; self.c = 0
        else: self.lines[self.l] = ln[:self.c] + chr(ch) + ln[self.c:]; self.c += 1
        self.dirty = True; self.want = None; return 1
    def backspace(self):
        if self.l == 0 and self.c == 0: return 0
        if self.c > 0: ln = self.lines[self.l]; self.lines[self.l] = ln[:self.c - 1] + ln[self.c:]; self.c -= 1
        else: p = self.lines[self.l - 1]; self.c = len(p); self.lines[self.l - 1:self.l + 1] = [p + self.lines[self.l]]; self.l -= 1
        self.dirty = True; self.want = None; return 1
    def delete(self):
        ln = self.lines[self.l]
        if self.c < len(ln): self.lines[self.l] = ln[:self.c] + ln[self.c + 1:]
        elif self.l + 1 < len(self.lines): self.lines[self.l:self.l + 2] = [ln + self.lines[self.l + 1]]
        else: return 0
        self.dirty = True; self.want = None; return 1
    def left_(self):
        if self.c > 0: self.c -= 1
        elif self.l > 0: self.l -= 1; self.c = len(self.lines[self.l])
        self.want = None
    def right_(self):
        if self.c < len(self.lines[self.l]): self.c += 1
        elif self.l + 1 < len(self.lines): self.l += 1; self.c = 0
        self.want = None
    def page(self, n):
        if self.want is None: self.want = self.c
        self.l = max(0, min(len(self.lines) - 1, self.l + n)); self.c = min(self.want, len(self.lines[self.l]))
    def home(self): self.c = 0; self.want = None
    def end(self): self.c = len(self.lines[self.l]); self.want = None
    def tstart(self): self.l = 0; self.c = 0; self.want = None
    def tend(self): self.l = len(self.lines) - 1; self.c = len(self.lines[self.l]); self.want = None
    def click(self, l, c): self.l = max(0, min(len(self.lines) - 1, l)); self.c = max(0, min(c, len(self.lines[self.l]))); self.want = None
    def scroll(self):
        if self.l < self.top: self.top = self.l
        elif self.l >= self.top + ROWS: self.top = self.l - ROWS + 1
        if self.c < self.left: self.left = self.c
        elif self.c >= self.left + COLS: self.left = self.c - COLS + 1
    def wheel(self, d): self.top = max(0, min(len(self.lines) - 1, self.top + d))
def main():
    rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
    cases = int(sys.argv[2]) if len(sys.argv) > 2 else 400
    with open(sys.argv[1], "w") as f:
        for _ in range(cases):
            cap = rnd.choice([40, 120, 400, 65536])
            alphabet = [10, 10, 13, 9, 32, 97, 98, 99, 100, 101, 0, 200, 126, 33]
            data = bytes(rnd.choice(alphabet) if rnd.random() < 0.9 else rnd.randrange(256) for _ in range(rnd.randrange(0, 150)))
            e = Ed(data, cap)
            f.write("case %d %s\n" % (cap, data.hex() or "-"))
            for _ in range(rnd.randrange(1, 120)):
                k = rnd.randrange(16); arg = ""; acc = 1
                if k <= 5: ch = rnd.choice([10, 10, 32, 97, 98, 99, 65, 126, 7, 127, 0]) if rnd.random() < 0.8 else rnd.randrange(256); acc = e.insert(ch); op = "i"; arg = str(ch)
                elif k == 6: acc = e.backspace(); op = "b"
                elif k == 7: acc = e.delete(); op = "d"
                elif k == 8: e.left_(); op = "L"
                elif k == 9: e.right_(); op = "R"
                elif k == 10: e.page(-1); op = "U"
                elif k == 11: e.page(1); op = "D"
                elif k == 12: op = rnd.choice("HETZ"); {"H": e.home, "E": e.end, "T": e.tstart, "Z": e.tend}[op]()
                elif k == 13: n = rnd.choice([-ROWS, ROWS, -3, 3, 40, -40]); e.page(n); op = "P"; arg = str(n)
                elif k == 14: a, b = rnd.randrange(-3, 12), rnd.randrange(-3, 30); e.click(a, b); op = "C"; arg = "%d %d" % (a, b)
                else: d = rnd.randrange(-6, 7); e.wheel(d); op = "W"; arg = str(d)
                if op != "W": e.scroll()
                f.write("%s %s=> %d %d %d %d %d %d %d\n" % (op, arg + " " if arg else "", acc, e.l, e.c, e.top, e.left, e.size(), 1 if e.dirty else 0))
            f.write("end %s %d %d\n" % (e.text().encode("latin1").hex() or "-", e.tabs, e.rep))

if __name__ == "__main__": main()
