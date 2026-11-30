#!/bin/zsh
# Boot twice: with the virtio-rng device (getrandom must work) and without it (the kernel must say NOT SEEDED and getrandom must refuse).
# Run QEMU tests one at a time. Needs a built tree (tools/build-arm64.sh).
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
rc=0
check() { # log pattern what
  if tr -d '\r' < "$1" | grep -aq -- "$2"; then print "ok:   $3"; else print "FAIL: $3 (missing: $2)"; rc=1; fi
}
zsh tools/boot-check.sh build/rng-with.log > /dev/null
check build/rng-with.log "random source ready: virtio-rng hardware seed" "kernel seeded from virtio-rng"
check build/rng-with.log "init: random ok (hardware-seeded)" "guest getrandom and the random utility work"
CALDERA_NO_RNG=1 zsh tools/boot-check.sh build/rng-without.log > /dev/null
check build/rng-without.log "random source NOT SEEDED" "kernel reports no seed without the device"
check build/rng-without.log "init: random refused without a hardware seed, as designed" "guest getrandom refuses (E_NORANDOM) without the device"
tr -d '\r' < build/rng-without.log | grep -aq "random ok" && { print "FAIL: random ok printed without a device"; rc=1; }
exit $rc
