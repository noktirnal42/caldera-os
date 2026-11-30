#!/bin/zsh
# Boot once, wait for the last test, and summarise.
# usage: tools/boot-check.sh LOGFILE   (env such as CALDERA_NO_RNG=1 passes through to run-qemu-arm64.sh)
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
LOG="${1:-build/boot.log}"
pkill -f qemu-system-aarch64 2>/dev/null || true
( zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 120); do grep -aq "locking stress test passed" "$LOG" && break; sleep 2; done
sleep 4
pkill -f qemu-system-aarch64 2>/dev/null || true
print "test passed lines: $(grep -ac 'test passed' "$LOG")   FAILED lines: $(grep -ac 'FAILED' "$LOG")"
tr -d '\r' < "$LOG" | grep -a "random\|init: .*ok\|FAILED" | cut -c1-220
