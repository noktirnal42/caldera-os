#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/http.h"

static UINT8 body[100000]; static UINT32 body_len; static int abort_after;
static int collect(void *ctx, const UINT8 *d, UINT32 n) {
    (void)ctx;
    if (abort_after && body_len + n > (UINT32)abort_after) return 1;
    assert(body_len + n <= sizeof body);
    memcpy(body + body_len, d, n); body_len += n;
    return 0;
}

/* Parse `msg` delivered in the given chunk sizes; returns the final status code. */
static int parse(caldera_http_parser *p, const char *msg, UINT32 len, UINT32 step, int head) {
    caldera_http_parser_init(p, collect, 0, head); body_len = 0;
    int r = HTTP_NEED_MORE;
    for (UINT32 i = 0; i < len && r == HTTP_NEED_MORE; i += step) r = caldera_http_parser_feed(p, (const UINT8 *)msg + i, len - i < step ? len - i : step);
    return r;
}

static void test_builder(void) {
    char out[512];
    UINT32 n = caldera_http_build_get(out, sizeof out, "10.0.2.2", "/a/b?c=d");
    assert(n && !strncmp(out, "GET /a/b?c=d HTTP/1.1\r\nHost: 10.0.2.2\r\n", 38) && strstr(out, "Connection: close\r\n\r\n") && n == strlen(out));
    assert(caldera_http_build_get(out, 20, "h", "/") == 0);                                    /* does not fit: nothing half-written is reported */
    assert(caldera_http_build_get(out, sizeof out, "", "/") == 0 && caldera_http_build_get(out, sizeof out, "h", "x") == 0 && caldera_http_build_get(out, sizeof out, "h", "") == 0);
    assert(caldera_http_build_get(out, sizeof out, "evil\r\nX: y", "/") == 0);                    /* header injection through the host */
    assert(caldera_http_build_get(out, sizeof out, "h", "/a\r\nX: y") == 0 && caldera_http_build_get(out, sizeof out, "h", "/a b") == 0);   /* ... or the path */
    assert(caldera_http_build_get(out, sizeof out, "h ost", "/") == 0 && caldera_http_build_get(out, sizeof out, "user@host", "/") == 0 && caldera_http_build_get(out, sizeof out, "h", "/\x7f") == 0);
    assert(caldera_http_build_get(0, 10, "h", "/") == 0 && caldera_http_build_get(out, sizeof out, 0, "/") == 0 && caldera_http_build_get(out, sizeof out, "h", 0) == 0);
    for (UINT32 cap = 0; cap < 100; ++cap) { UINT32 r = caldera_http_build_get(out, cap, "h", "/"); assert(r == 0 || r < cap); }   /* any capacity: no overrun */
}

static void test_content_length(void) {
    const char *msg = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\ncontent-length: 11\r\nX-Other: 1\r\n\r\nhello world";
    UINT32 len = (UINT32)strlen(msg);
    caldera_http_parser p;
    assert(parse(&p, msg, len, len, 0) == HTTP_COMPLETE && p.status == 200 && body_len == 11 && !memcmp(body, "hello world", 11) && !strcmp(p.content_type, "text/plain"));
    for (UINT32 step = 1; step <= len; ++step) {                                                 /* every segmentation TCP could produce */
        assert(parse(&p, msg, len, step, 0) == HTTP_COMPLETE && body_len == 11 && !memcmp(body, "hello world", 11));
    }
    for (UINT32 cut = 0; cut < len; ++cut) {                                                     /* a connection that dies anywhere is an error */
        caldera_http_parser_init(&p, collect, 0, 0); body_len = 0;
        caldera_http_parser_feed(&p, (const UINT8 *)msg, cut);
        assert(caldera_http_parser_eof(&p) == HTTP_E_TRUNCATED);
    }
    caldera_http_parser_init(&p, collect, 0, 0);
    assert(caldera_http_parser_feed(&p, (const UINT8 *)msg, len) == HTTP_COMPLETE && caldera_http_parser_eof(&p) == HTTP_COMPLETE);
    assert(caldera_http_parser_feed(&p, (const UINT8 *)"more", (UINT32)strlen("more")) == HTTP_COMPLETE);          /* bytes after the end are ignored, not parsed */
    /* extra pipelined bytes in the same segment are not delivered as body */
    const char *two = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabcHTTP/1.1 200 OK\r\n";
    assert(parse(&p, two, (UINT32)strlen(two), 1000, 0) == HTTP_COMPLETE && body_len == 3 && !memcmp(body, "abc", 3));
    /* a zero-length body completes at the blank line; HTTP/1.0 works */
    const char *empty = "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n";
    assert(parse(&p, empty, (UINT32)strlen(empty), 1, 0) == HTTP_COMPLETE && p.status == 404 && p.minor_version == 0 && body_len == 0);
    /* equal duplicate lengths are fine, different ones are request-smuggling territory */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nab", (UINT32)strlen("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nab"), 1000, 0) == HTTP_COMPLETE);
    const char *dup = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nabc";
    assert(parse(&p, dup, (UINT32)strlen(dup), 1000, 0) == HTTP_E_FRAMING);
    /* a large body streams through without being buffered in the parser */
    static char big[70000 + 100]; int hl = snprintf(big, sizeof big, "HTTP/1.1 200 OK\r\nContent-Length: 70000\r\n\r\n");
    for (int i = 0; i < 70000; ++i) big[hl + i] = (char)(i * 7);
    assert(parse(&p, big, (UINT32)hl + 70000, 1460, 0) == HTTP_COMPLETE && body_len == 70000 && !memcmp(body, big + hl, 70000) && p.body_received == 70000);
}

