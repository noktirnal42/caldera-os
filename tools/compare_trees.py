#!/usr/bin/env python3
"""Compare two directory trees (names with their exact case, kinds, sizes, bytes, modification times): usage compare_trees.py A B [--only-src NAME]... [--only-dst NAME]... [--ignore-contents NAME]... (names allowed to exist on one side only, and then required to). Used on trees that mtools extracted from FAT volumes, so it is independent of the kernel's FAT driver."""
import filecmp, os, sys
def walk(root):
    out = {}
    for d, dirs, files in os.walk(root):
        for n in dirs + files:
            p = os.path.join(d, n); out[os.path.relpath(p, root)] = p
    return out
args = sys.argv[3:]; only_a = [args[i + 1] for i, x in enumerate(args) if x == "--only-src"]; only_b = [args[i + 1] for i, x in enumerate(args) if x == "--only-dst"]
a, b = walk(sys.argv[1]), walk(sys.argv[2])
if set(a) - set(b) != set(only_a) or set(b) - set(a) != set(only_b): print("FAIL: different names:", sorted(set(a) ^ set(b))[:10]); sys.exit(1)
skip = [args[i + 1] for i, x in enumerate(args) if x == "--ignore-contents"]
for k in only_a: del a[k]
for k in only_b: del b[k]
nf = nd = 0
for k in sorted(a):
    x, y = a[k], b[k]
    if os.path.isdir(x) != os.path.isdir(y): print("FAIL: kind differs:", k); sys.exit(1)
    if os.path.isdir(x): nd += 1; continue
    if k in skip: nf += 1; continue
    if os.path.getsize(x) != os.path.getsize(y) or not filecmp.cmp(x, y, shallow=False): print("FAIL: contents differ:", k); sys.exit(1)
    if abs(os.stat(x).st_mtime - os.stat(y).st_mtime) > 0: print("FAIL: modification time differs:", k, os.stat(x).st_mtime, os.stat(y).st_mtime); sys.exit(1)
    nf += 1
print(f"ok:   {nf} files and {nd} folders: names, sizes, bytes and modification times are identical")
