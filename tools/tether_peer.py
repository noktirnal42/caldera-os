#!/usr/bin/env python3
"""An independent implementation of Tether v1 (docs/TETHER.md, kernel/tether.h) in Python, for interoperability tests against the C
implementation in the guest. It plays both roles. It is a test tool, not part of the OS.

  tether_peer.py genkey FILE                      write a random 32-byte Ed25519 seed, print the public key (hex)
  tether_peer.py client PORT HOSTPUB USERSEED     (phase A) talk to a guest tetherd on 127.0.0.1:PORT and check its behaviour
  tether_peer.py servers USERPUB                  (phase B) host servers on 18084-18086 for the guest's `tether` client
"""
import hashlib, os, socket, sys, threading, time
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from cryptography.hazmat.primitives import hashes, serialization as S
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.exceptions import InvalidSignature

RAW, PUB = S.Encoding.Raw, S.PublicFormat.Raw
HOST_CTX, USER_CTX = b"Tether v1 host\x00", b"Tether v1 user\x00"

def pubhex(seed): return Ed25519PrivateKey.from_private_bytes(seed).public_key().public_bytes(RAW, PUB).hex()
def recv_exact(sock, n):
    b = b""
    while len(b) < n:
        c = sock.recv(n - len(b))
        if not c: raise EOFError("connection closed")
        b += c
    return b
def recv_frame(sock): n = int.from_bytes(recv_exact(sock, 2), "big"); return recv_exact(sock, n)
def send_frame(sock, body): sock.sendall(len(body).to_bytes(2, "big") + body)

class Session:
    def __init__(self, sock, k_send, k_recv, session_id): self.sock, self.ks, self.kr, self.sid, self.ns, self.nr = sock, k_send, k_recv, session_id, 0, 0
    def send(self, typ, payload=b""):
        pl = bytes([typ]) + payload; n = len(pl) + 16; hdr = n.to_bytes(2, "big")
        ct = ChaCha20Poly1305(self.ks).encrypt(bytes(4) + self.ns.to_bytes(8, "big"), pl, hdr); self.ns += 1
        self.sock.sendall(hdr + ct)
    def recv(self):
        n = int.from_bytes(recv_exact(self.sock, 2), "big"); hdr = n.to_bytes(2, "big"); ct = recv_exact(self.sock, n)
        pl = ChaCha20Poly1305(self.kr).decrypt(bytes(4) + self.nr.to_bytes(8, "big"), ct, hdr); self.nr += 1
        return pl[0], pl[1:]

def derive(h, shared, client):
    okm = HKDF(algorithm=hashes.SHA256(), length=96, salt=h, info=b"tether v1 keys").derive(shared)
    kc, ks, sid = okm[:32], okm[32:64], okm[64:]
    return (kc, ks, sid) if client else (ks, kc, sid)

def client_connect(sock, user_seed, pinned_host_hex=None):
    eph = X25519PrivateKey.generate(); ch = b"TETH\x01\x01" + eph.public_key().public_bytes(RAW, PUB)
    send_frame(sock, ch); sh = recv_frame(sock)
    assert len(sh) == 134 and sh[:6] == b"TETH\x01\x02", "bad server hello"
    h = hashlib.sha256(ch + sh[:70]).digest(); host_pub = sh[38:70]
    Ed25519PublicKey.from_public_bytes(host_pub).verify(sh[70:], HOST_CTX + h)
    if pinned_host_hex and host_pub.hex() != pinned_host_hex: raise ValueError("host key mismatch")
    shared = eph.exchange(X25519PublicKey.from_public_bytes(sh[6:38]))
    ks, kr, sid = derive(h, shared, True); s = Session(sock, ks, kr, sid)
    u = Ed25519PrivateKey.from_private_bytes(user_seed)
    s.send(3, u.public_key().public_bytes(RAW, PUB) + u.sign(USER_CTX + sid))
    t, _ = s.recv()
    if t != 4: raise PermissionError("authentication refused")
    return s, host_pub.hex()

