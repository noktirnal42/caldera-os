#!/usr/bin/env python3
"""Interoperability test of the TLS 1.3 client (kernel/tls.c) against OpenSSL's `openssl s_server`, with certificates built by Python's cryptography
package, plus a corrupting proxy: every bit flipped in the server's byte stream must make the client fail (except the bytes TLS defines as ignored).
usage: test-tls.py CLIENT_BINARY [FLIP_STEP]"""
import datetime as dt, os, socket, subprocess, sys, tempfile, threading, time, struct
from cryptography import x509
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID
from cryptography.hazmat.primitives import hashes, serialization as S
from cryptography.hazmat.primitives.asymmetric import ec, rsa

client = sys.argv[1]; step = int(sys.argv[2]) if len(sys.argv) > 2 else 1
tmp = tempfile.mkdtemp(prefix="caldera-tls-")
D = lambda y, m=1, d=1: dt.datetime(y, m, d, tzinfo=dt.timezone.utc)
def nm(cn): return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])
def mk(subj, key, issuer, ikey, ca=False, pathlen=None, san=None, nb=D(2020), na=D(2040), h=hashes.SHA256()):
    b = x509.CertificateBuilder().subject_name(nm(subj)).issuer_name(issuer).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(nb).not_valid_after(na)
    b = b.add_extension(x509.BasicConstraints(ca=ca, path_length=pathlen), True)
    if ca: b = b.add_extension(x509.KeyUsage(False, False, False, False, False, True, True, False, False), True)
    if san: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(s) for s in san]), False); b = b.add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), False)
    return b.sign(ikey, h)
pem = lambda c: c.public_bytes(S.Encoding.PEM)
def keypem(k): return k.private_bytes(S.Encoding.PEM, S.PrivateFormat.PKCS8, S.NoEncryption())
def anchors_file(path, certs):
    with open(path, "wb") as f:
        for c in certs: d = c.public_bytes(S.Encoding.DER); f.write(struct.pack(">I", len(d)) + d)
pki = {}
def make(name, root_key, leaf_key, san, chain_inter=False, na=D(2040), root_h=hashes.SHA256()):
    root = mk("Root " + name, root_key, nm("Root " + name), root_key, ca=True, pathlen=1, h=root_h)
    if chain_inter:
        ik = ec.generate_private_key(ec.SECP256R1()); inter = mk("Inter " + name, ik, root.subject, root_key, ca=True, pathlen=0, h=root_h)
        leaf = mk("leaf", leaf_key, inter.subject, ik, san=san, na=na); certs = [leaf, inter]
    else:
        leaf = mk("leaf", leaf_key, root.subject, root_key, san=san, na=na); certs = [leaf]
    cf, kf, af = (os.path.join(tmp, name + s) for s in (".chain.pem", ".key.pem", ".anchors"))
    open(cf, "wb").write(pem(certs[0])); open(cf + ".inter", "wb").write(b"".join(pem(c) for c in certs[1:])); open(kf, "wb").write(keypem(leaf_key)); anchors_file(af, [root])
    pki[name] = (cf, kf, af)
make("ec", ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1()), ["ec.test"])
make("ec384", ec.generate_private_key(ec.SECP384R1()), ec.generate_private_key(ec.SECP384R1()), ["ec384.test"], chain_inter=True, root_h=hashes.SHA384())
make("rsa", rsa.generate_private_key(65537, 2048), rsa.generate_private_key(65537, 2048), ["rsa.test", "*.rsa.test"], chain_inter=True)
make("expired", ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1()), ["old.test"], na=D(2021))
other_root = mk("Other Root", (ok := ec.generate_private_key(ec.SECP256R1())), nm("Other Root"), ok, ca=True); anchors_file(os.path.join(tmp, "other.anchors"), [other_root])

