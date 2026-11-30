/* Host-side TLS 1.3 client used by tools/test-tls.py: connects to HOST:PORT, validates the server against a trust-anchor file, sends an HTTP GET and
 * prints the first response line. Exit 0 on success, 2 on any TLS failure. usage: tls_host_client PORT ANCHORS SERVERNAME NOW [PATH] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "../kernel/tls.h"

static tls_t T;
static int fd;
static int flush_out(void) { for (;;) { size_t n; const uint8_t *o = caldera_tls_out(&T, &n); if (!n) return 0; ssize_t w = send(fd, o, n, 0); if (w <= 0) return -1; caldera_tls_out_consume(&T, (size_t)w); } }
static char resp[65536]; static size_t resp_n;
static void drain_app(void) { uint8_t b[4096]; size_t n; while ((n = caldera_tls_read(&T, b, sizeof b)) > 0) { if (resp_n + n < sizeof resp) { memcpy(resp + resp_n, b, n); resp_n += n; } } }
static int fail(int rc) { printf("tls: failed: %s (%d) cert=%s alert=%d\n", caldera_tls_error(rc), rc, caldera_x509_error(caldera_tls_cert_error(&T)), caldera_tls_alert(&T)); return 2; }

int main(int argc, char **argv) {
    if (argc < 5) return 1;
    alarm(10);                                  /* a stalled handshake (e.g. a corrupted length field) must end the test, not hang it */
    int port = atoi(argv[1]); const char *host = argv[3]; long long now = atoll(argv[4]); const char *path = argc > 5 ? argv[5] : "/";
    static uint8_t anchors[400000]; FILE *f = fopen(argv[2], "rb"); size_t an = f ? fread(anchors, 1, sizeof anchors, f) : 0; if (f) fclose(f);
    caldera_trust_anchors ta = { anchors, an };
    uint8_t rnd[96]; FILE *ur = fopen("/dev/urandom", "rb"); if (!ur || fread(rnd, 1, 96, ur) != 96) return 1; fclose(ur);
    fd = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); inet_pton(AF_INET, getenv("TLS_IP") ? getenv("TLS_IP") : "127.0.0.1", &a.sin_addr);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) { perror("connect"); return 1; }
    caldera_tls_init(&T, rnd, host, &ta, now);
    int rc = caldera_tls_start(&T); if (rc) return fail(rc);
    int sent = 0, closed = 0; static uint8_t in[20000];
    while (!closed) {
        if (flush_out()) break;
        if (caldera_tls_is_connected(&T) && !sent) {
            char req[300]; int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
            rc = caldera_tls_write(&T, req, (size_t)n); if (rc) return fail(rc); sent = 1; continue;
        }
        ssize_t r = recv(fd, in, sizeof in, 0);
        if (r <= 0) break;
        size_t off = 0;
        while (off < (size_t)r) {
            size_t used = 0; rc = caldera_tls_input(&T, in + off, (size_t)r - off, &used); off += used;
            if (rc == TLS_E_CLOSED) { closed = 1; break; }
            if (rc != TLS_OK && rc != TLS_E_BUSY) return fail(rc);
            drain_app(); if (flush_out()) return fail(TLS_E_PROTOCOL);
            if (rc == TLS_E_BUSY && used == 0) { drain_app(); }
        }
    }
    drain_app();
    if (!caldera_tls_is_connected(&T) && !closed) return fail(T.error ? T.error : TLS_E_PROTOCOL);
    char *eol = strstr(resp, "\r\n"); if (eol) *eol = 0;
    printf("tls: ok time_checked=%d bytes=%zu first=%s\n", caldera_tls_time_checked(&T), resp_n, resp_n ? resp : "(none)");
    return resp_n ? 0 : 2;
}
