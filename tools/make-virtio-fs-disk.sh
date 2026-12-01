#!/bin/zsh
# Host-only: build build/arm64/virtio-fs.img, a 48 MiB GPT disk whose one partition is FAT32 (512-byte clusters)
# holding the fixture tree from tests/fat_fixture.py. The kernel's filesystem test mounts it through virtio-blk.
# Refuses to overwrite an existing image. Needs mtools.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="${1:-build/arm64/virtio-fs.img}"
[[ -e "$OUT" ]] && { print "exists: $OUT (delete it to rebuild)"; exit 0; }
command -v mformat >/dev/null || { print -u2 "mtools is required"; exit 1; }
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-fsdisk.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
python3 -I tests/fat_fixture.py tree "$WORK"
read OFFSET SIZE < <(python3 -I tools/make_gpt.py "$OUT" 48)
mformat -i "$OUT@@$OFFSET" -F -c 1 -T $(( SIZE / 512 )) -v CALDERAFS ::
for entry in "$WORK"/tree/*; do mcopy -i "$OUT@@$OFFSET" -s -m "$entry" ::/; done
mmd -i "$OUT@@$OFFSET" ::/BIN
for prog in init hello evil spin echo cat ls wc mkdir rm cp grep head pwd tail sort uniq touch mv tee find tr cut seq basename dirname sed sleep uptime diff nc host fetch httpd update random tether tetherd date ntp tz gdemo gbar term files edit settings calc mon shot view ping6 ps sysinfo pkg install setup launch sh; do
  [[ -f build/arm64/user/$prog.elf ]] && mcopy -i "$OUT@@$OFFSET" -o build/arm64/user/$prog.elf ::/BIN/${(U)prog}.ELF
done
mmd -i "$OUT@@$OFFSET" ::/ETC
mcopy -i "$OUT@@$OFFSET" -o user/etc/test.sh ::/ETC/TEST.SH
# time zones: compiled tz database files under /ETC/ZONEINFO (tools/zones.txt), and the default zone
mkdir -p "$WORK/zoneinfo" && python3 -I tools/make-zoneinfo.py "$WORK/zoneinfo" > /dev/null
mcopy -i "$OUT@@$OFFSET" -s -m "$WORK/zoneinfo" ::/ETC/
print "UTC" > "$WORK/tz"; mcopy -i "$OUT@@$OFFSET" -o "$WORK/tz" ::/ETC/TZ
print "created $OUT (partition at byte $OFFSET)"
