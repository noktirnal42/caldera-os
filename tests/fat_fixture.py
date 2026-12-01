#!/usr/bin/env python3
"""Host-only helper for tests/fat_test.c. Uses mtools (an independent FAT implementation) as the oracle.
  make <dir> <spc>   build <dir>/tree, <dir>/manifest.txt ("path size seed") and a FAT32 image <dir>/fat.img
  verify <dir>       extract every file the C test says it wrote (<dir>/written.txt) with mtools and compare bytes,
                     and confirm none of the deleted paths (<dir>/deleted.txt) still exist
Pattern: byte i of a file with seed s is (s*31 + i*7 + (i>>8)*13) & 0xFF."""
import os, subprocess, sys

def content(seed, size):
    return bytes(((seed * 31 + i * 7 + (i >> 8) * 13) & 0xFF) for i in range(size))

TREE = [  # path, size, seed
    ("HELLO.TXT", 14, 1), ("A long file name with spaces.txt", 1000, 2), ("MixedCase.Name.dat", 513, 3),
    ("empty.txt", 0, 4), ("UPPER.DAT", 4096, 5), ("big.bin", 300001, 6),
    ("docs/readme.md", 2500, 7), ("docs/deep/deeper/file.bin", 70000, 8), ("docs/Another Long Name Here.cfg", 33, 9),
    ("x" * 200 + ".txt", 77, 10), ("READONLY.TXT", 20, 13), ("exact512.bin", 512, 11), ("exact1024.bin", 1024, 12),
]
TREE += [("many/file%03d with a longer name.txt" % i, 10 + i, 100 + i) for i in range(60)]   # forces a multi-cluster directory

def run(args, **kw):
    return subprocess.run(args, check=True, **kw)

def write_tree(d):
    tree = os.path.join(d, "tree")
    os.makedirs(tree, exist_ok=True)
    with open(os.path.join(d, "manifest.txt"), "w") as m:
        for path, size, seed in TREE:
            full = os.path.join(tree, path)
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, "wb") as f: f.write(content(seed, size))
            m.write("%s %d %d\n" % (path, size, seed))
    return tree

def make(d, spc):
    tree = write_tree(d)
    img = os.path.join(d, "fat.img")
    size_mb = 40 if spc == 1 else 700
    with open(img, "wb") as f: f.truncate(size_mb * 1024 * 1024)
    run(["mformat", "-i", img, "-F", "-c", str(spc), "-v", "CALDERA", "::"])
    for name in sorted(os.listdir(tree)):
        run(["mcopy", "-i", img, "-s", "-m", os.path.join(tree, name), "::/"])
    run(["mattrib", "-i", img, "+r", "::/READONLY.TXT"])

def verify(d):
    img = os.path.join(d, "fat.img")
    bad = 0
    with open(img + ".written") as f:
        for line in f:
            path, size, seed = line.rsplit(" ", 2)
            out = subprocess.run(["mtype", "-i", img, "::/" + path], capture_output=True)
            if out.returncode != 0 or out.stdout != content(int(seed), int(size)):
                print("MISMATCH", path, out.returncode, len(out.stdout), "expected", size); bad += 1
    with open(img + ".deleted") as f:
        for path in f.read().splitlines():
            if subprocess.run(["mdir", "-i", img, "::/" + path], capture_output=True).returncode == 0:
                print("STILL PRESENT", path); bad += 1
    if os.path.exists(img + ".models"):                        # files built by positional writes: compare with the C test's model
        for line in open(img + ".models"):
            path, model = line.rstrip("\n").split("\t")
            out = subprocess.run(["mtype", "-i", img, "::/" + path], capture_output=True)
            expected = open(model, "rb").read()
            if out.returncode != 0 or out.stdout != expected:
                print("MODEL MISMATCH", path, len(out.stdout), "expected", len(expected)); bad += 1
    r = subprocess.run(["mdir", "-i", img, "-/", "::/"], capture_output=True)   # the whole tree must parse
    if r.returncode != 0: print("mdir failed", r.stderr.decode()); bad += 1
    sys.exit(1 if bad else 0)

if __name__ == "__main__":
    if sys.argv[1] == "make": make(sys.argv[2], int(sys.argv[3]))
    elif sys.argv[1] == "tree": write_tree(sys.argv[2])
    else: verify(sys.argv[2])
