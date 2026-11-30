#!/bin/zsh
# Build the signed release assets for Caldera Update in GitHub's flat layout.
#   usage: tools/make-release.sh VERSION SERIAL OUTDIR [SEEDFILE]
# Needs a finished `zsh tools/build-arm64.sh`. The signing seed is NEVER inside the repository (default: ~/.caldera-release/release.seed).
# OUTDIR gets: manifest.txt, KERNEL.BIN, and one asset per program named like its guest path with '/' replaced by '-' (BIN-ECHO.ELF).
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
VERSION="$1"; SERIAL="$2"; OUTDIR="$3"; SEED="${4:-$HOME/.caldera-release/release.seed}"
[[ -f "$SEED" ]] || { print -u2 "no signing seed at $SEED"; exit 1; }
[[ "$SEED" == "$ROOT_DIR"/* ]] && { print -u2 "refusing: the signing seed must not live inside the repository"; exit 1; }
[[ -e "$OUTDIR" ]] && { print -u2 "refusing to overwrite $OUTDIR"; exit 1; }
PROGS=($(grep -o "for prog in [^;]*" tools/make-virtio-fs-disk.sh | sed 's/for prog in //'))
ARGS=()
for p in $PROGS; do ARGS+=(--replace "/BIN/${(U)p}.ELF=build/arm64/user/$p.elf"); done
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/caldera-release.XXXXXX")"
python3 -I tools/make-update.py build "$STAGE/rel" "$VERSION" "$SERIAL" stable --key "$SEED" --kernel build/arm64/esp/EFI/CALDERA/KERNEL.BIN $ARGS
mkdir -p "$OUTDIR"
cp "$STAGE/rel/manifest.txt" "$OUTDIR/manifest.txt"
cp "$STAGE/rel/files/KERNEL.BIN" "$OUTDIR/KERNEL.BIN"
for p in $PROGS; do cp "$STAGE/rel/files/BIN/${(U)p}.ELF" "$OUTDIR/BIN-${(U)p}.ELF"; done
print "release assets in $OUTDIR: $(ls $OUTDIR | wc -l | tr -d ' ') files"