def server_accept(sock, host_seed, authorized_hex):
    ch = recv_frame(sock); assert len(ch) == 38 and ch[:6] == b"TETH\x01\x01", "bad client hello"
    host = Ed25519PrivateKey.from_private_bytes(host_seed); eph = X25519PrivateKey.generate()
    sh = b"TETH\x01\x02" + eph.public_key().public_bytes(RAW, PUB) + host.public_key().public_bytes(RAW, PUB)
    h = hashlib.sha256(ch + sh).digest()
    send_frame(sock, sh + host.sign(HOST_CTX + h))
    shared = eph.exchange(X25519PublicKey.from_public_bytes(ch[6:38]))
    ks, kr, sid = derive(h, shared, False); s = Session(sock, ks, kr, sid)
    t, body = s.recv()
    ok = t == 3 and len(body) == 96 and body[:32].hex() in authorized_hex
    if ok:
        try: Ed25519PublicKey.from_public_bytes(body[:32]).verify(body[32:], USER_CTX + sid)
        except InvalidSignature: ok = False
    s.send(4 if ok else 5)
    if not ok: raise PermissionError("user refused")
    return s

def read_output(s):
    out, status = b"", None
    while True:
        try: t, p = s.recv()
        except EOFError: break
        if t == 0x11: break
        assert t == 0x10
        if p[:1] == b"o": out += p[1:]
        elif p[:1] == b"e": status = int(p[1:])
    return out, status

def phase_a(port, host_hex, seed_file):
    seed = open(seed_file, "rb").read(); fails = 0
    def check(cond, what):
        nonlocal fails
        print(("ok:   " if cond else "FAIL: ") + what); fails += (not cond)
    def conn(): return socket.create_connection(("127.0.0.1", port), timeout=60)
    # 1. a pinned host key that is not the server's: the client must refuse after seeing the server's identity
    try:
        with conn() as c: client_connect(c, seed, "00" * 32); check(False, "wrong pinned host key refused")
    except ValueError: check(True, "wrong pinned host key refused by the Python client")
    # 2. a user key the server does not list
    try:
        with conn() as c: client_connect(c, os.urandom(32), host_hex); check(False, "unauthorised user refused")
    except (PermissionError, EOFError, ConnectionError): check(True, "an unauthorised user key is refused by tetherd")
    # 3. a real session: command output and exit status
    with conn() as c:
        s, hk = client_connect(c, seed, host_hex); check(hk == host_hex, "tetherd presents the expected host key")
        s.send(0x10, b"xecho hello tether"); out, st = read_output(s)
        check(out == b"hello tether\n" and st == 0, "tetherd ran 'echo hello tether' (output %r, status %r)" % (out, st))
    # 4. a failing command passes its status through and a large output is relayed intact across many records
    with conn() as c:
        s, _ = client_connect(c, seed, host_hex); s.send(0x10, b"xcat /ETC/TEST.SH"); out, st = read_output(s)
        want = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "user", "etc", "test.sh"), "rb").read()
        check(out == want and st == 0, "tetherd relayed a %d-byte file byte-exactly (got %d bytes, status %r)" % (len(want), len(out), st))
    # 5. an interactive shell on a pseudo-terminal: typed input, output with CR LF, Ctrl-C ends the running command and not the shell
    import time
    def read_until(s, buf, needle, secs):
        end = time.time() + secs
        while needle not in buf and time.time() < end:
            s.sock.settimeout(max(0.2, end - time.time()))
            try: t, p = s.recv()
            except socket.timeout: break
            if t == 0x10 and p[:1] == b"o": buf += p[1:]
        return buf
    with conn() as c:
        s, _ = client_connect(c, seed, host_hex); s.send(0x10, b"s")
        buf = read_until(s, b"", b"caldera$ ", 20); check(b"caldera$ " in buf, "the shell prompt arrives over Tether")
        s.send(0x10, b"iecho remote\r"); buf = read_until(s, b"", b"remote\r\ncaldera$ ", 20)
        check(b"remote\r\ncaldera$ " in buf, "a typed command runs in the remote shell (output %r)" % buf[-40:])
        s.send(0x10, b"isleep 30\r"); time.sleep(1.0); t0 = time.time(); s.send(0x10, b"i\x03")
        buf = read_until(s, b"", b"^C", 20); buf = read_until(s, buf, b"caldera$ ", 20)
        check(b"^C" in buf and b"caldera$ " in buf and time.time() - t0 < 10, "Ctrl-C interrupted a 30 s sleep in %.1f s and the shell stayed alive" % (time.time() - t0))
        s.send(0x10, b"iecho still-here\r"); buf = read_until(s, b"", b"still-here\r\ncaldera$ ", 20)
        check(b"still-here\r\ncaldera$ " in buf, "the shell still works after Ctrl-C")
        s.send(0x10, b"iexit\r"); out, st = read_output(s)
        check(st == 0, "exiting the shell ends the session with its status (%r)" % st)
    return fails

