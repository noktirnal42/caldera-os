#!/usr/bin/env python3
"""The package manager driven from the desktop terminal in QEMU (see test-pkg.sh). usage: test-pkg.py LOG QMP_SOCKET OUTDIR"""
import os, sys, time, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
from PIL import Image
LOG, SOCK, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def lines():
    try: return open(LOG, errors="replace").read().replace("\r", "").split("\n")
    except OSError: return []
def screens():
    out, cur = [], {}
    for l in lines():
        m = re.search(r"term: row (\d+): (.*)$", l)
        if m: cur[int(m.group(1))] = m.group(2); continue
        m = re.search(r"term: cursor (\d+),(\d+)", l)
        if m: out.append((cur, (int(m.group(1)), int(m.group(2))))); cur = {}
    return out
def wait_text(t, what, timeout=150):
    end = time.time() + timeout
    while time.time() < end:
        if any(t in l for l in lines()): return True
        time.sleep(0.3)
    ok(False, f"timed out: {what}"); return False
def shot(name):
    p = os.path.join(OUT, name + ".ppm"); q.screendump(p)
    for _ in range(50):
        if os.path.exists(p) and os.path.getsize(p) > 1000: break
        time.sleep(0.1)
    time.sleep(0.3); im = Image.open(p).convert("RGB"); im.save(os.path.join(OUT, name + ".png")); os.remove(p); return im
seen = 0
def run(cmd, prefix, what, timeout=40):
    """type a command, wait for a screen with a row that starts with prefix AND a fresh prompt below it"""
    global seen
    seen = len(screens()); q.type(cmd); q.tap("ret"); end = time.time() + timeout
    while time.time() < end:
        ss = screens()
        for rows, cur in ss[seen:]:
            idx = [i for i, t in rows.items() if t.startswith(prefix)]
            if idx and any(t.startswith("caldera$") and not t.startswith("caldera$ ") or t == "caldera$" for i, t in rows.items() if i > max(idx)):
                ok(True, what); seen = len(ss); return rows
        time.sleep(0.3)
    ok(False, f"timed out: {what} (wanted a row starting {prefix!r}; last screen: {screens()[-1][0] if screens() else None})"); seen = len(screens()); return {}
wait_text("compositor: desktop session: system disk mounted", "the desktop session", 150)
wait_text("term: window", "the terminal to open its window", 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.0)
q.move(300, 200, 800, 600); time.sleep(0.3)
end = time.time() + 40
while time.time() < end and not any(any(t.startswith("caldera$") for t in r.values()) for r, c in screens()): time.sleep(0.3)
seen = len(screens())
run("pkg list", "pkg: no packages installed", "nothing is installed at first")
refusals = [
    ("badf", "pkg: RUN.ELF does not match the signed manifest", "a file changed after signing is refused by its SHA-256"),
    ("badm", "pkg: /pkg/badm.cap: the signature does not verify", "a manifest changed after signing (still well formed) fails the signature"),
    ("bads", "pkg: /pkg/bads.cap: the signature does not verify", "a damaged signature is refused"),
    ("wrong", "pkg: /pkg/wrong.cap: the signature does not verify", "a package signed by a key that is not trusted is refused"),
    ("badt", "pkg: the package ends inside", "a truncated package is refused"),
    ("bada", "pkg: the package has data after its last file", "a package with extra data after its last file is refused"),
    ("trav", "pkg: /pkg/trav.cap: invalid manifest (bad file path)", "a path that climbs out of the package folder is refused"),
    ("notcap", "pkg: /pkg/notcap.cap is not a Caldera package", "something that is not a package is refused"),
]
for name, prefix, what in refusals: run(f"pkg install /pkg/{name}.cap", prefix, what)
run("pkg list", "pkg: no packages installed", "after every refusal nothing is installed")
run("ls /apps/demo.new", "ls: /apps/demo.new: cannot open", "and no staging folder is left behind by the refused installs")
s0 = shot("pkg-0-refusals")
run("pkg install /pkg/good1.cap", "pkg: installed DEMO version 1 (3 files", "a good package installs")
run("pkg list", "DEMO     version 1", "pkg list shows it")
run("pkg verify DEMO", "pkg: DEMO version 1 verified: 3 files match", "pkg verify finds every file as signed")
run("/apps/demo/run.elf 41", "hello from the disk: argument 41", "the installed program runs from /APPS/DEMO")
run("pkg install /pkg/good1.cap", "pkg: DEMO version 1 is already installed", "installing the same version again is refused")
run("pkg install /pkg/good2.cap", "pkg: installed DEMO version 2 (3 files", "version 2 upgrades it")
run("pkg install /pkg/good1.cap", "pkg: refusing to downgrade DEMO from version 2 to 1", "going back to version 1 is refused")
run("pkg info DEMO", "DEMO version 2", "pkg info shows the installed manifest")
q.type("echo tampered > /apps/demo/data/info.txt"); q.tap("ret"); time.sleep(1.0)
run("pkg verify DEMO", "pkg: MODIFIED data/info.txt", "pkg verify finds the modified file")
rows = run("pkg verify DEMO", "pkg: DEMO FAILED verification: 1 of 3 files", "and says how many files differ")
run("pkg install /pkg/other.cap", "pkg: installed OTHER version 1 (1 files", "a second package installs")
run("pkg list", "OTHER    version 1", "both packages are listed")
run("pkg remove OTHER", "pkg: removed OTHER", "a package is removed")
s1 = shot("pkg-1-final")
ok(sum(1 for p in s1.getdata() if p[0] > 0xC0 and p[1] > 0xC0 and p[2] > 0xB0) > 300, "the terminal window shows rendered text")
rows = run("pkg list", "DEMO     version 2", "the final list shows DEMO at version 2")
ok(not any(t.startswith("OTHER") for i, t in rows.items() if i > max([k for k, t in rows.items() if t.startswith("caldera$ pkg list")] or [-1])), "and no longer lists OTHER")
print("package manager screen test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