static void test_chunked(void) {
    const char *msg = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;ext=1\r\n world\r\nA\r\n0123456789\r\n0\r\nTrailer: x\r\n\r\n";
    UINT32 len = (UINT32)strlen(msg);
    caldera_http_parser p;
    for (UINT32 step = 1; step <= len; ++step) {
        assert(parse(&p, msg, len, step, 0) == HTTP_COMPLETE && body_len == 21 && !memcmp(body, "hello world0123456789", 21));
    }
    assert(p.chunked && !p.has_length);
    for (UINT32 cut = 0; cut < len; ++cut) { caldera_http_parser_init(&p, collect, 0, 0); body_len = 0; caldera_http_parser_feed(&p, (const UINT8 *)msg, cut); assert(caldera_http_parser_eof(&p) == HTTP_E_TRUNCATED); }
    const char *upper = "HTTP/1.1 200 OK\r\nTRANSFER-ENCODING: Chunked\r\n\r\nFf\r\n";   /* hex in any case, header name in any case */
    caldera_http_parser_init(&p, collect, 0, 0);
    assert(caldera_http_parser_feed(&p, (const UINT8 *)upper, (UINT32)strlen(upper)) == HTTP_NEED_MORE && p.state == H_CHUNK_DATA && p.remaining == 255);
    /* malformed framing */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n"), 1000, 0) == HTTP_E_CHUNK);
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n\r\n"), 1000, 0) == HTTP_E_CHUNK);            /* no size */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabcXY\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabcXY\r\n"), 1000, 0) == HTTP_E_CHUNK);   /* data not followed by CRLF */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\nabc\r\n0\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\nabc\r\n0\r\n\r\n"), 1000, 0) == HTTP_E_CHUNK);   /* bare LF in chunk framing */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFFFFFFFFF\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFFFFFFFFF\r\n"), 1000, 0) == HTTP_E_CHUNK);   /* overflowing size */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n7FFFFFFFFFFFFFFF\r\nx", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n7FFFFFFFFFFFFFFF\r\nx"), 1000, 0) == HTTP_NEED_MORE);
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\n"), 1000, 0) == HTTP_E_FRAMING);   /* both framings */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n"), 1000, 0) == HTTP_E_FRAMING);                /* cannot frame it safely */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n"), 1000, 0) == HTTP_E_FRAMING);
}

