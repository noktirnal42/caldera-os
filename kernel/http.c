#include "http.h"

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int is_space(int c) { return c == ' ' || c == '\t'; }

void caldera_http_parser_init(caldera_http_parser *p, caldera_http_body_fn body, void *ctx, int head_request) {
    UINT8 *z = (UINT8 *)p;
    for (UINT64 i = 0; i < sizeof *p; ++i) z[i] = 0;
    p->state = H_STATUS_LINE;
    p->body = body; p->ctx = ctx;
    p->no_body = head_request != 0;
}

static int fail(caldera_http_parser *p, int code) { p->state = H_ERROR; p->error = code; return code; }

/* Case-insensitive prefix match of a header name followed by ':'. Returns the index of the value's first byte, or 0. */
static UINT32 header_value(const char *line, UINT32 len, const char *name) {
    UINT32 i = 0;
    for (; name[i]; ++i) if (i >= len || lower((UINT8)line[i]) != name[i]) return 0;
    if (i >= len || line[i] != ':') return 0;
    ++i;
    while (i < len && is_space((UINT8)line[i])) ++i;
    return i ? i : 0;
}

static int parse_uint(const char *s, UINT32 len, UINT64 *out) {
    if (len == 0) return 0;
    UINT64 v = 0;
    for (UINT32 i = 0; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9') return 0;
        UINT64 d = (UINT64)(s[i] - '0');
        if (v > (CALDERA_HTTP_BODY_MAX - d) / 10) return 0;             /* would overflow */
        v = v * 10 + d;
    }
    *out = v;
    return 1;
}

static int parse_hex(const char *s, UINT32 len, UINT64 *out) {
    UINT64 v = 0;
    UINT32 digits = 0;
    for (UINT32 i = 0; i < len; ++i) {
        int c = (UINT8)s[i], d;
        if (c >= '0' && c <= '9') d = c - '0'; else if (c >= 'a' && c <= 'f') d = c - 'a' + 10; else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;                                                     /* chunk extensions start at ';' or whitespace */
        if (v >> 59) return 0;                                          /* more than 2^63 */
        v = v << 4 | (UINT64)d; ++digits;
    }
    if (!digits) return 0;
    *out = v;
    return 1;
}

static int status_line(caldera_http_parser *p) {
    const char *l = p->line;
    UINT32 n = p->line_len;
    if (n < 12 || l[0] != 'H' || l[1] != 'T' || l[2] != 'T' || l[3] != 'P' || l[4] != '/' || l[5] != '1' || l[6] != '.' || l[8] != ' ') return 0;
    if (l[7] != '0' && l[7] != '1') return 0;
    if (l[9] < '0' || l[9] > '9' || l[10] < '0' || l[10] > '9' || l[11] < '0' || l[11] > '9' || (n > 12 && l[12] != ' ')) return 0;
    p->minor_version = l[7] - '0';
    p->status = (l[9] - '0') * 100 + (l[10] - '0') * 10 + (l[11] - '0');
    if (p->status < 100 || p->status > 599) return 0;
    if (p->status / 100 == 1 || p->status == 204 || p->status == 304) p->no_body = 1;
    return 1;
}

