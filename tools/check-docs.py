#!/usr/bin/env python3
"""Keep the documentation honest about the system call interface (roadmap phase P0): the numbers in kernel/abi.h are the truth.
Checks: syscall numbers are unique and contiguous from 1; CALDERA_SYSCALL_MAX equals the highest; every "<N> syscalls" / "syscall count N" in the docs equals
the real count (quoted history, e.g. the table of old claims in docs/APP_GAP_ANALYSIS.md, is skipped); the ABI version in docs matches CALDERA_ABI_VERSION.
usage (repo root): python3 -I tools/check-docs.py   (exit 1 on any disagreement)"""
import re, sys, glob
abi = open("kernel/abi.h").read()
enum = re.search(r"enum \{(.*?)\n\};", abi, re.S).group(1)
nums = [int(m.group(2)) for m in re.finditer(r"\b(CALDERA_SYS_[A-Z0-9_]+)\s*=\s*(\d+)", enum)]
names = re.findall(r"\b(CALDERA_SYS_[A-Z0-9_]+)\s*=\s*\d+", enum)
bad = 0
def fail(msg):
    global bad; bad += 1; print("FAIL:", msg)
if len(set(nums)) != len(nums): fail("duplicate syscall numbers")
if sorted(nums) != list(range(1, len(nums) + 1)): fail("syscall numbers are not contiguous from 1: %s" % sorted(nums))
top = max(nums)
m = re.search(r"#define CALDERA_SYSCALL_MAX (\d+)u", abi)
if not m or int(m.group(1)) != top: fail("CALDERA_SYSCALL_MAX (%s) != highest syscall number %d" % (m.group(1) if m else "missing", top))
ver = int(re.search(r"#define CALDERA_ABI_VERSION (\d+)u", abi).group(1))
files = ["README.md", "HANDOFF.md", "CHANGELOG.md", "MILESTONES.md"] + glob.glob("docs/*.md") + glob.glob("site/**/*.md", recursive=True)
checked = 0
for f in files:
    for n, line in enumerate(open(f, encoding="utf-8"), 1):
        if f.endswith("APP_GAP_ANALYSIS.md") and line.startswith("| `docs/"): continue      # the table of what the old docs claimed
        for mm in re.finditer(r"\b(\d+) (?:system calls|syscalls)\b", line):
            claimed = int(mm.group(1))
            if f.endswith("CHANGELOG.md"): continue                                          # the changelog records what was true when it was written
            checked += 1
            if claimed != len(nums): fail("%s:%d says %d syscalls, kernel/abi.h defines %d" % (f, n, claimed, len(nums)))
        for mm in re.finditer(r"ABI version (\d+)", line):
            if not f.endswith("CHANGELOG.md") and int(mm.group(1)) != ver: fail("%s:%d says ABI version %s, abi.h says %d" % (f, n, mm.group(1), ver))
print("docs check: %d syscalls (1..%d), ABI version %d, %d claims checked, %s" % (len(nums), top, ver, checked, "FAILED" if bad else "ok"))
sys.exit(1 if bad else 0)
