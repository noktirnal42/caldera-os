#!/bin/zsh
# A/B boot slots on the ESP, end to end in QEMU, on a real writable FAT32 disk image (the loader rewrites BOOT.CFG; mtools reads it back):
# the loader picks the slot from BOOT.CFG, spends trial boots before jumping, refuses a slot whose file does not match its hash, and ROLLS BACK
# a trial kernel that hangs (a garbage "kernel" is booted until its tries are used up, then the good one boots). Needs a built tree and mtools.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-ab.XXXXXX")"
IMG="$WORK/esp.img"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; mkdir -p build/ab-logs; cp "$WORK"/*.log build/ab-logs/ 2>/dev/null; cp "$WORK/timing.txt" "build/ab-timing-${AB_RUN:-0}.txt" 2>/dev/null; rm -rf "$WORK"' EXIT
rc=0
pull() { rm -rf "$WORK/dir"; mkdir -p "$WORK/dir/EFI/CALDERA"; for n in KERNEL.BIN KERNELA.BIN KERNELB.BIN BOOT.CFG; do mcopy -i "$IMG" "::/EFI/CALDERA/$n" "$WORK/dir/EFI/CALDERA/$n" 2>/dev/null || true; done; }
push() { for f in "$WORK"/dir/EFI/CALDERA/*; do mcopy -o -i "$IMG" "$f" "::/EFI/CALDERA/${f:t}"; done; }       # directory -> image
slotcmd() { pull; python3 -I tools/bootslot.py "$1" "$WORK/dir" "${@:2}"; push; }
fresh() { rm -f "$IMG"; zsh tools/package-arm64.sh "$IMG" > /dev/null; slotcmd init; }
cfg() { mtype -i "$IMG" ::/EFI/CALDERA/BOOT.CFG | tr -d '\r' ; }
boot() { # seconds label : boot the image once and quit QEMU cleanly
  local sock="$WORK/mon.$2"
  ( CALDERA_MONITOR="$sock" CALDERA_ESP_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$WORK/$2.log" 2>&1 & )
  # Root cause of the rare failures seen before: the old code waited a fixed $1 seconds counted from QEMU's start, but the EDK2 firmware needs ~6 s to reach the loader when the host is idle and more
  # than twice that when it is busy; a boot that is only slow looked like a boot that never happened (empty log, the try was never spent, the next step then saw different counts). So: first wait
  # (up to 120 s) for the loader to start at all, then give the boot its $1 seconds from that moment.
  local t0=$SECONDS; for i in $(seq 1 240); do grep -aq "Caldera loader: starting" "$WORK/$2.log" && break; sleep 0.5; done; print -- "      (boot $2: the loader started $((SECONDS - t0)) s after the wait began)" >> "$WORK/timing.txt"
  if ! grep -aq "Caldera loader: starting" "$WORK/$2.log"; then print -- "FAIL: boot $2: the loader never started within 120 s (QEMU log $(wc -c < "$WORK/$2.log") bytes, qemu running: $(pgrep -fc qemu-system-aarch64)); head: $(tr -d '\r\033' < "$WORK/$2.log" | head -c 300 | tr '\n' '|')"; rc=1; fi
  for i in $(seq 1 $1); do grep -aq "kernel entered after ExitBootServices" "$WORK/$2.log" && break; sleep 1; done
  sleep 3; python3 -I "$ROOT_DIR/tools/qemu_quit.py" "$sock"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null || true
  for w in $(seq 1 20); do pgrep -f qemu-system-aarch64 > /dev/null || break; sleep 0.5; done      # the next boot must not start while this QEMU still holds the disk image (a rare 4-failure flake came from that)
  sleep 1
}
expect() { if tr -d '\r' < "$WORK/$1.log" | grep -aq -- "$2"; then print -- "ok:   $3"; else print -- "FAIL: $3 (log: $(tr -d '\r' < "$WORK/$1.log" | grep -a 'Caldera loader' | tr '\n' '|' | cut -c1-200))"; rc=1; fi }
cfgis() { if cfg | grep -aq -- "$1"; then print -- "ok:   $2"; else print -- "FAIL: $2 (BOOT.CFG: $(cfg | tr '\n' '|'))"; rc=1; fi }
notcfg() { if cfg | grep -aq -- "$1"; then print -- "FAIL: $2 (BOOT.CFG: $(cfg | tr '\n' '|'))"; rc=1; else print -- "ok:   $2"; fi }
KERNEL="$OUT/esp/EFI/CALDERA/KERNEL.BIN"

print -- "-- 1. active slot A with a hash"
fresh; boot 40 s1; expect s1 "booting slot A (active)" "slot A boots"; expect s1 "kernel entered after ExitBootServices" "the kernel runs"

print -- "-- 2. a staged trial: slot B boots, a try is spent before the jump, the trial is abandoned when the tries run out"
fresh; slotcmd stage B "$KERNEL" 2; boot 40 s2
expect s2 "booting slot B (TRIAL, 1 tries left" "the trial slot boots with one try left"; expect s2 "kernel entered after ExitBootServices" "the trial kernel runs"
cfgis "tries 1" "the loader wrote the spent try back to BOOT.CFG"; cfgis "trial B" "B is still on trial (nobody confirmed it)"
boot 40 s2b; expect s2b "booting slot B (TRIAL, 0 tries left" "the second boot uses the last try"
boot 40 s2c; expect s2c "booting slot A (active)" "with no tries left the trial is abandoned and A boots"; expect s2c "kernel entered after ExitBootServices" "the active kernel runs"
cfgis "failed B" "the failed trial is recorded"; notcfg "trial B" "the trial slot is cleared"

print -- "-- 3. a trial that proves itself is confirmed (the Python tool is an independent implementation of the format)"
fresh; slotcmd stage B "$KERNEL" 3; boot 40 s3; slotcmd confirm B; boot 40 s3b
expect s3b "booting slot B (active)" "after confirm, B is the active slot"; cfgis "active B" "BOOT.CFG says active B"

print -- "-- 4. a slot whose file does not match its hash is never booted"
fresh; slotcmd stage B "$KERNEL" 3; printf 'tampered' > "$WORK/tamper"; mcopy -o -i "$IMG" "$WORK/tamper" ::/EFI/CALDERA/KERNELB.BIN; boot 40 s4
expect s4 "slot B could not be loaded or did not match" "the tampered trial slot is refused"; expect s4 "kernel entered after ExitBootServices" "the active slot boots instead"; notcfg "trial B" "the failed trial is dropped"

print -- "-- 5. a trial kernel that hangs is rolled back after its tries"
fresh; head -c 4096 /dev/urandom > "$WORK/garbage.bin"; slotcmd stage B "$WORK/garbage.bin" 2
boot 12 s5a; expect s5a "booting slot B (TRIAL, 1 tries left" "boot 1: the garbage trial kernel is tried"; if tr -d '\r' < "$WORK/s5a.log" | grep -aq "kernel entered"; then print -- "FAIL: garbage booted"; rc=1; else print -- "ok:   it never reached the kernel"; fi
boot 12 s5b; expect s5b "booting slot B (TRIAL, 0 tries left" "boot 2: the last try"
boot 40 s5c; expect s5c "booting slot A (active)" "boot 3: rolled back to the good slot A"; expect s5c "kernel entered after ExitBootServices" "and the good kernel runs"

print -- "-- 6. no BOOT.CFG at all (a card made before slots existed) still boots the legacy KERNEL.BIN"
rm -f "$IMG"; zsh tools/package-arm64.sh "$IMG" > /dev/null; boot 40 s6; expect s6 "kernel entered after ExitBootServices" "the legacy layout boots"
[[ $rc == 0 ]] && print -- "A/B boot slot test passed" || print -- "A/B boot slot test FAILED"
exit $rc
