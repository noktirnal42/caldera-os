#!/bin/zsh
# Boot-loader self-update from inside the running system, end to end in QEMU (issue #8): `update apply` downloads a signed release carrying a new
# \EFI\BOOT\BOOTAA64.EFI, the kernel verifies it (SHA-256 against the signed manifest), backs up the running loader to BOOTAA64.BAK, replaces it
# with read-back verification, and the next boot runs the new loader. Needs mtools and python3.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-lupd.XXXXXX")"
IMG="$WORK/esp.img"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SRV:-0} 2>/dev/null || true; cp "$WORK"/*.log build/ 2>/dev/null; rm -rf "$WORK"' EXIT
rc=0
ok() { print -- "ok:   $1"; }; bad() { print -- "FAIL: $1"; rc=1; }
has() { tr -d '\r' < "$WORK/$1.log" | grep -aq -- "$2"; }
run() { # label fsimage seconds-limit
  local sock="$WORK/mon.$1"
  ( CALDERA_MONITOR="$sock" CALDERA_ESP_IMAGE="$IMG" CALDERA_FS_IMAGE="$2" zsh tools/run-qemu-arm64.sh > "$WORK/$1.log" 2>&1 & )
  for i in $(seq 1 $3); do has "$1" "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" && break; sleep 2; done
  sleep 3; python3 -I tools/qemu_quit.py "$sock"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null || true; sleep 1
}

print -- "-- building, packaging, and making a signed release with a new boot loader"
zsh tools/build-arm64.sh > /dev/null 2>&1
V1="$WORK/loader-v1.efi"; V2="$WORK/loader-v2.efi"
cp "$OUT/esp/EFI/BOOT/BOOTAA64.EFI" "$V1"
python3 -I - "$V1" "$V2" <<'PY'
import sys
data = bytearray(open(sys.argv[1], "rb").read())
needle = "Caldera loader: starting Strata...".encode("utf-16-le"); repl = "Caldera loader2 starting Strata...".encode("utf-16-le")
assert len(needle) == len(repl) and data.count(needle) == 1, "marker"
i = data.index(needle); data[i:i+len(needle)] = repl
open(sys.argv[2], "wb").write(bytes(data))
PY
cmp -s "$V1" "$V2" && { print -- "FAIL: v1 and v2 loaders are identical"; exit 1; }
zsh tools/package-arm64.sh "$IMG" > /dev/null
python3 -I tools/make-update.py genkey "$WORK/vendor.seed" > "$WORK/vendor.pub"
python3 -I tools/make-update.py build "$WORK/rel" 2.0.0 5 stable --key "$WORK/vendor.seed" --loader "$V2"
cp "$OUT/virtio-fs.img" "$WORK/fs-update.img"; cp "$OUT/virtio-fs.img" "$WORK/fs-plain.img"; OFFSET=1048576
print "server=http://10.0.2.2:18084\nauto=off" > "$WORK/update.cfg"; print -n x > "$WORK/marker"
mcopy -i "$WORK/fs-update.img@@$OFFSET" "$WORK/update.cfg" ::/ETC/UPDATE.CFG; mcopy -i "$WORK/fs-update.img@@$OFFSET" "$WORK/vendor.pub" ::/ETC/UPDATE.KEY; mcopy -i "$WORK/fs-update.img@@$OFFSET" "$WORK/marker" ::/ETC/KUPDATE.ON
python3 -I -m http.server 18084 --bind 127.0.0.1 --directory "$WORK/rel" > "$WORK/server.log" 2>&1 &
SRV=$!; sleep 1

print -- "-- boot 1: loader v1 pulls the signed release and updates the loader"
mcopy -i "$IMG" ::/EFI/BOOT/BOOTAA64.EFI "$WORK/before.efi" 2>/dev/null
cmp -s "$WORK/before.efi" "$V1" && ok "boot 1 starts with loader v1" || bad "unexpected loader on ESP"
run b1 "$WORK/fs-update.img" 150
has b1 "boot loader updated" && ok "update apply updated the boot loader" || bad "no boot loader update message (log tail: $(tr -d '\r' < "$WORK/b1.log" | tail -4 | tr '\n' '|'))"
has b1 "downloaded and verified the boot loader" && ok "downloaded + verified against the signed manifest" || bad "no download/verify line"
mcopy -i "$IMG" ::/EFI/BOOT/BOOTAA64.EFI "$WORK/after.efi" 2>/dev/null
cmp -s "$WORK/after.efi" "$V2" && ok "BOOTAA64.EFI on the ESP is byte-identical to loader v2" || bad "BOOTAA64.EFI differs from v2"
mcopy -i "$IMG" ::/EFI/BOOT/BOOTAA64.BAK "$WORK/bak.efi" 2>/dev/null
cmp -s "$WORK/bak.efi" "$V1" && ok "BOOTAA64.BAK is a byte-identical backup of loader v1" || bad "BOOTAA64.BAK differs from v1"

print -- "-- boot 2: the new loader runs and boots the system cleanly"
run b2 "$WORK/fs-plain.img" 150
has b2 "Caldera loader2 starting Strata" && ok "boot 2 runs loader v2" || bad "loader v2 did not run (log tail: $(tr -d '\r' < "$WORK/b2.log" | head -3 | tr '\n' '|'))"
n=$(tr -d '\r' < "$WORK/b2.log" | grep -ac 'test passed'); f=$(tr -d '\r' < "$WORK/b2.log" | grep -ac 'FAILED')
[[ $n == 17 && $f == 0 ]] && ok "boot 2 with loader v2: 17 test passed, 0 FAILED" || bad "boot 2: test passed=$n FAILED=$f"

[[ $rc == 0 ]] && print -- "boot loader update from inside the system passed" || print -- "loader update test FAILED"
exit $rc
