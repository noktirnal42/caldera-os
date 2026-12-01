#!/usr/bin/env python3
"""Mutation check for the in-guest package manager (user/pkg.c): each mutant is built into the image and run through tools/test-pkg.sh, which must fail (it takes ~3 minutes per mutant; a mutant that makes
every check time out takes longer). usage (repo root, after a normal build): python3 -I tools/mutate-pkg-guest.py [first-mutant-index]. user/pkg.c is restored afterwards. (Not mutated: the size comparison in `pkg verify`, which is equivalent: a different size always changes the SHA-256 as well.)"""
import shutil, subprocess, sys
MUTANTS = [
 ("if (!caldera_trust_verify(&T, head + 8, mlen, head + 8 + mlen, 0)) {", "if (0) {"),                       # no signature check
 ("if (!caldera_digest_equal(d, f->sha, 32)) {", "if (0) {"),                                                # no SHA-256 check while staging
 ("if (M.version < have) {", "if (0) {"),                                                                    # downgrades allowed
 ("if (M.version == have) {", "if (0) {"),                                                                   # same version re-installed
 ("if (read_n((int)fd, &extra, 1) != 0) {", "if (0 && read_n((int)fd, &extra, 1) != 0) {"),                # trailing data accepted
 ("if (r != PKG_OK) { static const char *why", "if (0) { static const char *why"),                          # an invalid manifest accepted
 ("rmtree(stage, 0); return 1; }\n    if (exists(app)", "return 1; }\n    if (exists(app)"),               # a failed install leaves its staging folder
]
start = int(sys.argv[1]) if len(sys.argv) > 1 else 0
shutil.copy("user/pkg.c", "/tmp/pkg.c.orig"); bad = 0
try:
    for i, (old, new) in enumerate(MUTANTS):
        if i < start: continue
        s = open("/tmp/pkg.c.orig").read()
        if old not in s: print("MISSING", old); bad += 1; continue
        open("user/pkg.c", "w").write(s.replace(old, new, 1))
        if subprocess.run(["zsh", "tools/build-arm64.sh"], capture_output=True).returncode: print("COMPILE-ERROR", new, flush=True); bad += 1; continue
        r = subprocess.run(["zsh", "tools/test-pkg.sh"], capture_output=True, text=True)
        fails = r.stdout.count("\nFAIL") + (1 if r.stdout.startswith("FAIL") else 0)
        if r.returncode == 0: print("SURVIVED ", old, "->", new, flush=True); bad += 1
        else: print(f"caught    {new!r} ({fails} failing checks)", flush=True)
finally:
    shutil.copy("/tmp/pkg.c.orig", "user/pkg.c")
    subprocess.run(["zsh", "tools/build-arm64.sh"], capture_output=True)
print("survivors/errors:", bad)
