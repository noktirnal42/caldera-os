#!/bin/zsh
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
mkdir -p build/tests
clang -std=c11 -Wall -Wextra -Werror tests/arm64_memory_test.c kernel/arch/aarch64/memory.c -o build/tests/arm64_memory_test
build/tests/arm64_memory_test
clang -std=c11 -Wall -Wextra -Werror tests/arm64_framebuffer_test.c kernel/arch/aarch64/framebuffer.c -o build/tests/arm64_framebuffer_test
build/tests/arm64_framebuffer_test
clang -std=c11 -Wall -Wextra -Werror tests/ipc_test.c kernel/ipc.c kernel/lock.c -o build/tests/ipc_test
build/tests/ipc_test
clang -std=c11 -Wall -Wextra -Werror tests/exception_test.c kernel/arch/aarch64/exception.c -o build/tests/exception_test
build/tests/exception_test
clang -std=c11 -Wall -Wextra -Werror tests/pmm_test.c kernel/arch/aarch64/pmm.c kernel/lock.c -o build/tests/pmm_test
build/tests/pmm_test
clang -std=c11 -Wall -Wextra -Werror tests/pagetable_test.c kernel/arch/aarch64/pagetable.c -o build/tests/pagetable_test
build/tests/pagetable_test
clang -std=c11 -Wall -Wextra -Werror tests/heap_test.c kernel/arch/aarch64/heap.c kernel/arch/aarch64/pmm.c kernel/lock.c -o build/tests/heap_test
build/tests/heap_test
clang -std=c11 -Wall -Wextra -Werror tests/sched_policy_test.c kernel/arch/aarch64/sched_policy.c -o build/tests/sched_policy_test
build/tests/sched_policy_test
clang -std=c11 -Wall -Wextra -Werror tests/lock_test.c kernel/lock.c -o build/tests/lock_test
build/tests/lock_test
clang -std=c11 -Wall -Wextra -Werror tests/lock_balance_test.c kernel/arch/aarch64/heap.c kernel/arch/aarch64/pmm.c kernel/ipc.c kernel/lock.c -o build/tests/lock_balance_test
build/tests/lock_balance_test
clang -std=c11 -Wall -Wextra -Werror -Wno-gnu-statement-expression tests/process_test.c kernel/elf.c kernel/vfs.c kernel/tty.c kernel/path.c kernel/arch/aarch64/process.c kernel/arch/aarch64/pagetable.c kernel/arch/aarch64/pmm.c kernel/ipc.c kernel/lock.c -o build/tests/process_test
build/tests/process_test
clang -std=c11 -Wall -Wextra -Werror tests/virtio_blk_test.c kernel/arch/aarch64/virtio_blk.c kernel/arch/aarch64/virtio.c kernel/arch/aarch64/pmm.c kernel/lock.c -o build/tests/virtio_blk_test
build/tests/virtio_blk_test
clang -std=c11 -Wall -Wextra -Werror tests/gpt_test.c kernel/gpt.c kernel/blockdev.c -o build/tests/gpt_test
build/tests/gpt_test
zsh tools/test-fat.sh
python3 -I tools/check-docs.py
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/termgrid_test.c user/termgrid.c -o build/tests/termgrid_test
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/fmodel_test.c user/fmodel.c -o build/tests/fmodel_test
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/smodel_test.c user/smodel.c -o build/tests/smodel_test
python3 -I tools/gen_calc_vectors.py build/calc_vectors.txt 6000 5
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/cmodel_test.c user/cmodel.c -o build/tests/cmodel_test
build/tests/cmodel_test build/calc_vectors.txt
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/mmodel_test.c user/mmodel.c -o build/tests/mmodel_test
python3 -I tools/gen_inflate_vectors.py build/inflate_vectors.txt 500 1
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/inflate_test.c user/inflate.c -o build/tests/inflate_test
build/tests/inflate_test build/inflate_vectors.txt
python3 -I tools/gen_pkg_vectors.py build/pkg_vectors.txt 3000 1
clang -std=c11 -Wall -Wextra -Werror -Wno-parentheses -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/pkg_test.c kernel/pkg.c -o build/tests/pkg_test
build/tests/pkg_test build/pkg_vectors.txt
zsh tools/test-install-host.sh
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 -I kernel -I user tests/imodel_test.c user/imodel.c -o build/tests/imodel_test
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/sumodel_test.c user/sumodel.c -o build/tests/sumodel_test
build/tests/sumodel_test
build/tests/imodel_test
mkdir -p build/pngc && python3 -I tools/gen_png_corpus.py build/pngc 3 > /dev/null
clang -std=c11 -Wall -Wextra -Werror -Wno-unused-variable -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/pngr_test.c user/pngr.c user/inflate.c -o build/tests/pngr_test
build/tests/pngr_test build/pngc
mkdir -p build/pngw && clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/pngw_test.c user/pngw.c -o build/tests/pngw_test && build/tests/pngw_test build/pngw > /dev/null && python3 -I tools/verify_png.py build/pngw build/pngw/manifest.txt
build/tests/mmodel_test
build/tests/smodel_test
python3 -I tools/gen_edit_vectors.py build/edit_vectors.txt 600 3
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 tests/emodel_test.c user/emodel.c -o build/tests/emodel_test
build/tests/emodel_test build/edit_vectors.txt
build/tests/fmodel_test
build/tests/termgrid_test
clang -std=c11 -Wall -Wextra -Werror -Wno-unused-function tests/net_test.c kernel/net.c kernel/net6.c -o build/tests/net_test
build/tests/net_test
clang -std=c11 -Wall -Wextra -Werror tests/virtio_net_test.c kernel/arch/aarch64/virtio_net.c kernel/arch/aarch64/virtio.c kernel/arch/aarch64/pmm.c kernel/lock.c -o build/tests/virtio_net_test
build/tests/virtio_net_test
clang -std=c11 -Wall -Wextra -Werror tests/http_test.c kernel/http.c -o build/tests/http_test
build/tests/http_test
clang -std=c11 -Wall -Wextra -Werror tests/elf_test.c kernel/elf.c -o build/tests/elf_test
build/tests/elf_test
clang -std=c11 -Wall -Wextra -Werror tests/vfs_test.c kernel/vfs.c kernel/tty.c -o build/tests/vfs_test
build/tests/vfs_test
clang -std=c11 -Wall -Wextra -Werror tests/path_test.c kernel/path.c -o build/tests/path_test
build/tests/path_test
clang -std=c11 -Wall -Wextra -Werror tests/tty_test.c kernel/tty.c -o build/tests/tty_test
build/tests/tty_test
clang -std=c11 -Wall -Wextra -Werror tests/sha256_test.c kernel/crypto/sha256.c -o build/tests/sha256_test
build/tests/sha256_test > build/tests/sha256.out
tail -1 build/tests/sha256.out
python3 -I - <<'PY'
import hashlib
buf = bytes((i * 131 + 17) & 255 for i in range(300))
bad = [l for l in open("build/tests/sha256.out") if l.startswith("len ") and hashlib.sha256(buf[:int(l.split()[1])]).hexdigest() != l.split()[2]]
assert not bad, bad
print("sha256 agrees with Python hashlib on", sum(1 for l in open("build/tests/sha256.out") if l.startswith("len ")), "lengths")
PY
clang -std=c11 -Wall -Wextra -Werror tests/manifest_test.c kernel/update_manifest.c -o build/tests/manifest_test
build/tests/manifest_test
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 -I kernel tests/trust_test.c kernel/update_trust.c kernel/crypto/ed25519.c kernel/crypto/sha512.c -o build/tests/trust_test
build/tests/trust_test
clang -std=c11 -Wall -Wextra -Werror tests/chacha_test.c kernel/crypto/chacha20poly1305.c -o build/tests/chacha_test
build/tests/chacha_test > build/tests/chacha.out
tail -1 build/tests/chacha.out
python3 -I - <<'PY'
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
key = bytes((i * 7 + 3) & 255 for i in range(32)); nonce = bytes((i * 5 + 1) & 255 for i in range(12))
buf = bytes((i * 13 + 5) & 255 for i in range(300)); aad = bytes((i * 3 + 9) & 255 for i in range(40))
n = 0
for l in open("build/tests/chacha.out"):
    if l.startswith("aead "):
        _, ln, al, ct, tag = l.split(); ln = int(ln); al = int(al)
        want = ChaCha20Poly1305(key).encrypt(nonce, buf[:ln], aad[:al])
        assert want == (bytes.fromhex(ct) if ct != "-" else b"") + bytes.fromhex(tag), (ln, al)
        n += 1