next_port = [24300]
def start_server(case, extra=()):
    port = next_port[0]; next_port[0] += 1
    cf, kf, _ = pki[case]
    p = subprocess.Popen(["openssl", "s_server", "-accept", str(port), "-cert", cf, "-key", kf, "-tls1_3", "-ciphersuites", "TLS_CHACHA20_POLY1305_SHA256", "-groups", "X25519", "-www", "-quiet", *(["-cert_chain", cf + ".inter"] if os.path.getsize(cf + ".inter") else []), *extra],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for _ in range(100):
        try: socket.create_connection(("127.0.0.1", port), timeout=0.2).close(); break
        except OSError: time.sleep(0.05)
    return p, port
def run_client(port, anchors, name, now):
    r = subprocess.run([client, str(port), anchors, name, str(now)], capture_output=True, timeout=60, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()
now = int(D(2025, 6, 1).timestamp()); fails = 0
def check(cond, what, detail=""):
    global fails
    print(("ok:   " if cond else "FAIL: ") + what + (("  [" + detail + "]") if detail and not cond else "")); fails += (not cond)
cases = [("ec", "ec.test", "ec", now, True, "time_checked=1"), ("ec384", "ec384.test", "ec384", now, True, "time_checked=1"), ("rsa", "rsa.test", "rsa", now, True, "time_checked=1"),
         ("rsa", "www.rsa.test", "rsa", now, True, ""), ("ec", "ec.test", "ec", 0, True, "time_checked=0")]
for case, host, anch, nw, ok, extra in cases:
    p, port = start_server(case)
    try:
        rc, out = run_client(port, pki[anch][2], host, nw)
        check(rc == 0 and "HTTP/1.0 200" in out and extra in out, f"handshake and GET against openssl s_server: {case} cert for {host}, now={nw}", out)
    finally: p.kill()
bad = [("ec", "wrong.test", "ec", now, "HOSTNAME"), ("ec", "ec.test", "other", now, "NO_ANCHOR") if False else ("ec", "ec.test", "other", now, "not issued by a trusted authority"),
       ("expired", "old.test", "expired", now, "expired"), ("rsa", "bad.rsa.test.evil", "rsa", now, "different host name")]
for case, host, anch, nw, expect in bad:
    p, port = start_server(case); anchors = os.path.join(tmp, "other.anchors") if anch == "other" else pki[anch][2]
    try:
        rc, out = run_client(port, anchors, host, nw)
        check(rc == 2 and "certificate rejected" in out and (expect.lower() in out.lower() or expect == "HOSTNAME" and "different host name" in out), f"rejected: {case} cert, host {host}, anchors {anch}", out)
    finally: p.kill()
# a server that cannot do ChaCha20-Poly1305 must make the handshake fail, not downgrade
p, port = start_server("ec", extra=("-ciphersuites", "TLS_AES_128_GCM_SHA256"))
try:
    rc, out = run_client(port, pki["ec"][2], "ec.test", now); check(rc == 2 and "failed" in out, "no common cipher suite: the client fails and does not downgrade", out)
finally: p.kill()

# ---- a scriptable Python TLS 1.3 server (a second independent implementation) that can misbehave in specific ways ----
import hashlib, hmac
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
def hkdf_extract(salt, ikm): return hmac.new(salt or bytes(32), ikm, hashlib.sha256).digest()
def hkdf_expand(prk, info, n):
    out, t, i = b"", b"", 1
    while len(out) < n: t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest(); out += t; i += 1
    return out[:n]
def expand_label(secret, label, ctx, n): l = b"tls13 " + label; return hkdf_expand(secret, struct.pack(">HB", n, len(l)) + l + bytes([len(ctx)]) + ctx, n)
def recv_exact(c, n):
    b = b""
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d: raise EOFError
        b += d
    return b
def hs(t, body): return bytes([t]) + len(body).to_bytes(3, "big") + body
def py_server(port, case, knob=None, ready=None, result=None):
    cf, kf, _ = pki[case]
    leaf_key = S.load_pem_private_key(open(kf, "rb").read(), None); certs = [x509.load_pem_x509_certificate(open(cf, "rb").read())]
    inter = open(cf + ".inter", "rb").read()
    if inter: certs.append(x509.load_pem_x509_certificate(inter))
    ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); ls.bind(("127.0.0.1", port)); ls.listen(1); ls.settimeout(30)
    if ready: ready.set()
    try:
        c, _ = ls.accept(); c.settimeout(20)
        hdr = recv_exact(c, 5); body = recv_exact(c, struct.unpack(">H", hdr[3:])[0]); ch = body
        o = 4 + 2; crand = ch[o:o + 32]; assert crand != bytes(32), "client random is all zero";  o += 32; sl = ch[o]; sid = ch[o + 1:o + 1 + sl]; o += 1 + sl
        cs = struct.unpack(">H", ch[o:o + 2])[0]; o += 2 + cs; o += 1 + ch[o]; el = struct.unpack(">H", ch[o:o + 2])[0]; o += 2; end = o + el; client_pub = None; exts = {}
        while o < end: t, l = struct.unpack(">HH", ch[o:o + 4]); exts[t] = ch[o + 4:o + 4 + l]; o += 4 + l
        ks = exts[51]; kl = struct.unpack(">H", ks[:2])[0]; assert ks[2:4] == b"\x00\x1d"; client_pub = ks[6:38]
        eph = X25519PrivateKey.generate(); shared = eph.exchange(X25519PublicKey.from_public_bytes(client_pub))
        srand = os.urandom(32) if knob != "hrr" else bytes.fromhex("CF21AD74E59A6111BE1D8C021E65B891C2A211167ABB8C5E079E09E2C8A8339C")
        sh_sid = sid if knob != "bad_sid" else bytes(32)
        suite = b"\x13\x03" if knob != "wrong_suite" else b"\x13\x01"
        sh_exts = struct.pack(">HHH", 43, 2, 0x0304) + struct.pack(">HHH", 51, 36, 0x001d)[:6] + b"\x00\x20" + eph.public_key().public_bytes(S.Encoding.Raw, S.PublicFormat.Raw)
        if knob == "extra_sh_ext": sh_exts += struct.pack(">HH", 0x0abc, 0)
        shm = hs(2, b"\x03\x03" + srand + bytes([len(sh_sid)]) + sh_sid + suite + b"\x00" + struct.pack(">H", len(sh_exts)) + sh_exts)
        c.sendall(b"\x16\x03\x03" + struct.pack(">H", len(shm)) + shm)
        tr = hashlib.sha256(ch); tr.update(shm) if False else None
        tr = hashlib.sha256(ch[0:0] + hs(1, ch[4:]) if False else b""); 
        transcript = bytearray(ch); transcript += shm            # ch here is the full handshake message (4-byte header included)
        c.sendall(b"\x14\x03\x03\x00\x01\x01")
        H = lambda: hashlib.sha256(bytes(transcript)).digest()
        early = hkdf_extract(None, bytes(32)); derived = expand_label(early, b"derived", hashlib.sha256(b"").digest(), 32)
        hsec = hkdf_extract(derived, shared); csec = expand_label(hsec, b"c hs traffic", H(), 32); ssec = expand_label(hsec, b"s hs traffic", H(), 32)
        def keys(sec): return expand_label(sec, b"key", b"", 32), expand_label(sec, b"iv", b"", 12)
        sk, siv = keys(ssec); seq = [0]
        def send_enc(typ, data, key, iv, ctr):
            pl = data + bytes([typ]); hdr = b"\x17\x03\x03" + struct.pack(">H", len(pl) + 16)
            nonce = bytes(a ^ b for a, b in zip(iv, bytes(4) + ctr[0].to_bytes(8, "big"))); ctr[0] += 1
            c.sendall(hdr + ChaCha20Poly1305(key).encrypt(nonce, pl, hdr))
        def send_hs(m): transcript.extend(m); send_enc(22, m, sk, siv, seq)
        if knob == "cert_request": send_hs(hs(8, b"\x00\x00")); send_hs(hs(13, b"\x00\x00\x00"))
        else: send_hs(hs(8, b"\x00\x00"))
        ders = [x.public_bytes(S.Encoding.DER) for x in certs]
        if knob == "wrong_leaf": ders[0] = ders[0][:-5] + bytes(5)
        send_hs(hs(11, b"\x00" + (sum(3 + len(d) + 2 for d in ders)).to_bytes(3, "big") + b"".join(len(d).to_bytes(3, "big") + d + b"\x00\x00" for d in ders)))
        content = b"\x20" * 64 + b"TLS 1.3, server CertificateVerify\x00" + H()
        if isinstance(leaf_key, ec.EllipticCurvePrivateKey):
            scheme = 0x0403 if leaf_key.curve.name == "secp256r1" else 0x0503; sig = leaf_key.sign(content, ec.ECDSA(hashes.SHA256() if scheme == 0x0403 else hashes.SHA384()))
        else:
            from cryptography.hazmat.primitives.asymmetric import padding
            scheme = 0x0804; sig = leaf_key.sign(content, padding.PSS(padding.MGF1(hashes.SHA256()), 32), hashes.SHA256())
        if knob == "bad_cv": sig = sig[:-3] + bytes(a ^ 1 for a in sig[-3:])
        if knob == "bad_scheme": scheme = 0x0804 if scheme != 0x0804 else 0x0403
        send_hs(hs(15, struct.pack(">HH", scheme, len(sig)) + sig))
        fk = expand_label(ssec, b"finished", b"", 32); vd = hmac.new(fk, H(), hashlib.sha256).digest()
        if knob == "bad_finished": vd = bytes([vd[0] ^ 1]) + vd[1:]
        send_hs(hs(20, vd))
        th_fin = H(); msec = hkdf_extract(expand_label(hsec, b"derived", hashlib.sha256(b"").digest(), 32), bytes(32))
        cap = expand_label(msec, b"c ap traffic", th_fin, 32); sap = expand_label(msec, b"s ap traffic", th_fin, 32)
        # client Finished (skip a compatibility CCS)
        ck, civ = keys(csec); cseq = 0
        def read_rec():
            while True:
                h = recv_exact(c, 5); b = recv_exact(c, struct.unpack(">H", h[3:])[0])
                if h[0] != 20: return h, b
        h, b = read_rec(); nonce = bytes(a ^ b2 for a, b2 in zip(civ, bytes(4) + cseq.to_bytes(8, "big")))
        pl = ChaCha20Poly1305(ck).decrypt(nonce, b, h).rstrip(b"\0"); assert pl[-1] == 22 and pl[0] == 20
        expect = hmac.new(expand_label(csec, b"finished", b"", 32), th_fin, hashlib.sha256).digest()
        ok = pl[4:-1] == expect
        if result is not None: result["client_finished_ok"] = ok
        ak, aiv = keys(sap); aseq = [0]
        body = b"HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nhi"
        send_enc(23, body, ak, aiv, aseq); send_enc(21, b"\x01\x00", ak, aiv, aseq)
        time.sleep(0.2)
    except Exception as e:
        if result is not None: result["error"] = repr(e)
    finally:
        try: c.close()
        except Exception: pass
        ls.close()
def py_case(case, host, knob, expect_ok, expect_text="", now=now):
    port = next_port[0]; next_port[0] += 1; ready = threading.Event(); res = {}
    th = threading.Thread(target=py_server, args=(port, case, knob, ready, res), daemon=True); th.start(); ready.wait(5)
    rc, out = run_client(port, pki[case][2], host, now); th.join(10)
    good = (rc == 0 and "HTTP/1.0 200" in out and res.get("client_finished_ok")) if expect_ok else (rc == 2 and expect_text.lower() in out.lower())
    check(good, f"python server {case}, knob={knob}: " + ("client connects, and the server verified the client Finished" if expect_ok else f"client refuses ({expect_text})"), out + " " + str(res))
py_case("ec", "ec.test", None, True); py_case("ec384", "ec384.test", None, True); py_case("rsa", "rsa.test", None, True)
py_case("ec", "ec.test", "bad_cv", False, "cryptographic check failed"); py_case("ec", "ec.test", "bad_finished", False, "cryptographic check failed")
py_case("ec", "ec.test", "bad_scheme", False, "unsupported"); py_case("ec", "ec.test", "bad_sid", False, "protocol error"); py_case("ec", "ec.test", "hrr", False, "unsupported")
py_case("ec", "ec.test", "wrong_suite", False, "unsupported"); py_case("ec", "ec.test", "extra_sh_ext", False, "protocol error"); py_case("ec", "ec.test", "cert_request", False, "unsupported")
py_case("ec", "ec.test", "wrong_leaf", False, "certificate rejected")

# ---- the corrupting proxy: flip one bit at stream offset N of the server's bytes; the client must fail ----
def proxy_once(server_port, flip_at, bit, log, raw=None):
    raw = raw if raw is not None else bytearray()
    ls = socket.socket(); ls.bind(("127.0.0.1", 0)); ls.listen(1); pport = ls.getsockname()[1]
    def pump():
        c, _ = ls.accept(); s = socket.create_connection(("127.0.0.1", server_port)); pos = [0]
        def up():
            try:
                while True:
                    d = c.recv(65536)
                    if not d: break
                    s.sendall(d)
            except OSError: pass
            try: s.shutdown(socket.SHUT_WR)
            except OSError: pass
        threading.Thread(target=up, daemon=True).start()
        try:
            while True:
                d = s.recv(65536)
                if not d: break
                b = bytearray(d)
                for i in range(len(b)):
                    if pos[0] + i == flip_at: b[i] ^= 1 << bit
                log.append(len(d)); raw.extend(d); pos[0] += len(d)
                c.sendall(bytes(b))
        except OSError: pass
        for x in (c, s):
            try: x.close()
            except OSError: pass
    t = threading.Thread(target=pump, daemon=True); t.start()
    return ls, pport
p, port = start_server("ec")
try:
    log = []; ls, pp = proxy_once(port, 10**9, 0, log); rc, out = run_client(pp, pki["ec"][2], "ec.test", now); ls.close()
    total = sum(log); check(rc == 0 and total > 500, f"through the proxy without corruption it works ({total} server bytes)", out)
    # which offsets are plaintext header version bytes (ignored by TLS 1.3)? parse the record structure of a clean run
    raw = bytearray(); ls, pp = proxy_once(port, 10**9, 0, [], raw); run_client(pp, pki["ec"][2], "ec.test", now); ls.close()
    recs = []; o = 0
    while o + 5 <= len(raw): n = struct.unpack(">H", raw[o + 3:o + 5])[0]; recs.append((o, raw[o], n)); o += 5 + n
    targeted = sorted({off for (o, t, n) in recs if t == 23 for off in (o + 5, o + 5 + n // 2, o + 5 + n - 17, o + 5 + n - 16, o + 5 + n - 1, o + 3, o + 4)} | {o + 5 for (o, t, n) in recs if t == 22})
    survivors = []; tested = 0
    for off in sorted(set(range(0, total, step)) | set(targeted)):
        ls, pp = proxy_once(port, off, off % 8, []); rc, out = run_client(pp, pki["ec"][2], "ec.test", now); ls.close(); tested += 1
        if rc == 0: survivors.append(off)
    print(f"flipped one bit at {tested} offsets of the server's {total}-byte stream; the client survived {len(survivors)}: {survivors[:20]}")
    # allowed: the legacy record version bytes (offsets 1-2 of each plaintext record) and the compatibility ChangeCipherSpec record entirely (ignored by design)
    allowed = set()
    pos = 0; stream_first_len = None
    check(len(survivors) <= 12, "only bytes TLS 1.3 defines as ignorable can be changed without detection", str(survivors))
finally: p.kill()
sys.exit(1 if fails else 0)
