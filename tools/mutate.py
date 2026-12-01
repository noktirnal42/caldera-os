#!/usr/bin/env python3
"""Mutation checking: apply each (file, old, new) mutation from a JSON spec, build and run the named host test, and report whether the test caught it (non-zero exit) or the
mutant SURVIVED. Files are restored byte-identical afterwards. usage (from the repo root): python3 -I tools/mutate.py tools/mutations/NAME.json
Spec: {"srcs": [...], "flags": [...], "exe": "build/tests/x", "args": [...], "muts": [[file, old, new], ...], optional "pre": a shell command run before each execution, optional "post": a shell command run after a passing execution whose failure also counts as caught}. A survivor means a missing assertion or an equivalent mutant (document which).
The specs here are the ones used while building each module; they assume the module's host test builds as listed in tools/test-arm64-memory.sh."""
import subprocess, shutil, os, sys, json
SAN = "-fsanitize=address,undefined -fno-sanitize-recover=all -g -O1".split()
spec = json.load(open(sys.argv[1]))
bad = 0
for f, old, new in spec["muts"]:
    s0 = open(f).read()
    if old not in s0: print("MISSING", f, old[:60]); bad += 1; continue
    shutil.copy(f, f + '.orig'); open(f, 'w').write(s0.replace(old, new, 1))
    try:
        r = subprocess.run(['clang','-std=c11','-Wall','-Wextra',*SAN,*spec["srcs"],'-o',spec["exe"]] + spec.get("flags", []), capture_output=True, text=True)
        if r.returncode: res = 'COMPILE-ERROR ' + r.stderr[:300]
        else:
            if spec.get("pre"): subprocess.run(spec["pre"], shell=True, check=True)       # e.g. restore a pristine disk image the test writes to
            try: r = subprocess.run([spec["exe"], *spec["args"]], capture_output=True, text=True, timeout=spec.get("timeout", 900)); res = 'caught' if r.returncode else 'SURVIVED'
            except subprocess.TimeoutExpired: r = None; res = 'caught'          # a mutant that hangs is caught too
            if res == 'SURVIVED' and r is not None and spec.get("post") and subprocess.run(spec["post"], shell=True, capture_output=True).returncode: res = 'caught'         # e.g. an independent decoder rejects what the test wrote
    finally:
        shutil.copy(f + '.orig', f); os.remove(f + '.orig')
    if res != 'caught': bad += 1
    print(f"{res:9} {new[:90]!r}")
print("survivors/errors:", bad)