def phase_b(user_pub_hex):
    results = {}; lock = threading.Lock()
    def serve(port, host_seeds, authorized, name, command_check):
        srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind(("127.0.0.1", port)); srv.listen(4); srv.settimeout(120)
        for seed in host_seeds:
            try: c, _ = srv.accept()
            except socket.timeout: break
            try:
                with c:
                    c.settimeout(60); s = server_accept(c, seed, authorized)
                    t, p = s.recv(); assert t == 0x10 and p[:1] == b"x"
                    word = p[1:].decode().split(" ")[0]
                    s.send(0x10, b"opython says: " + word.encode() + b"\n"); s.send(0x10, b"e" + (b"7" if word == "again" else b"0")); s.send(0x11)
                    with lock: results.setdefault(name, []).append("served " + word)
            except Exception as e:
                with lock: results.setdefault(name, []).append("ended: " + type(e).__name__)
        srv.close()
    def serve_shell(port, seed):
        srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind(("127.0.0.1", port)); srv.listen(2); srv.settimeout(120)
        try:
            c, _ = srv.accept()
            with c:
                c.settimeout(60); s = server_accept(c, seed, [user_pub_hex])
                t, p = s.recv(); assert t == 0x10 and p == b"s"
                t, p = s.recv(); assert t == 0x10 and p[:1] == b"i"
                s.send(0x10, b"ogot: " + p[1:]); s.send(0x10, b"e0"); s.send(0x11)
                with lock: results.setdefault("S", []).append("shell served")
        except Exception as e:
            with lock: results.setdefault("S", []).append("ended: " + type(e).__name__)
        srv.close()
    ka, kb, kc, kd = (os.urandom(32) for _ in range(4))
    ths = [threading.Thread(target=serve, args=(18084, [ka, ka, kb], [user_pub_hex], "A", None)),
           threading.Thread(target=serve, args=(18085, [kc], [], "B", None)),
           threading.Thread(target=serve, args=(18086, [kd], [user_pub_hex], "C", None)),
           threading.Thread(target=serve_shell, args=(18087, os.urandom(32)))]
    for t in ths: t.start()
    print("servers ready", flush=True)
    for t in ths: t.join()
    for k in sorted(results): print("server", k, results[k])
    return 0          # the guest's init checks what it received; this side only has to stay up and answer

if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "genkey":
        seed = os.urandom(32); open(sys.argv[2], "wb").write(seed); print(pubhex(seed))
    elif cmd == "client": sys.exit(1 if phase_a(int(sys.argv[2]), sys.argv[3], sys.argv[4]) else 0)
    elif cmd == "servers": sys.exit(phase_b(sys.argv[2]))
    else: sys.exit("usage")
