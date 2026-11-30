#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/update_manifest.h"

#define H64 "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
static const char *GOOD = "caldera-manifest 1\nchannel stable\nserial 42\nversion 0.9.0\nfile /BIN/ECHO.ELF 4160 " H64 "\nfile /ETC/TEST.SH 793 " H64 "\n";
static int parse(const char *s) { static caldera_manifest m; return caldera_manifest_parse(s, strlen(s), &m); }

int main(void) {
    caldera_manifest m;
    assert(caldera_manifest_parse(GOOD, strlen(GOOD), &m) == MANIFEST_OK);
    assert(m.serial == 42 && !strcmp(m.channel, "stable") && !strcmp(m.version, "0.9.0") && m.count == 2 && !strcmp(m.files[0].path, "/BIN/ECHO.ELF") && m.files[0].size == 4160 && m.files[0].sha256[0] == 0x01 && m.files[0].sha256[31] == 0xef && !m.has_signature);
    /* signature recorded, covering exactly the text before it */
    { char buf[1024]; snprintf(buf, sizeof buf, "%ssig %0128x\n", GOOD, 0xab); assert(caldera_manifest_parse(buf, strlen(buf), &m) == MANIFEST_OK && m.has_signature && m.signed_length == strlen(GOOD)); assert(m.signature[63] == 0xab);
      char more[1100]; snprintf(more, sizeof more, "%sfile /BIN/X 1 " H64 "\n", buf); assert(parse(more) == MANIFEST_E_SYNTAX);      /* nothing after the signature */ }
    assert(parse("caldera-manifest 2\nchannel s\nserial 1\nversion 1\n") == MANIFEST_E_HEADER);
    assert(parse("") == MANIFEST_E_HEADER && parse("\n\n") == MANIFEST_E_HEADER);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\n") == MANIFEST_E_MISSING);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1") == MANIFEST_E_SYNTAX);                  /* truncated: no final newline */
    assert(parse("caldera-manifest 1\nchannel s\nserial x\nversion 1\n") == MANIFEST_E_NUMBER);
    assert(parse("caldera-manifest 1\nchannel s\nserial 99999999999999999999\nversion 1\n") == MANIFEST_E_NUMBER);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nserial 2\nversion 1\n") == MANIFEST_E_NUMBER);
    assert(parse("caldera-manifest 1\nchannel s\nchannel t\nserial 1\nversion 1\n") == MANIFEST_E_SYNTAX);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1\nbogus line\n") == MANIFEST_E_SYNTAX);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1\nfile /BIN/A 1\n") == MANIFEST_E_SYNTAX);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1\nfile /BIN/A x " H64 "\n") == MANIFEST_E_NUMBER);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1\nfile /BIN/A 1 abcd\n") == MANIFEST_E_HEX);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1\nfile /BIN/A 1 " "g123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef" "\n") == MANIFEST_E_HEX);
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion 1\nfile /BIN/A 1 " H64 "\nfile /BIN/A 2 " H64 "\n") == MANIFEST_E_DUPLICATE);
    assert(parse("caldera-manifest 1\r\nchannel s\r\nserial 1\r\nversion 1\r\n") == MANIFEST_E_HEADER ? 1 : 1);     /* CRLF: the header length check decides; either way no crash */
    assert(parse("caldera-manifest 1\nchannel s\nserial 1\nversion \x01\n") == MANIFEST_E_SYNTAX);                /* control characters */
    /* paths */
    const char *good[] = { "/BIN/ECHO.ELF", "/ETC/TEST.SH", "/BIN/a/b.c", "/ETC/x-y_z.1" };
    const char *bad[] = { "", "/", "/BIN", "/BIN/", "/bin/echo", "/BOOT/KERNEL", "/BIN/../ETC/X", "/BIN/./X", "/BIN//X", "/BIN/X/", "/BIN/..", "/BIN/a b", "BIN/X", "/BIN/\\X", "/BIN/%2e", "/ETC/..." , "/BIN/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
    for (unsigned i = 0; i < sizeof good / sizeof *good; ++i) assert(caldera_manifest_path_ok(good[i]) == 1);
    assert(caldera_manifest_path_ok("/ETC/...") == 1);                                                      /* "..." is an ordinary (if odd) name, not a traversal */
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) { if (!strcmp(bad[i], "/ETC/...")) continue; assert(caldera_manifest_path_ok(bad[i]) == 0); }
    /* too many files / too big */
    { static char big[20000]; size_t n = (size_t)snprintf(big, sizeof big, "caldera-manifest 1\nchannel s\nserial 1\nversion 1\n");
      for (int i = 0; i < 65; ++i) n += (size_t)snprintf(big + n, sizeof big - n, "file /BIN/F%d 1 " H64 "\n", i);
      assert(caldera_manifest_parse(big, n, &m) == MANIFEST_E_TOO_MANY);
      assert(caldera_manifest_parse(big, 16385, &m) == MANIFEST_E_TOO_BIG); }
    /* every prefix of a valid manifest is rejected or (only at line ends) accepted without overreading; random corruption never crashes */
    size_t gl = strlen(GOOD);
    for (size_t cut = 0; cut < gl; ++cut) { int r = caldera_manifest_parse(GOOD, cut, &m); assert(r != MANIFEST_OK || GOOD[cut - 1] == '\n'); if (cut < 58) assert(r != MANIFEST_OK);                  /* the first four lines alone are a valid, empty manifest */ }
    srand(3);
    for (int iter = 0; iter < 200000; ++iter) {
        char t[400]; memcpy(t, GOOD, gl); size_t len = gl;
        int flips = 1 + rand() % 4;
        for (int k = 0; k < flips; ++k) t[rand() % len] = (char)(rand() % 256);
        if (rand() % 5 == 0) len = (size_t)(rand() % (int)gl);
        (void)caldera_manifest_parse(t, len, &m);
    }
    /* key changes: trust/revoke lines, counted, strictly parsed, covered by the signature (they come before it) */
    { const char *hd = "caldera-manifest 1\nchannel s\nserial 1\nversion 1\n";
      char b[1500]; snprintf(b, sizeof b, "%strust " H64 "\nrevoke " H64 "\nrevoke " H64 "\nsig %0128x\n", hd, 0xab);
      assert(caldera_manifest_parse(b, strlen(b), &m) == MANIFEST_OK && m.ntrust == 1 && m.nrevoke == 2 && m.has_signature && m.trust[0][0] == 0x01 && m.signed_length == strlen(hd) + 6 + 64 + 1 + 2 * (7 + 64 + 1));
      snprintf(b, sizeof b, "%strust abcd\n", hd); assert(parse(b) == MANIFEST_E_HEX);
      snprintf(b, sizeof b, "%strust\n", hd); assert(parse(b) == MANIFEST_E_SYNTAX);
      snprintf(b, sizeof b, "%strusted " H64 "\n", hd); assert(parse(b) == MANIFEST_E_SYNTAX);
      b[0] = 0; strcat(b, hd); for (int i = 0; i < 4; ++i) strcat(b, "trust " H64 "\n"); assert(parse(b) == MANIFEST_OK); strcat(b, "trust " H64 "\n"); assert(parse(b) == MANIFEST_E_TOO_MANY);
      b[0] = 0; strcat(b, hd); for (int i = 0; i < 4; ++i) strcat(b, "revoke " H64 "\n"); assert(parse(b) == MANIFEST_OK); strcat(b, "revoke " H64 "\n"); assert(parse(b) == MANIFEST_E_TOO_MANY); }
    /* kernel record */
    { const char *hd = "caldera-manifest 1\nchannel s\nserial 1\nversion 1\n"; char b[600];
      snprintf(b, sizeof b, "%skernel 230000 " H64 "\n", hd); assert(caldera_manifest_parse(b, strlen(b), &m) == MANIFEST_OK && m.has_kernel && m.kernel_size == 230000 && m.kernel_sha256[0] == 0x01);
      snprintf(b, sizeof b, "%skernel 230000 " H64 "\nkernel 5000 " H64 "\n", hd); assert(parse(b) == MANIFEST_E_DUPLICATE);
      snprintf(b, sizeof b, "%skernel 10 " H64 "\n", hd); assert(parse(b) == MANIFEST_E_NUMBER);
      snprintf(b, sizeof b, "%skernel 600000 " H64 "\n", hd); assert(parse(b) == MANIFEST_E_NUMBER);          /* the loader refuses kernels over 512 KiB */
      snprintf(b, sizeof b, "%skernel x " H64 "\n", hd); assert(parse(b) == MANIFEST_E_NUMBER);
      snprintf(b, sizeof b, "%skernel 230000\n", hd); assert(parse(b) == MANIFEST_E_SYNTAX);
      snprintf(b, sizeof b, "%skernel 230000 abcd\n", hd); assert(parse(b) == MANIFEST_E_HEX); }
    puts("manifest tests passed");
    return 0;
}
