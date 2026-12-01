#!/bin/zsh
# The first-run setup assistant in QEMU, on an INSTALLED disk: the installer marks the new system with /ETC/SETUP.ON (and does not copy this system's /ETC/HOSTNAME or /ETC/SETUP.DONE); on its first boot the disk
# starts /BIN/SETUP.ELF, which is driven with injected keys (welcome, a time zone found by typing "berlin", a computer name typed in capitals, finish). Then the disk is read with mtools: /ETC/TZ, /ETC/HOSTNAME,
# the marker gone and /ETC/SETUP.DONE present; and a second boot must not start the assistant again. Screenshots of each page are taken.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/setup"; rm -rf "$OUT"; mkdir -p "$OUT"
SRC="${1:-build/install-disk.img}"; [[ -f "$SRC" ]] || zsh tools/test-install.sh > /dev/null 2>&1
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-setup.XXXXXX")"; trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
IMG="$WORK/disk.img"; cp "$SRC" "$IMG"; D="$IMG@@$((83968 * 512))"; rc=0
ok() { print -- "ok:   $1"; }; bad() { print -- "FAIL: $1"; rc=1; }
mdir -b -i "$D" ::/ETC 2>/dev/null | grep -aiq "SETUP.ON" && ok "the installed system is marked for first-run setup (/ETC/SETUP.ON)" || bad "no /ETC/SETUP.ON on the installed system"
mdir -b -i "$D" ::/ETC 2>/dev/null | grep -aiq "HOSTNAME\|SETUP.DONE\|INSTALL.ON" && bad "the installer copied this system's identity or markers" || ok "this system's /ETC/HOSTNAME, /ETC/SETUP.DONE and /ETC/INSTALL.ON were not copied"
boot() { # label driver
  local log="$WORK/$1.log" qmp="$WORK/$1.qmp" mon="$WORK/$1.mon"
  ( CALDERA_STANDALONE=1 CALDERA_QMP="$qmp" CALDERA_MONITOR="$mon" CALDERA_ESP_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$log" 2>&1 & )
  for i in $(seq 1 60); do [[ -S "$qmp" ]] && break; sleep 1; done
  python3 -I tools/test-setup.py "$2" "$log" "$qmp" "$OUT" || rc=1
  python3 -I tools/qemu_quit.py "$mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2; cp "$log" "$OUT/$1.log"
}
print -- "-- first boot: the assistant"; boot first run
[[ "$(mtype -i "$D" ::/ETC/TZ 2>/dev/null | tr -d '\r\n')" == "Europe/Berlin" ]] && ok "/ETC/TZ on the disk says Europe/Berlin" || bad "/ETC/TZ is '$(mtype -i "$D" ::/ETC/TZ 2>/dev/null | tr -d '\r\n')'"
[[ "$(mtype -i "$D" ::/ETC/HOSTNAME 2>/dev/null | tr -d '\r\n')" == "test-box" ]] && ok "/ETC/HOSTNAME says test-box (typed in capitals, kept in lower case)" || bad "/ETC/HOSTNAME is '$(mtype -i "$D" ::/ETC/HOSTNAME 2>/dev/null | tr -d '\r\n')'"
mdir -b -i "$D" ::/ETC 2>/dev/null | grep -aiq "SETUP.ON" && bad "the marker /ETC/SETUP.ON is still there" || ok "the marker was removed"
mdir -b -i "$D" ::/ETC 2>/dev/null | grep -aiq "SETUP.DONE" && ok "/ETC/SETUP.DONE was written" || bad "no /ETC/SETUP.DONE"
python3 -I tools/verify_disk.py fat32 "$IMG" $((83968 * 512)) $(((260095 - 83968 + 1) * 512)) CALDERAFS > /dev/null 2>&1 && ok "the system volume is still a valid FAT32 volume" || bad "the system volume is damaged"
print -- "-- second boot: it must not run again"; boot second again
[[ $rc == 0 ]] && print "setup assistant test passed" || print "setup assistant test FAILED"
exit $rc
