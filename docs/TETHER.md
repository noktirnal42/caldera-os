# Tether: Caldera's secure remote shell and file transfer (the "SSH equivalent")

**Status (2026-11-30): the handshake, the record layer and a non-interactive command channel are implemented and verified in QEMU against an independent Python implementation. There is no interactive shell yet (it needs `poll` and a pty), no channel multiplexing, no file copy, no rekeying.**

## What exists
- `kernel/tether.c` / `kernel/tether.h`: the protocol as a **sans-I/O state machine** (no sockets, clock or randomness inside; the caller supplies seeds from `getrandom`). The exact wire format is in the header comment: `u16 length | body`; plaintext CLIENT_HELLO/SERVER_HELLO; HKDF-SHA-256 keys bound to the full transcript hash; ChaCha20-Poly1305 records with a per-direction 64-bit counter nonce and the length bytes as AAD; the client's user key travels only inside the encrypted channel; AUTH_FAIL is identical for every cause; ephemeral private keys are wiped as soon as the keys exist; secrets are wiped on failure and close; a direction stops at 2^32 records rather than ever reusing a nonce.
- `tetherd [-n N] [-g] [-p PORT]` and `tether [-p PORT] [-i KEY] [-y] HOST COMMAND...` (`tether -g` makes a user key): host and user keys are 32-byte Ed25519 seeds under `/ETC/TETHER/` (`HOST.KEY`, `USER.KEY`), authorised users are one hex public key per line in `/ETC/TETHER/AUTHORIZED`, known hosts are `ADDRESS:PORT KEYHEX` lines in `/ETC/TETHER/KNOWN`. An unknown host is refused unless `-y`; a **changed** host key is refused with a loud warning; both programs refuse to run when the kernel has no hardware random source (`docs/RANDOM.md`). The command channel ("exec v0", temporary until channels exist): first record `x` + command line, replies `o`+output records, `e`+exit status, then CLOSE. The server runs the command with no network or spawn rights.
- **Interactive shell** (first record `s`): `tetherd` runs `sh -i` on a pseudo-terminal; client `i` records are typed bytes (0x03 = Ctrl-C, which ends the foreground command), server `o` records are terminal output, `e` the shell's status. `tether -s HOST` is a line-based client (`~c` = Ctrl-C, `~.` = leave). Verified against the Python peer, including Ctrl-C on a 30 s sleep.
- Not done and not claimed: raw-mode terminals, window sizes, signals, port forwarding, file transfer, agent forwarding, rekeying, host names (dotted IPv4 only), `known_hosts` hashing, rate limiting, a server that handles connections concurrently.

## How it was verified
- `tests/tether_test.c` (ASan + UBSan): happy path with whole-buffer and 1-7 byte delivery; trust-on-first-use and refusal; wrong pinned key (nothing sent); unauthorised and badly signed users; low-order ephemeral key; malformed frames; replay, reordering, every single-bit flip of a record, truncation, unknown record types, reflection, nonce exhaustion, clean close, back-pressure; man-in-the-middle swaps of either ephemeral key and a replayed server hello; random garbage at every stage; and a **corrupting wire** (bit flips, drops, duplicates, swaps, truncations, injected garbage, zeroing at every frame position, 2000+ runs in the suite) where every mutated run must fail and delivered data must always equal what was sent.
- `tools/tether_check_kat.py`: a deterministic transcript is replayed with Python `cryptography` (X25519, Ed25519, HKDF, ChaCha20-Poly1305); every byte of the wire format is checked.
- `tools/test-tether.sh`: boots the guest; a **Python implementation of both roles** (`tools/tether_peer.py`) connects to the guest `tetherd` (wrong pinned key, unauthorised user, a command, a file relayed byte-exactly) and the guest `tether` connects to Python servers (first use, remembered key, changed key refused, user refused, unknown host refused).
- Mutation checks (each broke the code on purpose and a test failed): host signature unchecked, unauthorised users admitted, user signature unchecked, pinned key not compared, receive counter not advanced, low-order point accepted, transcript hash without the server hello (found a real test gap, now covered), ephemeral key kept.
- Not independently audited. Not verified on real hardware or VirtualBox.

Tether is deliberately **not** OpenSSH-compatible: a new, small protocol is easier to implement correctly and audit than the SSH family, and it lets Caldera design for its own capability model. (Interoperating with OpenSSH, if wanted later, would be a separate compatibility server.)

## Goals
- Encrypted, authenticated, forward-secret remote shell, command execution and file copy over TCP (default port 2222).
- Public-key authentication only by default; passwords are off unless an administrator enables them.
- Small enough to read in an afternoon; no negotiation of weak algorithms (one suite, versioned).
- Works on the sockets already in the kernel; the server (`tetherd`) needs `listen`/`accept` (done) and a way to wait on a socket and a pty at once (**`poll` is missing**), plus a pty/terminal device (**missing**).

## Suite v1 (all permissive, all well specified)
| Job | Algorithm | Notes |
|---|---|---|
| Key exchange | X25519 (RFC 7748) | ephemeral on both sides → forward secrecy |
| Identity / signatures | Ed25519 (RFC 8032) | host keys and user keys; the same code verifies update signatures |
| Transport | ChaCha20-Poly1305 (RFC 8439) | one AEAD key per direction, 64-bit counters as nonces |
| Hash / KDF / MAC | SHA-256, HKDF, HMAC (RFC 5869, 2104) | transcript hash binds both identities |

## Handshake sketch
1. Client → server: `hello(version, client_ephemeral_pub)`.
2. Server → client: `hello(version, server_ephemeral_pub)` + `host_pub` + `Ed25519(host_key, transcript_hash)`.
3. Both derive `k_c2s`, `k_s2c` from `HKDF(X25519 shared, transcript_hash)`. Everything after this is AEAD frames.
4. Client proves the user key: `Ed25519(user_key, session_id)`. The server checks `/ETC/TETHER/AUTHORIZED` (public keys, one per line, with optional restrictions).
5. Channels (shell with pty, exec, file transfer) are multiplexed over the one connection; flow control per channel.
First connection to a host records its key in `~/.tether/known_hosts` (trust on first use, with a loud warning on change).

## Implementation plan
1. **Crypto library** (`kernel/crypto/` or `user/crypto/`, sans-I/O, tested against the RFC vectors and with independent oracles such as the host's OpenSSL/Python): SHA-256 → HMAC/HKDF → ChaCha20-Poly1305 → X25519 → Ed25519. *SHA-256 is first because updates need it.*
2. Wire format and a pure state machine for the handshake (host-tested, fuzzed, with a deliberately-corrupting peer).
3. `tether` client and `tetherd` server on the socket calls; file copy `tether-cp` after the shell works.
4. Prerequisites in the kernel: `poll`, a pty pair, signals (Ctrl-C) (**still missing**), and a random-number source (**done**: virtio-rng, never a weak fallback; `docs/RANDOM.md`).