static void test_other_bodies(void) {
    caldera_http_parser p;
    const char *close_body = "HTTP/1.0 200 OK\r\n\r\nstreamed until the server hangs up";
    UINT32 len = (UINT32)strlen(close_body);
    assert(parse(&p, close_body, len, 7, 0) == HTTP_NEED_MORE && caldera_http_parser_eof(&p) == HTTP_COMPLETE);
    assert(body_len == 34 && !memcmp(body, "streamed until the server hangs up", 34));
    /* no body for 204, 304, 1xx handling, and HEAD requests */
    assert(parse(&p, "HTTP/1.1 204 No Content\r\n\r\nGARBAGE", (UINT32)strlen("HTTP/1.1 204 No Content\r\n\r\nGARBAGE"), 1000, 0) == HTTP_COMPLETE && body_len == 0);
    assert(parse(&p, "HTTP/1.1 304 Not Modified\r\nContent-Length: 50\r\n\r\n", (UINT32)strlen("HTTP/1.1 304 Not Modified\r\nContent-Length: 50\r\n\r\n"), 1000, 0) == HTTP_COMPLETE && body_len == 0);
    assert(parse(&p, "HTTP/1.1 200 OK\r\nContent-Length: 500\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nContent-Length: 500\r\n\r\n"), 1000, 1) == HTTP_COMPLETE && body_len == 0);          /* HEAD */
    const char *cont = "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
    assert(parse(&p, cont, (UINT32)strlen(cont), 3, 0) == HTTP_COMPLETE && p.status == 200 && body_len == 2 && !memcmp(body, "ok", 2));
    const char *redirect = "HTTP/1.1 301 Moved\r\nLocation: http://example.com/new\r\nContent-Length: 0\r\n\r\n";
    assert(parse(&p, redirect, (UINT32)strlen(redirect), 1000, 0) == HTTP_COMPLETE && p.status == 301 && !strcmp(p.location, "http://example.com/new"));
    assert(parse(&p, "\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", (UINT32)strlen("\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"), 5, 0) == HTTP_COMPLETE);                        /* stray blank lines first */
    assert(parse(&p, "HTTP/1.1 200 OK\nContent-Length: 1\n\nx", (UINT32)strlen("HTTP/1.1 200 OK\nContent-Length: 1\n\nx"), 1000, 0) == HTTP_COMPLETE && body_len == 1);                      /* bare LF is tolerated in headers */
}