print("chacha20-poly1305 agrees with Python cryptography on", n, "cases")
PY
clang -std=c11 -Wall -Wextra -Werror tests/x25519_test.c kernel/crypto/x25519.c -o build/tests/x25519_test
build/tests/x25519_test > build/tests/x25519.out
tail -1 build/tests/x25519.out
python3 -I - <<'PY'
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey
from cryptography.hazmat.primitives import serialization as S
peer = X25519PrivateKey.from_private_bytes(bytes((i * 29 + 11) & 255 for i in range(32))).public_key()
n = 0
for l in open("build/tests/x25519.out"):
    t = l.split()
    if len(t) == 4 and t[0] == "x25519":
        k = X25519PrivateKey.from_private_bytes(bytes.fromhex(t[1]))
        assert k.public_key().public_bytes(S.Encoding.Raw, S.PublicFormat.Raw).hex() == t[2] and k.exchange(peer).hex() == t[3], t
        n += 1
print("x25519 agrees with Python cryptography on", n, "key pairs")
PY
clang -std=c11 -Wall -Wextra -Werror tests/sha512_test.c kernel/crypto/sha512.c -o build/tests/sha512_test
build/tests/sha512_test > build/tests/sha512.out
tail -1 build/tests/sha512.out
clang -std=c11 -Wall -Wextra -Werror tests/ed25519_test.c kernel/crypto/ed25519.c kernel/crypto/sha512.c -o build/tests/ed25519_test
build/tests/ed25519_test > build/tests/ed25519.out
tail -1 build/tests/ed25519.out
python3 -I - <<'PY'
import hashlib
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives import serialization as S
buf = bytes((i * 131 + 17) & 255 for i in range(400))
for l in open("build/tests/sha512.out"):
    if l.startswith("len "): _, k, h = l.split(); assert hashlib.sha512(buf[:int(k)]).hexdigest() == h
