#ifndef CALDERA_HTTP_H
#define CALDERA_HTTP_H
#include "../bootloader/uefi.h"

/* HTTP/1.1 client pieces, independent of any transport: a request builder and a streaming response parser. The parser is
 * fed whatever bytes TCP delivers, in any split, and hands body bytes to a callback. Plain HTTP only (no TLS yet); no
 * redirects, compression, caching or keep-alive (requests say "Connection: close"). All input is untrusted: header lines,
 * header count and sizes, numbers and chunk framing are bounded and checked. */
#define CALDERA_HTTP_LINE_MAX 512u          /* one header or status line, without the CRLF */
#define CALDERA_HTTP_HEADERS_MAX 16384u     /* all headers together */
#define CALDERA_HTTP_BODY_MAX 0x7FFFFFFFFFFFFFFFull

enum { HTTP_NEED_MORE = 0, HTTP_COMPLETE = 1, HTTP_E_STATUS = -1, HTTP_E_HEADER = -2, HTTP_E_TOO_LARGE = -3, HTTP_E_CHUNK = -4,
       HTTP_E_TRUNCATED = -5, HTTP_E_BODY_CALLBACK = -6, HTTP_E_FRAMING = -7, HTTP_E_STATE = -8 };

typedef int (*caldera_http_body_fn)(void *ctx, const UINT8 *data, UINT32 length);   /* return nonzero to abort */

typedef enum { H_STATUS_LINE, H_HEADERS, H_BODY_LENGTH, H_BODY_UNTIL_CLOSE, H_CHUNK_SIZE, H_CHUNK_DATA, H_CHUNK_END, H_TRAILERS, H_DONE, H_ERROR } caldera_http_state;

typedef struct {
    caldera_http_state state;
    int error;
    int status;                       /* e.g. 200; 0 until the status line is parsed */
    int minor_version;
    int chunked, has_length, no_body, connection_close;
    UINT64 content_length, remaining;
    UINT64 body_received;
    UINT32 header_bytes;
    char line[CALDERA_HTTP_LINE_MAX + 2]; UINT32 line_len; int last_was_cr;
    int saw_length; UINT64 first_length;
    caldera_http_body_fn body; void *ctx;
    char location[128];               /* Location header, truncated (for the caller to decide about redirects) */
    char content_type[64];
} caldera_http_parser;

/* `head_request` is nonzero if the response answers a HEAD (it has headers but no body). */
void caldera_http_parser_init(caldera_http_parser *p, caldera_http_body_fn body, void *ctx, int head_request);
/* Feed received bytes. Returns HTTP_NEED_MORE, HTTP_COMPLETE (the message is finished; extra bytes are ignored), or an error. */
int caldera_http_parser_feed(caldera_http_parser *p, const UINT8 *data, UINT32 length);
/* The connection closed. Completes a read-until-close body; anything else unfinished is a truncation error. */
int caldera_http_parser_eof(caldera_http_parser *p);

/* "GET <path> HTTP/1.1" with Host and Connection: close. Returns the length, or 0 if it does not fit or if host or path contain
 * anything that could inject headers (control characters, spaces in the path, a missing leading slash). */
UINT32 caldera_http_build_get(char *out, UINT32 capacity, const char *host, const char *path);
#endif