static int header_line(caldera_http_parser *p) {
    const char *l = p->line;
    UINT32 n = p->line_len, v;
    if (is_space((UINT8)l[0])) return HTTP_E_HEADER;                     /* obsolete line folding is refused */
    int has_colon = 0;
    for (UINT32 i = 0; i < n; ++i) { if (l[i] == ':') has_colon = 1; if ((UINT8)l[i] < 0x20 && l[i] != '\t') return HTTP_E_HEADER; if (l[i] == ':' && i == 0) return HTTP_E_HEADER; }
    if (!has_colon) return HTTP_E_HEADER;
    if ((v = header_value(l, n, "content-length"))) {
        UINT32 e = n; while (e > v && is_space((UINT8)l[e - 1])) --e;
        UINT64 len;
        if (!parse_uint(l + v, e - v, &len)) return HTTP_E_FRAMING;
        if (p->saw_length && p->first_length != len) return HTTP_E_FRAMING;   /* conflicting lengths are a smuggling signal */
        p->saw_length = 1; p->first_length = len;
        p->has_length = 1; p->content_length = len;
    } else if ((v = header_value(l, n, "transfer-encoding"))) {
        /* Only "chunked" is understood. Anything else (gzip, deflate, ...) means we cannot frame the body safely. */
        UINT32 e = n; while (e > v && is_space((UINT8)l[e - 1])) --e;
        int is_chunked = e - v == 7 && lower((UINT8)l[v]) == 'c' && lower((UINT8)l[v + 1]) == 'h' && lower((UINT8)l[v + 2]) == 'u' &&
                         lower((UINT8)l[v + 3]) == 'n' && lower((UINT8)l[v + 4]) == 'k' && lower((UINT8)l[v + 5]) == 'e' && lower((UINT8)l[v + 6]) == 'd';
        if (!is_chunked) return HTTP_E_FRAMING;
        p->chunked = 1;
    } else if ((v = header_value(l, n, "connection"))) {
        if (n - v >= 5 && lower((UINT8)l[v]) == 'c' && lower((UINT8)l[v + 1]) == 'l' && lower((UINT8)l[v + 2]) == 'o' && lower((UINT8)l[v + 3]) == 's' && lower((UINT8)l[v + 4]) == 'e') p->connection_close = 1;
    } else if ((v = header_value(l, n, "location"))) {
        UINT32 k = 0; for (; v + k < n && k < sizeof p->location - 1; ++k) p->location[k] = l[v + k]; p->location[k] = 0;
    } else if ((v = header_value(l, n, "content-type"))) {
        UINT32 k = 0; for (; v + k < n && k < sizeof p->content_type - 1; ++k) p->content_type[k] = l[v + k]; p->content_type[k] = 0;
    }
    return HTTP_NEED_MORE;
}

static int deliver(caldera_http_parser *p, const UINT8 *data, UINT32 n) {
    if (n == 0) return 0;
    p->body_received += n;
    if (p->body && p->body(p->ctx, data, n)) return fail(p, HTTP_E_BODY_CALLBACK);
    return 0;
}