n = 0
for l in open("build/tests/ed25519.out"):
    t = l.split()
    if len(t) == 4 and t[0] == "ed25519":
        k = int(t[1]); seed = bytes((i * 11 + k * 17 + 3) & 255 for i in range(32)); msg = bytes((i * 7 + k) & 255 for i in range(k * 8))
        key = Ed25519PrivateKey.from_private_bytes(seed)
        assert key.public_key().public_bytes(S.Encoding.Raw, S.PublicFormat.Raw).hex() == t[2] and key.sign(msg).hex() == t[3], k
        n += 1
print("sha512 agrees with hashlib; ed25519 agrees with Python cryptography on", n, "keys/signatures")
PY
SAN=(-fsanitize=address,undefined -fno-sanitize-recover=all -g -O1)
clang -std=c11 -Wall -Wextra -Werror $SAN tests/random_test.c kernel/random.c kernel/crypto/sha256.c kernel/crypto/chacha20poly1305.c -o build/tests/random_test
build/tests/random_test > build/tests/random.out
tail -1 build/tests/random.out
python3 -I - <<'PY'
import hashlib
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms
key = bytes(32); counter = 0
def add(data):
    global key
    key = hashlib.sha256(b"caldera-rng-v1" + key + data).digest()
add(b"abc"); add(bytes((i * 3 + 1) & 255 for i in range(64)))
n = 0
for l in open("build/tests/random.out"):
    t = l.split()
    if t and t[0] == "kat":
        ln = int(t[1]); nonce = bytes(4) + counter.to_bytes(8, "little"); counter += 1
        ks = Cipher(algorithms.ChaCha20(key, bytes(4) + nonce), mode=None).encryptor().update(bytes(32 + ln))
        key = ks[:32]; assert (t[2] if len(t) > 2 else "") == ks[32:].hex(), ln; n += 1
