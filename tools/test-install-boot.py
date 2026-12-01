#!/usr/bin/env python3
"""See test-install-boot.sh. usage: test-install-boot.py LOG QMP OUTDIR"""
import os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
from PIL import Image
LOG, SOCK, OUT = sys.argv[1:4]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def text(): return open(LOG, errors="replace").read().replace("\r", "")
def wait(t, what, timeout=150):
    end = time.time() + timeout
    while time.time() < end:
        if t in text(): ok(True, what); return True
        time.sleep(0.5)
    ok(False, f"timed out: {what}"); return False
def screens():
    out, cur = [], {}
    for l in text().split("\n"):
        m = re.search(r"term: row (\d+): (.*)$", l)
        if m: cur[int(m.group(1))] = m.group(2); continue
        if re.search(r"term: cursor", l): out.append(cur); cur = {}
    return out
wait("Caldera loader: starting", "UEFI started the loader from the installed disk's EFI System Partition")
wait("kernel entered after ExitBootServices", "the loader started the kernel")
t = text()
wait("EFI System Partition mounted over PCI (writable)", "the kernel mounted the ESP on the installed disk, writable")
wait("compositor: desktop session: system disk mounted", "the kernel mounted the system partition of the same disk")
wait("term: window", "the terminal opened from /ETC/TERM.ON on the installed volume", 60)
q = qemu_input.Qemu(SOCK); time.sleep(1.5); q.move(300, 200)
def run(cmd, pred, what):
    n = len(screens()); q.type(cmd); q.tap("ret"); end = time.time() + 40
    while time.time() < end:
        for r in screens()[n:]:
            if pred(r): ok(True, what); return
        time.sleep(0.3)
    ok(False, f"timed out: {what} (last screen {screens()[-1] if screens() else None})")
end = time.time() + 40
while time.time() < end and not any(any(v.startswith("caldera$") for v in r.values()) for r in screens()): time.sleep(0.3)
run("echo running from the installed disk", lambda r: "running from the installed disk" in r.values(), "a command typed into the terminal runs (the shell and echo came from the installed /BIN)")
run("ls /bin | head -n 3", lambda r: any(all(r.get(i + k, "").endswith(".ELF") for k in range(3)) for i in r), "ls lists the installed /BIN")
run("cat /etc/tz", lambda r: any(v in ("UTC",) for v in r.values()), "a configuration file of the installed volume is readable")
p = os.path.join(OUT, "installed-desktop.ppm"); q.screendump(p)
for _ in range(50):
    if os.path.exists(p) and os.path.getsize(p) > 1000: break
    time.sleep(0.1)
time.sleep(0.3); Image.open(p).convert("RGB").save(p.replace(".ppm", ".png")); os.remove(p)
ok(os.path.exists(p.replace(".ppm", ".png")), "desktop screenshot saved")
print("installed boot screen test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
