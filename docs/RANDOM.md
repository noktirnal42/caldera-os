# Random numbers in Caldera

**Status: implemented and verified in QEMU ARM64 (virtio-rng) and in host tests. Not verified on real hardware (there is no hardware RNG driver yet).**

## Rules
1. Keys, nonces that must be unpredictable, challenges and anything an attacker must not guess come **only** from `getrandom` *without* `CALDERA_GRND_WEAK`.
2. The kernel generator is **seeded only from a strong source**: today that is the host's `virtio-rng` device. Timer jitter is mixed in as extra input but **never** counts as a seed.
3. With no strong source, `getrandom` fails with `CALDERA_E_NORANDOM` (-21). Nothing silently falls back. The boot log says which case it is:
   - `random source ready: virtio-rng hardware seed ...`
   - `random source NOT SEEDED: ...` (then no key may be generated; `tether`, TLS and updates must refuse to start).
4. `CALDERA_GRND_WEAK` exists for non-secret uses (hash-table seeds, tests). Code review rule: a `GRND_WEAK` in key-handling code is a bug.

## Design
- `kernel/random.c`: a ChaCha20 "fast key erasure" generator. `caldera_rng_add` sets `key = SHA-256("caldera-rng-v1" || key || data)`. Each read runs one ChaCha20 stream under the key, uses the first 32 bytes as the *next* key and the rest as output, so the key that produced an output is gone (forward secrecy against a later kernel memory read). At most 256 bytes per read. Strong input needs ≥ 32 bytes before the generator counts as seeded; weak input of any size does not.
- `kernel/arch/aarch64/virtio_rng.c`: the virtio-rng driver (device id 4). One request in flight; the device writes into a DMA page that is wiped as soon as the bytes are copied. A device that claims more bytes than it was given, or a caller buffer that is too small, is rejected and nothing is copied.
- `kernel/arch/aarch64/rng_kernel.c`: probes the virtio-mmio slots, takes 64 bytes (2 s limit), rejects a constant-byte answer (a broken or hostile device), seeds, and shuts the device down. Each `getrandom` also mixes in the counter as weak input.
- Syscall `CALDERA_SYS_GETRANDOM = 34 (buf, len, flags)`: up to 256 bytes, returns the count. `E_FAULT` for a bad pointer (checked before any randomness is consumed), `E_INVAL` for `len > 256` or unknown flags, `E_NORANDOM` as above. The kernel stack copy is wiped after use.
- `random [-w] [N]` prints N bytes as hex (a utility for scripts and tests).

## Honest limits
- **The seed is as trustworthy as the host.** Under QEMU, `virtio-rng` reads the host's `/dev/urandom`; a malicious hypervisor could supply predictable bytes. This is true of every guest OS. The 64-byte seed is mixed with jitter so it cannot be *worse* than either, but the trust assumption stays.
- **Seeded once, at boot.** There is no periodic reseed yet (the forward-secure ratchet continues from the seed); reseeding from virtio-rng and from interrupt timing is future work.
- **No hardware RNG on real ARM64 boards** (`FEAT_RNG` / `RNDR`, TRNG blocks) yet; when real hardware targets arrive each gets its own strong-source driver.
- The jitter source is deliberately weak and unaudited; it is a belt-and-braces extra, not a fallback.
- Statistical tests in `tests/random_test.c` catch gross bugs; they do not prove randomness. The generator's correctness is checked against an independent Python model of the same construction.

## Testing
- `tests/random_test.c`: refusal when unseeded, weak input never seeds, empty input ignored, limits, forward secrecy, determinism, bit/byte statistics over 1 MiB, and known answers verified in Python (`tools/test-arm64-memory.sh`).
- `tests/virtio_rng_test.c`: a simulated device including partial fills, stalls, over-claiming lengths and wrong device ids, with ASan/UBSan.
- Guest: `user/init.c` checks the syscall's errors and plausibility and the `random` utility; `tools/test-rng.sh` boots with and without the device and checks that the second case refuses.