print("random generator agrees with an independent Python model on", n, "reads")
PY
clang -std=c11 -Wall -Wextra -Werror $SAN tests/virtio_rng_test.c kernel/arch/aarch64/virtio_rng.c kernel/arch/aarch64/virtio.c kernel/arch/aarch64/pmm.c kernel/lock.c -o build/tests/virtio_rng_test
build/tests/virtio_rng_test
clang -std=c11 -Wall -Wextra -Werror $SAN tests/tether_test.c kernel/tether.c kernel/crypto/x25519.c kernel/crypto/ed25519.c kernel/crypto/sha512.c kernel/crypto/sha256.c kernel/crypto/hkdf.c kernel/crypto/chacha20poly1305.c -o build/tests/tether_test
TETHER_FUZZ_ITERS="${TETHER_FUZZ_ITERS:-2000}" build/tests/tether_test > build/tests/tether.out
grep -v "^kat" build/tests/tether.out
python3 -I tools/tether_check_kat.py build/tests/tether.out
python3 -I tools/gen_crypto_vectors.py build/tests/crypto-vectors.txt
clang -std=c11 -Wall -Wextra -Werror $SAN tests/ecdsa_test.c kernel/crypto/ecdsa.c kernel/crypto/bignum.c kernel/crypto/sha256.c kernel/crypto/sha512.c -o build/tests/ecdsa_test
build/tests/ecdsa_test build/tests/crypto-vectors.txt
python3 -I tools/gen_x509_vectors.py build/tests/x509-vectors.txt
clang -std=c11 -Wall -Wextra -Werror $SAN -I kernel tests/x509_test.c kernel/x509.c kernel/crypto/ecdsa.c kernel/crypto/bignum.c kernel/crypto/sha256.c kernel/crypto/sha512.c -o build/tests/x509_test
build/tests/x509_test build/tests/x509-vectors.txt
if command -v openssl >/dev/null; then
clang -std=c11 -Wall -Wextra -Werror -D_DEFAULT_SOURCE $SAN -I kernel tests/tls_host_client.c kernel/tls.c kernel/x509.c kernel/crypto/x25519.c kernel/crypto/hkdf.c kernel/crypto/sha256.c kernel/crypto/sha512.c kernel/crypto/chacha20poly1305.c kernel/crypto/ecdsa.c kernel/crypto/bignum.c -o build/tests/tls_host_client
python3 -I tools/test-tls.py build/tests/tls_host_client 25 | tail -8
fi
clang -std=c11 -Wall -Wextra -Werror $SAN tests/wm_test.c kernel/gfx/wm.c -o build/tests/wm_test
build/tests/wm_test
clang -std=c11 -Wall -Wextra -Werror $SAN tests/input_test.c kernel/input_core.c -o build/tests/input_test
build/tests/input_test
clang -std=c11 -Wall -Wextra -Werror $SAN tests/virtio_input_test.c kernel/arch/aarch64/virtio_input.c kernel/arch/aarch64/virtio.c kernel/arch/aarch64/pmm.c kernel/lock.c -o build/tests/virtio_input_test
build/tests/virtio_input_test
clang -std=c11 -Wall -Wextra -Werror $SAN tests/compositor_test.c kernel/gfx/compositor.c kernel/gfx/winsrv.c kernel/gfx/desktop.c kernel/gfx/gfx.c kernel/gfx/wallpaper.c kernel/gfx/wm.c kernel/input_core.c -o build/tests/compositor_test
clang -std=c11 -Wall -Wextra -Werror $SAN tests/winsrv_test.c kernel/gfx/winsrv.c -o build/tests/winsrv_test
clang -std=c11 -Wall -Wextra -Werror $SAN -I kernel tests/gui_test.c user/gui.c kernel/gfx/gfx.c -o build/tests/gui_test
build/tests/gui_test
clang -std=c11 -Wall -Wextra -Werror $SAN tests/usb_hid_test.c kernel/usb_hid.c kernel/input_core.c -o build/tests/usb_hid_test
build/tests/usb_hid_test
python3 -I tools/gen_net6_script.py build/tests/net6-script.txt
clang -std=c11 -Wall -Wextra -Werror $SAN tests/net6_test.c kernel/net.c kernel/net6.c -o build/tests/net6_test
build/tests/net6_test build/tests/net6-script.txt
python3 -I tools/gen_ipv6_vectors.py build/tests/ipv6-vectors.txt
clang -std=c11 -Wall -Wextra -Werror $SAN tests/ipv6addr_test.c -o build/tests/ipv6addr_test
build/tests/ipv6addr_test build/tests/ipv6-vectors.txt
build/tests/winsrv_test
build/tests/compositor_test
clang -std=c11 -Wall -Wextra -Werror tests/bootcfg_test.c kernel/bootcfg.c -o build/tests/bootcfg_test_plain
clang -std=c11 -Wall -Wextra -Werror $SAN tests/bootcfg_test.c kernel/bootcfg.c -o build/tests/bootcfg_test
build/tests/bootcfg_test
python3 -I tools/gen_clock_vectors.py build/tests/clock-vectors.txt
clang -std=c11 -Wall -Wextra -Werror $SAN tests/clock_test.c kernel/timeutil.c kernel/clock_core.c kernel/leap.c kernel/sntp.c -o build/tests/clock_test
build/tests/clock_test build/tests/clock-vectors.txt
python3 -I tools/gen_tz_vectors.py build/tests/zoneinfo
clang -std=c11 -Wall -Wextra -Werror $SAN tests/tz_test.c kernel/tz.c -o build/tests/tz_test
build/tests/tz_test build/tests/zoneinfo
python3 -I tools/gen_ntpauth_vectors.py build/tests/ntpauth-vectors.txt
clang -std=c11 -Wall -Wextra -Werror $SAN -I kernel tests/ntpauth_test.c kernel/ntp_auth.c kernel/sntp.c kernel/crypto/sha256.c kernel/crypto/sha512.c -o build/tests/ntpauth_test
build/tests/ntpauth_test build/tests/ntpauth-vectors.txt
clang -std=c11 -Wall -Wextra -Werror $SAN tests/acpi_test.c kernel/acpi.c -o build/tests/acpi_test
build/tests/acpi_test
if command -v dtc >/dev/null && command -v qemu-system-aarch64 >/dev/null; then
clang -std=c11 -Wall -Wextra -Werror $SAN tests/fdt_test.c kernel/fdt.c -o build/tests/fdt_test
mkdir -p build/tests/dtb
for hm in on off; do
  qemu-system-aarch64 -machine virt,gic-version=2,highmem=$hm,dumpdtb=build/tests/dtb/virt-$hm.dtb -cpu cortex-a72 -m 512M -display none 2>/dev/null
  REG=$(dtc -I dtb -O dts build/tests/dtb/virt-$hm.dtb 2>/dev/null | python3 -I -c "
import re,sys
t=sys.stdin.read(); m=re.search(r'pcie@[0-9a-f]+ \{.*?reg = <(\S+) (\S+) (\S+) (\S+)>', t, re.S); v=[int(x,16) for x in m.groups()]
print(hex(v[0]<<32|v[1]), hex(v[2]<<32|v[3]))")
  build/tests/fdt_test build/tests/dtb/virt-$hm.dtb ${=REG}
done
fi
clang -std=c11 -Wall -Wextra -Werror $SAN tests/platform_test.c kernel/acpi.c kernel/fdt.c -o build/tests/platform_test
if command -v dtc >/dev/null && command -v qemu-system-aarch64 >/dev/null; then
ARGS=()
for gv in 2 3; do for smp in 1 4; do
  qemu-system-aarch64 -machine virt,gic-version=$gv,dumpdtb=build/tests/dtb/gic$gv-$smp.dtb -smp $smp -cpu cortex-a72 -m 512M -display none 2>/dev/null
  PLAT=$(dtc -I dtb -O dts build/tests/dtb/gic$gv-$smp.dtb 2>/dev/null | python3 -I -c "
import re,sys
t=sys.stdin.read(); g=re.search(r'intc@[0-9a-f]+ \\{.*?reg = <([^>]*)>', t, re.S); v=[int(x,16) for x in g.group(1).split()]
u=re.search(r'pl011@[0-9a-f]+ \\{.*?reg = <(\\S+) (\\S+) ', t, re.S); tm=re.search(r'timer \\{\\s*interrupts = <([^>]*)>', t); it=[int(x,16) for x in tm.group(1).split()]
m2=re.search(r'v2m@[0-9a-f]+ \\{.*?reg = <(\\S+) (\\S+) ', t, re.S); me=re.search(r'psci \\{.*?method = \"(\\w+)\"', t, re.S)
print($gv, hex(v[0]<<32|v[1]), hex(v[4]<<32|v[5]), hex(int(u.group(1),16)<<32|int(u.group(2),16)), 16+it[4], hex(v[7]) if $gv == 3 else 0, 32+int(re.search(r'pl011@[0-9a-f]+ \\{.*?interrupts = <\\S+ (\\S+) ', t, re.S).group(1),16), hex(int(m2.group(1),16)<<32|int(m2.group(2),16)) if m2 else 0, {'hvc':2,'smc':1}.get(me.group(1),0) if me else 0, t.count('device_type = \"cpu\"'))")
  ARGS+=(build/tests/dtb/gic$gv-$smp.dtb ${=PLAT})
done; done
build/tests/platform_test $ARGS
else build/tests/platform_test; fi
clang -std=c11 -Wall -Wextra -Werror tests/gfx_test.c kernel/gfx/gfx.c kernel/gfx/desktop.c kernel/gfx/wallpaper.c kernel/gfx/wm.c -o build/tests/gfx_test
build/tests/gfx_test
clang -std=c11 -Wall -Wextra -Werror tests/hkdf_test.c kernel/crypto/hkdf.c kernel/crypto/sha256.c -o build/tests/hkdf_test
build/tests/hkdf_test > build/tests/hkdf.out
tail -1 build/tests/hkdf.out
python3 -I - <<'PY'
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from cryptography.hazmat.primitives import hashes
n = 0
for l in open("build/tests/hkdf.out"):
    t = l.split()
    if len(t) == 7 and t[0] == "hkdf":
        k, ikl, sal, infl, ol = map(int, t[1:6])
        ik = bytes((i * 7 + k) & 255 for i in range(ikl)); sa = bytes((i * 3 + k) & 255 for i in range(sal)) or None; inf = bytes((i * 5 + k) & 255 for i in range(infl))
        assert HKDF(algorithm=hashes.SHA256(), length=ol, salt=sa, info=inf).derive(ik).hex() == t[6], k
        n += 1
print("hkdf agrees with Python cryptography on", n, "cases")
PY
