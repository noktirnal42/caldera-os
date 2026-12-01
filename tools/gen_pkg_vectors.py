#!/usr/bin/env python3
"""Reference vectors for kernel/pkg.c: an independent Python implementation of the manifest rules (docs in kernel/pkg.h) decides what is valid and what each field is; random valid manifests are built from
the rules, then mutated into invalid ones (bad names, versions, paths, sizes, caps, duplicates, order, hex, line endings, control characters, truncation). usage: gen_pkg_vectors.py OUT [cases] [seed]
Line format: "HEX_MANIFEST<TAB>CODE<TAB>name version caps nfiles total" (CODE 0 ok, else the error number; the summary only for ok)."""
import random, re, sys
CAPS = {"debug": 1, "spawn": 2, "net": 4, "time": 16, "gui": 32, "screen": 128}
E = dict(ok=0, syntax=-1, name=-2, version=-3, path=-4, size=-5, toomany=-6, dup=-7, caps=-8, empty=-9)
def valid_path(p):
    if not (1 <= len(p) <= 40) or not re.fullmatch(r"[A-Za-z0-9_./-]+", p): return False
    parts = p.split("/")
    return len(parts) <= 3 and all(1 <= len(c) <= 12 and not c.startswith(".") for c in parts)
def parse(t):
    if not (0 < len(t) <= 4096) or any(b != 10 and not (0x20 <= b <= 0x7E) for b in t): return E["syntax"], None
    s = t.decode("ascii"); lines = s.split("\n")
    # every line must end with a newline; an unterminated last line is a syntax error, but only once everything before it has been checked (errors are reported in reading order)
    unterminated = lines[-1] != ""
    complete = lines[:-1]
    r = parse_lines(complete)
    if r[0] != 0 and not (unterminated and r[0] == E["empty"]): return r        # "empty" is only concluded at the end of the text, which an unterminated line reaches first
    return (E["syntax"], None) if unterminated else r
def parse_lines(lines):
    if not lines or lines[0] != "caldera-package 1": return E["syntax"], None
    if len(lines) < 2 or not lines[1].startswith("name "): return E["syntax"], None
    name = lines[1][5:]
    if not re.fullmatch(r"[A-Z0-9_]{1,8}", name): return E["name"], None
    if len(lines) < 3 or not lines[2].startswith("version "): return E["syntax"], None
    v = lines[2][8:]
    if not re.fullmatch(r"[1-9][0-9]{0,9}", v) or int(v) > 2147483647: return E["version"], None
    caps = 0; i = 3
    if i < len(lines) and lines[i].startswith("caps "):
        names = lines[i][5:].split(",")
        for n in names:
            if n not in CAPS or caps & CAPS[n]: return E["caps"], None
            caps |= CAPS[n]
        i += 1
    files = []; total = 0
    for ln in lines[i:]:
        if not ln.startswith("file "): return E["syntax"], None
        if len(files) >= 32: return E["toomany"], None
        parts = ln[5:].split(" ")
        path = parts[0]
        if not valid_path(path): return E["path"], None
        if len(parts) < 2 or not re.fullmatch(r"(0|[1-9][0-9]{0,6})", parts[1]) or int(parts[1]) > 262144: return E["size"], None
        if len(parts) != 3 or not re.fullmatch(r"[0-9a-f]{64}", parts[2]): return E["syntax"], None
        if any(p.lower() == path.lower() for p, _, _ in files): return E["dup"], None
        total += int(parts[1])
        if total > 1048576: return E["size"], None
        files.append((path, int(parts[1]), parts[2]))
    if not files: return E["empty"], None
    return 0, (name, int(v), caps, len(files), total)
def rnd_name(r): return "".join(r.choice("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") for _ in range(r.randrange(1, 9)))
def rnd_comp(r): return "".join(r.choice("abcXYZ019_.-") for _ in range(r.randrange(1, 13))).lstrip(".") or "a"
def rnd_path(r): return "/".join(rnd_comp(r) for _ in range(r.randrange(1, 4)))
def valid_manifest(r):
    lines = ["caldera-package 1", "name " + rnd_name(r), "version " + str(r.choice([1, 2, 9, 10, 100, 2147483647, r.randrange(1, 10**9)]))]
    if r.random() < 0.6: lines.append("caps " + ",".join(r.sample(list(CAPS), r.randrange(1, 7))))
    used = set()
    for _ in range(r.randrange(1, r.choice([3, 10, 33]))):
        p = rnd_path(r)
        if p.lower() in used: continue
        used.add(p.lower()); lines.append("file %s %d %s" % (p, r.choice([0, 1, 100, 262144, r.randrange(0, 5000)]), "".join(r.choice("0123456789abcdef") for _ in range(64))))
    return "\n".join(lines) + "\n"
