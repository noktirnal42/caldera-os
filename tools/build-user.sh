#!/bin/zsh
# Build the user programs as static ELF64 AArch64 executables. kernel/arch/aarch64/user_blobs.S embeds some of them in the
# kernel image for the tests; others are copied to the FAT disk and loaded from there.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
LLVM_BIN="${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}"
CC="$LLVM_BIN/clang"
OUT="$ROOT_DIR/build/arm64/user"
mkdir -p "$OUT"
"$CC" -target aarch64-none-elf -c user/crt0.S -o "$OUT/crt0.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/libc.c -o "$OUT/libc.o"
# programs that link extra freestanding modules from kernel/
typeset -A EXTRA
TETHER_OBJS="$OUT/sha256.o $OUT/sha512.o $OUT/ed25519.o $OUT/x25519.o $OUT/hkdf.o $OUT/chacha20poly1305.o $OUT/tethercore.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/pkg.c -o "$OUT/pkgcore.o"
EXTRA[pkg]="$OUT/pkgcore.o $OUT/sha256.o $OUT/update_trust.o $OUT/update_manifest.o $OUT/sha512.o $OUT/ed25519.o"
EXTRA[update]="$OUT/sha256.o $OUT/update_manifest.o $OUT/update_trust.o $OUT/sha512.o $OUT/ed25519.o"
for m in sha512 ed25519 x25519 hkdf chacha20poly1305; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/crypto/$m.c -o "$OUT/$m.o"; done
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/crypto/sha256.c -o "$OUT/sha256.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/update_manifest.c -o "$OUT/update_manifest.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/update_trust.c -o "$OUT/update_trust.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/tether.c -o "$OUT/tethercore.o"
for m in ecdsa bignum; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/crypto/$m.c -o "$OUT/$m.o"; done
for m in tls x509; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/$m.c -o "$OUT/${m}core.o"; done
EXTRA[fetch]="$OUT/tlscore.o $OUT/x509core.o $OUT/ecdsa.o $OUT/bignum.o $OUT/x25519.o $OUT/hkdf.o $OUT/chacha20poly1305.o $OUT/sha256.o $OUT/sha512.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/timeutil.c -o "$OUT/timeutil.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/sntp.c -o "$OUT/sntp.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/gfx/gfx.c -o "$OUT/gfxcore.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/gui.c -o "$OUT/guilib.o"
EXTRA[gdemo]="$OUT/gfxcore.o $OUT/guilib.o"
EXTRA[gbar]="$OUT/gfxcore.o $OUT/guilib.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/termgrid.c -o "$OUT/termgrid.o"
EXTRA[term]="$OUT/gfxcore.o $OUT/guilib.o $OUT/termgrid.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/fmodel.c -o "$OUT/fmodel.o"
EXTRA[files]="$OUT/gfxcore.o $OUT/guilib.o $OUT/fmodel.o $OUT/timeutil.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/emodel.c -o "$OUT/emodel.o"
EXTRA[edit]="$OUT/gfxcore.o $OUT/guilib.o $OUT/emodel.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/smodel.c -o "$OUT/smodel.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/imodel.c -o "$OUT/imodel.o"
EXTRA[install]="$OUT/gfxcore.o $OUT/guilib.o $OUT/imodel.o $OUT/fmodel.o"
EXTRA[settings]="$OUT/gfxcore.o $OUT/guilib.o $OUT/smodel.o $OUT/fmodel.o $OUT/timeutil.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/cmodel.c -o "$OUT/cmodel.o"
EXTRA[calc]="$OUT/gfxcore.o $OUT/guilib.o $OUT/cmodel.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/mmodel.c -o "$OUT/mmodel.o"
EXTRA[mon]="$OUT/gfxcore.o $OUT/guilib.o $OUT/mmodel.o $OUT/smodel.o $OUT/fmodel.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/pngw.c -o "$OUT/pngw.o"
EXTRA[shot]="$OUT/pngw.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/inflate.c -o "$OUT/inflate.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -I user -c user/pngr.c -o "$OUT/pngr.o"
EXTRA[view]="$OUT/gfxcore.o $OUT/guilib.o $OUT/pngr.o $OUT/inflate.o"
EXTRA[date]="$OUT/timeutil.o"
EXTRA[ls]="$OUT/timeutil.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic -Wall -Wextra -Werror -I kernel -c kernel/ntp_auth.c -o "$OUT/ntp_auth.o"
EXTRA[ntp]="$OUT/sntp.o $OUT/ntp_auth.o $OUT/sha256.o $OUT/sha512.o"
EXTRA[tether]="$TETHER_OBJS"
EXTRA[tetherd]="$TETHER_OBJS"
for prog in ping ipcecho echo evil isolate spin hello init cat ls wc mkdir rm cp grep head pwd tail sort uniq touch mv tee find tr cut seq basename dirname sed sleep uptime diff nc host fetch httpd update random tether tetherd date ntp tz gdemo gbar term files edit settings calc mon shot view ping6 ps sysinfo pkg install sh; do
  "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -fno-pic \
        -Wall -Wextra -Werror -Wframe-larger-than=5000 -I kernel -I user -c "user/$prog.c" -o "$OUT/$prog.o"
  ld.lld -m aarch64elf -nostdlib -z max-page-size=4096 -z common-page-size=4096 -T user/user.ld "$OUT/crt0.o" "$OUT/$prog.o" "$OUT/libc.o" ${=EXTRA[$prog]:-} -o "$OUT/$prog.elf"
done
