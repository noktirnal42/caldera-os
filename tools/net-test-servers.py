#!/usr/bin/env python3
"""Host-only: echo servers for the kernel's network test. Inside QEMU's user-mode network the guest reaches the host as
10.0.2.2, which lands on this machine's loopback. TCP 18080 greets, then echoes until the guest closes; UDP 18081 echoes.
Writes a one-line summary per TCP session to the log file given as argv[1]."""
import http.server, socket, sys, threading

LOG = open(sys.argv[1], "a", buffering=1)

def tcp_server():
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", 18080)); s.listen(4)
    while True:
        c, addr = s.accept()
        def session(c=c):
            total = 0; clean = False
            try:
                c.sendall(b"CALDERA-HOST-SERVER\n")
                while True:
                    data = c.recv(4096)
                    if not data: clean = True; break      # the guest closed its side: an orderly FIN
                    total += len(data); c.sendall(data)
            except OSError as e:
                LOG.write("tcp error %s\n" % e)
            finally:
                LOG.write("tcp session: echoed %d bytes, guest closed cleanly=%s\n" % (total, clean)); c.close()
        threading.Thread(target=session, daemon=True).start()

def udp_server():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(("127.0.0.1", 18081))
    while True:
        data, addr = u.recvfrom(4096)
        u.sendto(data, addr)
        LOG.write("udp echo: %d bytes\n" % len(data))

def pattern(n):
    return bytes(((i * 7 + (i >> 8)) & 0xFF) for i in range(n))

class Http(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def reply(self, status, body, extra=()):
        self.send_response(status); self.send_header("Content-Type", "text/plain")
        for k, v in extra: self.send_header(k, v)
        self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
        LOG.write("http: GET %s -> %d, %d bytes\n" % (self.path, status, len(body)))
    def do_GET(self):
        if self.path == "/hello": self.reply(200, b"Hello from the Caldera host server\n")
        elif self.path == "/big": self.reply(200, pattern(100000))
        elif self.path == "/chunked":
            self.send_response(200); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
            parts = [b"chunk-one|", b"chunk-two|", b"x" * 3000, b"end"]
            for part in parts: self.wfile.write(b"%X;note=1\r\n" % len(part) + part + b"\r\n")
            self.wfile.write(b"0\r\nX-Trailer: done\r\n\r\n")
            LOG.write("http: GET /chunked -> 200, chunked %d bytes\n" % sum(len(p) for p in parts))
        else: self.reply(404, b"no such page\n")

def http_server():
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 18082), Http); srv.daemon_threads = True; srv.serve_forever()

threading.Thread(target=http_server, daemon=True).start()
threading.Thread(target=udp_server, daemon=True).start()
LOG.write("servers ready\n")
tcp_server()