int caldera_http_parser_feed(caldera_http_parser *p, const UINT8 *data, UINT32 length) {
    if (!p || (!data && length)) return HTTP_E_STATE;
    if (p->state == H_ERROR) return p->error;
    if (p->state == H_DONE) return HTTP_COMPLETE;
    UINT32 i = 0;
    while (i < length) {
        caldera_http_state st = p->state;
        if (st == H_STATUS_LINE || st == H_HEADERS || st == H_CHUNK_SIZE || st == H_CHUNK_END || st == H_TRAILERS) {
            UINT8 c = data[i++];
            if (st == H_STATUS_LINE || st == H_HEADERS || st == H_TRAILERS) if (++p->header_bytes > CALDERA_HTTP_HEADERS_MAX) return fail(p, HTTP_E_TOO_LARGE);
            if (c != '\n') {
                if (p->last_was_cr) { if (p->line_len >= CALDERA_HTTP_LINE_MAX) return fail(p, HTTP_E_TOO_LARGE); p->line[p->line_len++] = '\r'; p->last_was_cr = 0; }   /* a bare CR belongs to the line */
                if (c == '\r') { p->last_was_cr = 1; continue; }
                if (p->line_len >= CALDERA_HTTP_LINE_MAX) return fail(p, HTTP_E_TOO_LARGE);
                p->line[p->line_len++] = (char)c;
                continue;
            }
            if (!p->last_was_cr && st != H_STATUS_LINE && st != H_HEADERS && st != H_TRAILERS) return fail(p, HTTP_E_CHUNK);   /* chunk framing needs CRLF */
            p->last_was_cr = 0;
            p->line[p->line_len] = 0;
            UINT32 len = p->line_len;
            p->line_len = 0;
            if (st == H_STATUS_LINE) {
                if (len == 0) continue;                                   /* tolerate blank lines before the status line */
                p->line_len = len;
                int ok = status_line(p);
                p->line_len = 0;
                if (!ok) return fail(p, HTTP_E_STATUS);
                p->state = H_HEADERS;
            } else if (st == H_HEADERS) {
                if (len == 0) {                                           /* the blank line ends the headers */
                    if (p->status / 100 == 1 && p->status != 101) { p->state = H_STATUS_LINE; p->header_bytes = 0; p->no_body = 0; p->chunked = p->has_length = p->saw_length = 0; continue; }   /* 100 Continue: another response follows */
                    if (p->no_body) { p->state = H_DONE; return HTTP_COMPLETE; }
                    if (p->chunked) { if (p->has_length) return fail(p, HTTP_E_FRAMING); p->state = H_CHUNK_SIZE; }   /* both framings at once is ambiguous */
                    else if (p->has_length) {
                        p->remaining = p->content_length;
                        if (p->remaining == 0) { p->state = H_DONE; return HTTP_COMPLETE; }
                        p->state = H_BODY_LENGTH;
                    } else p->state = H_BODY_UNTIL_CLOSE;
                    continue;
                }
                p->line_len = len;
                int r = header_line(p);
                p->line_len = 0;
                if (r < 0) return fail(p, r);
            } else if (st == H_CHUNK_SIZE) {
                UINT64 n;
                if (!parse_hex(p->line, len, &n)) return fail(p, HTTP_E_CHUNK);
                if (p->body_received > CALDERA_HTTP_BODY_MAX - n) return fail(p, HTTP_E_TOO_LARGE);
                if (n == 0) { p->state = H_TRAILERS; p->header_bytes = 0; } else { p->remaining = n; p->state = H_CHUNK_DATA; }
            } else if (st == H_CHUNK_END) {
                if (len != 0) return fail(p, HTTP_E_CHUNK);              /* the CRLF after chunk data must be empty */
                p->state = H_CHUNK_SIZE;
            } else {                                                      /* trailers: ignored until the empty line */
                if (len == 0) { p->state = H_DONE; return HTTP_COMPLETE; }
            }
            continue;
        }
        if (st == H_BODY_LENGTH || st == H_CHUNK_DATA) {
            UINT32 n = length - i;
            if ((UINT64)n > p->remaining) n = (UINT32)p->remaining;
            if (deliver(p, data + i, n)) return p->error;
            i += n; p->remaining -= n;
            if (p->remaining == 0) {
                if (st == H_BODY_LENGTH) { p->state = H_DONE; return HTTP_COMPLETE; }
                p->state = H_CHUNK_END; p->last_was_cr = 0; p->line_len = 0;
            }
            continue;
        }
        if (st == H_BODY_UNTIL_CLOSE) {
            UINT32 n = length - i;
            if (p->body_received > CALDERA_HTTP_BODY_MAX - n) return fail(p, HTTP_E_TOO_LARGE);
            if (deliver(p, data + i, n)) return p->error;
            i += n;
            continue;
        }
        break;
    }
    return p->state == H_DONE ? HTTP_COMPLETE : HTTP_NEED_MORE;
}

int caldera_http_parser_eof(caldera_http_parser *p) {
    if (!p) return HTTP_E_STATE;
    if (p->state == H_DONE) return HTTP_COMPLETE;
    if (p->state == H_ERROR) return p->error;
    if (p->state == H_BODY_UNTIL_CLOSE) { p->state = H_DONE; return HTTP_COMPLETE; }
    return fail(p, HTTP_E_TRUNCATED);
}

UINT32 caldera_http_build_get(char *out, UINT32 capacity, const char *host, const char *path) {
    if (!out || !host || !path || host[0] == 0 || path[0] != '/') return 0;
    for (const char *c = host; *c; ++c) if ((UINT8)*c <= 0x20 || (UINT8)*c >= 0x7F || *c == '/' || *c == '@') return 0;
    for (const char *c = path; *c; ++c) if ((UINT8)*c <= 0x20 || (UINT8)*c >= 0x7F) return 0;   /* the caller must percent-encode */
    static const char tail[] = "\r\nUser-Agent: Caldera/0.1\r\nAccept: */*\r\nConnection: close\r\n\r\n";
    UINT32 n = 0;
    const char *parts[] = { "GET ", path, " HTTP/1.1\r\nHost: ", host, tail };
    for (int p = 0; p < 5; ++p)
        for (const char *c = parts[p]; *c; ++c) { if (n + 1 >= capacity) return 0; out[n++] = *c; }
    out[n] = 0;
    return n;
}