def mutate(r, s):
    b = bytearray(s.encode()); k = r.randrange(16)
    if k == 0: b = b[:r.randrange(len(b))]
    elif k == 1: i = r.randrange(len(b)); b[i] = r.choice([0, 9, 13, 127, 200, 10, 32])
    elif k == 2: b = bytearray(s.replace("\n", "\r\n", 1).encode())
    elif k == 3: b = bytearray((s + "\n").encode())
    elif k == 4: b = bytearray(s.replace("name ", "name  ", 1).encode())
    elif k == 5: b = bytearray(re.sub(r"version \d+", lambda m: r.choice(["version 0", "version 007", "version -1", "version 2147483648", "version 1.5", "version ", "version 99999999999"]), s).encode())
    elif k == 6: b = bytearray(re.sub(r"name \w+", lambda m: r.choice(["name abc", "name ABCDEFGHI", "name A-B", "name ", "name A B"]), s, count=1).encode())
    elif k == 7: b = bytearray(re.sub(r"file (\S+)", lambda m: "file " + r.choice(["/etc/x", "../x", "a/../b", "a//b", "a/b/c/d", ".hidden", "a/.b", "x" * 13, "", "a b", "café"]), s, count=1).encode("utf-8", "replace"))
    elif k == 8: b = bytearray(re.sub(r"(file \S+ )(\d+)", lambda m: m.group(1) + r.choice(["262145", "-1", "01", "1048577", "12345678", "1e3", ""]), s, count=1).encode())
    elif k == 9: b = bytearray(re.sub(r"([0-9a-f]{64})", lambda m: r.choice([m.group(1)[:63], m.group(1) + "0", m.group(1).upper(), m.group(1)[:-1] + "g"]), s, count=1).encode())
    elif k == 10:
        ls = s.split("\n"); fl = [x for x in ls if x.startswith("file ")]
        if fl: ls.insert(r.randrange(len(ls)), r.choice(fl) if r.random() < 0.5 else fl[0].upper().replace("FILE", "file")); b = bytearray("\n".join(ls).encode())
    elif k == 11: ls = s.split("\n"); r.shuffle(ls); b = bytearray("\n".join(ls).encode())
    elif k == 12: b = bytearray(s.replace("caps ", "caps ,", 1).replace("\ncaps ", "\ncaps gui,", 1).encode()) if "caps " in s else b
    elif k == 13: b = bytearray(re.sub(r"caps (\w+)", lambda m: "caps " + m.group(1) + r.choice([",", ",,gui", ",xyz", ",", " "]), s, count=1).encode())
    elif k == 14: b = bytearray(re.sub(r"^caldera-package 1", r.choice(["caldera-package 2", "Caldera-package 1", "caldera-package  1", "caldera-package"]), s).encode())
    else: ls = s.split("\n"); ls = [x for x in ls if not x.startswith("file ")]; b = bytearray("\n".join(ls).encode())
    return bytes(b)
def main():
    r = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1); n = int(sys.argv[2]) if len(sys.argv) > 2 else 3000
    cases = []
    for _ in range(n):
        s = valid_manifest(r); cases.append(s.encode())
        for _ in range(2): cases.append(mutate(r, s))
    tooMany = "caldera-package 1\nname T\nversion 1\n" + "".join("file f%d 1 %s\n" % (i, "0" * 64) for i in range(33)); cases.append(tooMany.encode())
    big = "caldera-package 1\nname T\nversion 1\n" + "".join("file f%d 262144 %s\n" % (i, "0" * 64) for i in range(5)); cases.append(big.encode())
    cases.append(b"caldera-package 1\nname T\nversion 1\nfile a 1 " + b"0" * 64 + b"\n" * 2)
    with open(sys.argv[1], "w") as f:
        for c in cases:
            code, info = parse(c)
            f.write("%s\t%d\t%s\n" % (c.hex() or "-", code, ("%s %d %d %d %d" % info) if code == 0 else ""))
if __name__ == "__main__": main()