static void test_malformed(void) {
    caldera_http_parser p;
    static const char *bad_status[] = { "HTTP/2 200 OK\r\n\r\n", "HTTP/1.1 20 OK\r\n\r\n", "HTTP/1.1 2000 OK\r\n\r\n", "HTTP/1.1 abc OK\r\n\r\n", "HTTP/1.2 200 OK\r\n\r\n",
        "http/1.1 200 OK\r\n\r\n", "HTTP/1.1  200 OK\r\n\r\n", "HTTP/1.1 099 X\r\n\r\n", "HTTP/1.1 600 X\r\n\r\n", "HTTP/1.1 200X\r\n\r\n", "garbage\r\n\r\n", "HTTP/1.1\r\n\r\n" };
    for (unsigned i = 0; i < sizeof bad_status / sizeof bad_status[0]; ++i) assert(parse(&p, bad_status[i], (UINT32)strlen(bad_status[i]), 1000, 0) == HTTP_E_STATUS);
    assert(parse(&p, "HTTP/1.1 200 OK\r\nNoColonHere\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nNoColonHere\r\n\r\n"), 1000, 0) == HTTP_E_HEADER);
    assert(parse(&p, "HTTP/1.1 200 OK\r\n: empty name\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\n: empty name\r\n\r\n"), 1000, 0) == HTTP_E_HEADER);
    assert(parse(&p, "HTTP/1.1 200 OK\r\nX: a\r\n folded\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nX: a\r\n folded\r\n\r\n"), 1000, 0) == HTTP_E_HEADER);          /* obsolete line folding */
    assert(parse(&p, "HTTP/1.1 200 OK\r\nX: a\001b\r\n\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\nX: a\001b\r\n\r\n"), 1000, 0) == HTTP_E_HEADER);            /* control character */
    static const char *bad_len[] = { "-1", "1x", "", "0x10", "99999999999999999999999", " " };
    for (unsigned i = 0; i < sizeof bad_len / sizeof bad_len[0]; ++i) {
        char m[200]; snprintf(m, sizeof m, "HTTP/1.1 200 OK\r\nContent-Length: %s\r\n\r\nbody", bad_len[i]);
        assert(parse(&p, m, (UINT32)strlen(m), 1000, 0) == HTTP_E_FRAMING);
    }
    /* oversized lines and header blocks are cut off, not buffered without limit */
    static char huge[CALDERA_HTTP_LINE_MAX + 200]; strcpy(huge, "HTTP/1.1 200 OK\r\nX: "); memset(huge + 20, 'a', CALDERA_HTTP_LINE_MAX + 50); strcpy(huge + 20 + CALDERA_HTTP_LINE_MAX + 50, "\r\n\r\n");
    assert(parse(&p, huge, (UINT32)strlen(huge), 1000, 0) == HTTP_E_TOO_LARGE);
    caldera_http_parser_init(&p, collect, 0, 0);
    caldera_http_parser_feed(&p, (const UINT8 *)"HTTP/1.1 200 OK\r\n", (UINT32)strlen("HTTP/1.1 200 OK\r\n"));
    int r = HTTP_NEED_MORE;
    for (int i = 0; i < 2000 && r == HTTP_NEED_MORE; ++i) r = caldera_http_parser_feed(&p, (const UINT8 *)"X-Filler: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n", (UINT32)strlen("X-Filler: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n"));
    assert(r == HTTP_E_TOO_LARGE && p.header_bytes <= CALDERA_HTTP_HEADERS_MAX + 1);
    /* a body callback can abort the transfer; an error is sticky */
    abort_after = 5;
    assert(parse(&p, "HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\n0123456789", (UINT32)strlen("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\n0123456789"), 1000, 0) == HTTP_E_BODY_CALLBACK);
    abort_after = 0;
    assert(caldera_http_parser_feed(&p, (const UINT8 *)"x", (UINT32)strlen("x")) == HTTP_E_BODY_CALLBACK && caldera_http_parser_eof(&p) == HTTP_E_BODY_CALLBACK);
    assert(caldera_http_parser_feed(0, (const UINT8 *)"x", 1) == HTTP_E_STATE && caldera_http_parser_feed(&p, 0, 5) == HTTP_E_STATE && caldera_http_parser_eof(0) == HTTP_E_STATE);
    caldera_http_parser_init(&p, 0, 0, 0);                                                      /* no body callback: bytes are counted and dropped */
    assert(caldera_http_parser_feed(&p, (const UINT8 *)"HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", (UINT32)strlen("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc")) == HTTP_COMPLETE && p.body_received == 3);
}

static UINT64 rng = 0x2545F4914F6CDD1Dull;
static UINT64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static void test_fuzz(void) {
    static const char *seeds[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 11\r\n\r\nhello world",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;x=y\r\n world\r\n0\r\nT: v\r\n\r\n",
        "HTTP/1.0 200 OK\r\nConnection: close\r\n\r\nuntil close",
        "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 204 No Content\r\n\r\n",
    };
    caldera_http_parser p;
    for (int iter = 0; iter < 300000; ++iter) {
        char m[300]; UINT32 len;
        if (rnd() % 5 == 0) { len = (UINT32)(rnd() % 300); for (UINT32 i = 0; i < len; ++i) m[i] = (char)rnd(); }
        else {
            const char *s = seeds[rnd() % 4]; len = (UINT32)strlen(s); memcpy(m, s, len);
            for (UINT64 k = 0, n = 1 + rnd() % 3; k < n; ++k) m[rnd() % len] = (char)rnd();
            if (rnd() % 4 == 0) len = (UINT32)(rnd() % (len + 1));
        }
        UINT32 step = 1 + (UINT32)(rnd() % 40);
        caldera_http_parser_init(&p, collect, 0, (int)(rnd() & 1)); body_len = 0;
        int r = HTTP_NEED_MORE;
        for (UINT32 i = 0; i < len && r == HTTP_NEED_MORE; i += step) r = caldera_http_parser_feed(&p, (const UINT8 *)m + i, len - i < step ? len - i : step);
        (void)caldera_http_parser_eof(&p);
        assert(body_len <= len);                                                                 /* it can never deliver more than it was given */
    }
}

int main(void) {
    test_builder();
    test_content_length();
    test_chunked();
    test_other_bodies();
    test_malformed();
    test_fuzz();
    puts("HTTP client tests passed");
    return 0;
}
