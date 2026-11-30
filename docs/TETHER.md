# Tether: Caldera's secure remote shell and file transfer (the "SSH equivalent")

**Status: design plus crypto groundwork. No network protocol is implemented yet.**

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
4. Prerequisites in the kernel: `poll`, a pty pair, signals (Ctrl-C), a random-number source (virtio-rng + timer jitter fallback; **never ship with a weak RNG**).
