#!/bin/zsh
# The package manager in QEMU, driven from the desktop terminal: signed .cap packages (built on the host by tools/capp.py with an independent Ed25519 implementation) are installed with
# /BIN/PKG.ELF typed into the shell window. Refusals are checked on screen (a package changed in a file, the manifest or the signature, a package signed by an untrusted key, a truncated one,
# one with data after its last file, a path that tries to leave the package folder, something that is not a package), then an install, a re-install, an upgrade, a downgrade attempt, a
# local modification found by `pkg verify`, a second package installed and removed, and the installed program runs. After QEMU stops, mtools compares the disk byte for byte.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/pkg"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-pkg.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
C="python3 -I tools/capp.py"; P="$WORK/pk"; mkdir -p "$P"
SEED="$WORK/good.seed"; WSEED="$WORK/wrong.seed"
PUB="$($=C genkey "$SEED")"; $=C genkey "$WSEED" > /dev/null
cp build/arm64/user/hello.elf "$P/run.elf"
print "version one info" > "$P/info1.txt"; print "version two info, longer than the first" > "$P/info2.txt"; print "deep file" > "$P/deep.txt"; print "readme for version two" > "$P/readme.txt"; print "other package file" > "$P/other.txt"
$=C build "$P/good1.cap" DEMO 1 "$SEED" --caps gui,net RUN.ELF="$P/run.elf" data/info.txt="$P/info1.txt" docs/a/b.txt="$P/deep.txt"
$=C build "$P/good2.cap" DEMO 2 "$SEED" --caps gui RUN.ELF="$P/run.elf" data/info.txt="$P/info2.txt" README.TXT="$P/readme.txt"
$=C build "$P/other.cap" OTHER 1 "$SEED" O.TXT="$P/other.txt"
$=C build "$P/wrong.cap" DEMO 1 "$WSEED" RUN.ELF="$P/run.elf"
$=C build "$P/trav.cap" DEMO 1 "$SEED" "a/../b"="$P/run.elf"
$=C tamper "$P/good1.cap" "$P/badf.cap" file; $=C tamper "$P/good1.cap" "$P/badm.cap" manifest; $=C tamper "$P/good1.cap" "$P/bads.cap" sig
$=C tamper "$P/good1.cap" "$P/badt.cap" truncate; $=C tamper "$P/good1.cap" "$P/bada.cap" append
head -c 3000 /dev/urandom > "$P/notcap.cap"
print "$PUB" > "$WORK/pkg.key"
mmd -i "$IMG@@$OFFSET" ::/PKG
for f in good1 good2 other wrong trav badf badm bads badt bada notcap; do mcopy -i "$IMG@@$OFFSET" "$P/$f.cap" "::/PKG/${(U)f}.CAP"; done
mcopy -i "$IMG@@$OFFSET" "$WORK/pkg.key" ::/ETC/PKG.KEY
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/TERM.ON
( CALDERA_FS_PERSIST=1 CALDERA_MONITOR="$WORK/mon" CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-pkg.py "$LOG" "$QMP" "$OUT"; rc=$?
python3 -I tools/qemu_quit.py "$WORK/mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2
# the disk, byte for byte
D="$IMG@@$OFFSET"; chk() { if eval "$2"; then print "ok:   $1"; else print "FAIL: $1"; rc=1; fi; }
rd() { mtype -i "$D" "$1" 2>/dev/null > "$2"; }
chk "RUN.ELF on the disk equals the packaged program" 'mcopy -i "$D" ::/APPS/DEMO/RUN.ELF "$WORK/o1" 2>/dev/null && cmp -s "$WORK/o1" "$P/run.elf"'
chk "the version 2 README arrived" 'rd ::/APPS/DEMO/README.TXT "$WORK/o2" && cmp -s "$WORK/o2" "$P/readme.txt"'
chk "data/info.txt holds what the test wrote over version 2's file (the modification the verifier found)" 'rd ::/APPS/DEMO/data/info.txt "$WORK/o3" && [[ "$(cat "$WORK/o3")" == "tampered" ]]'
chk "version 1's docs folder is gone after the upgrade" '! mdir -i "$D" ::/APPS/DEMO/docs > /dev/null 2>&1'
chk "no .NEW or .OLD leftovers" '[[ -z "$(mdir -b -i "$D" ::/APPS 2>/dev/null | grep -i "\.NEW\|\.OLD")" ]]'
chk "OTHER was removed: no folder and no record" '! mdir -i "$D" ::/APPS/OTHER > /dev/null 2>&1 && ! mtype -i "$D" ::/ETC/PKG/OTHER.REC > /dev/null 2>&1'
chk "the installed record is exactly the version 2 package's header, manifest and signature" 'mcopy -i "$D" ::/ETC/PKG/DEMO.REC "$WORK/rec" 2>/dev/null && [[ $(stat -f %z "$WORK/rec") -gt 100 ]] && cmp -s "$WORK/rec" <(head -c $(stat -f %z "$WORK/rec") "$P/good2.cap")'
chk "no temporary record file is left" '! mtype -i "$D" ::/ETC/PKG/NEW.TMP > /dev/null 2>&1'
[[ $rc == 0 ]] && print "package manager test passed" || print "package manager test FAILED"
exit $rc
