#!/usr/bin/env python3
"""Host tool for the A/B boot slots on an ESP directory (an independent implementation of the BOOT.CFG format in kernel/bootcfg.h).
  bootslot.py init ESP                    slot A = ESP/EFI/CALDERA/KERNEL.BIN (copied to KERNELA.BIN), BOOT.CFG: active A with its hash
  bootslot.py stage ESP B KERNEL.BIN N    install KERNEL.BIN as slot B and allow N trial boots (the loader spends one per boot)
  bootslot.py confirm ESP B               after a healthy boot of the trial slot: make it the active slot
  bootslot.py show ESP                    print the configuration"""
import hashlib, os, shutil, sys
def paths(esp): d = os.path.join(esp, "EFI", "CALDERA"); return d, os.path.join(d, "BOOT.CFG")
def read(esp):
    c = {"active": "A", "trial": None, "tries": 0, "failed": None, "hash": {}}
    _, cfg = paths(esp)
    if not os.path.exists(cfg): return c
    lines = open(cfg).read().split("\n"); assert lines[0].strip() == "caldera-boot 1", "bad header"
    for l in lines[1:]:
        t = l.strip().split(" ")
        if not t or t[0] == "": continue
        if t[0] == "hash": c["hash"][t[1]] = t[2]
        elif t[0] == "tries": c["tries"] = int(t[1])
        else: c[t[0]] = t[1]
    return c
def write(esp, c):
    _, cfg = paths(esp); out = ["caldera-boot 1", f"active {c['active']}"]
    if c["trial"]: out += [f"trial {c['trial']}", f"tries {c['tries']}"]
    if c["failed"]: out.append(f"failed {c['failed']}")
    out += [f"hash {k} {v}" for k, v in sorted(c["hash"].items())]
    open(cfg, "w").write("\n".join(out) + "\n")
def main(a):
    cmd, esp = a[0], a[1]; d, _ = paths(esp)
    if cmd == "init":
        shutil.copy(os.path.join(d, "KERNEL.BIN"), os.path.join(d, "KERNELA.BIN")); c = read(esp) if False else {"active": "A", "trial": None, "tries": 0, "failed": None, "hash": {}}
        c["hash"]["A"] = hashlib.sha256(open(os.path.join(d, "KERNELA.BIN"), "rb").read()).hexdigest(); write(esp, c)
    elif cmd == "stage":
        slot, kern, tries = a[2], a[3], int(a[4]); c = read(esp); assert slot != c["active"] and 1 <= tries <= 9
        data = open(kern, "rb").read(); open(os.path.join(d, f"KERNEL{slot}.BIN"), "wb").write(data)
        c.update(trial=slot, tries=tries, failed=None); c["hash"][slot] = hashlib.sha256(data).hexdigest(); write(esp, c)
    elif cmd == "confirm":
        c = read(esp); assert c["trial"] == a[2]; c.update(active=c["trial"], trial=None, tries=0, failed=None); write(esp, c)
    elif cmd == "show": print(open(paths(esp)[1]).read(), end="")
    else: sys.exit(__doc__)
main(sys.argv[1:])
