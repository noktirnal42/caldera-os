#ifndef CALDERA_PKG_H
#define CALDERA_PKG_H
#include <stddef.h>
#include <stdint.h>
/* Caldera packages (`.cap` on the volume, whose names allow three extension letters; the magic is "CAPP"): one file holding a signed manifest and the files it lists. Layout: "CAPP", the manifest length (u32, little-endian, 1..PKG_MAX_MANIFEST), the manifest text, a 64-byte Ed25519 signature
 * of exactly those manifest bytes, then every file's bytes in manifest order. The manifest binds the contents (SHA-256 and size per file); the signature binds the manifest; the installer (user/pkg.c) accepts only a
 * signature by a key in /ETC/PKG.KEY (the same key-file format as /ETC/UPDATE.KEY). Manifest text, one item per line, in this order, ASCII only:
 *     caldera-package 1
 *     name NAME                 1-8 characters of A-Z 0-9 _ (it becomes the folder /APPS/NAME)
 *     version N                 a positive decimal integer without leading zeros, at most 2147483647
 *     caps gui,net,...          optional; any of debug spawn net time gui screen (what the program asks to be allowed; recorded, not yet enforced at launch)
 *     file PATH SIZE SHA256     1 to PKG_MAX_FILES lines: PATH has 1-3 components of 1-12 characters from A-Za-z0-9_.- (no component starts with '.'), SIZE is at most PKG_MAX_FILE, SHA256 is 64 lowercase hex digits
 * No blank lines, no carriage returns, no duplicate paths (ignoring case: the volume does), total size at most PKG_MAX_TOTAL. Pure code: parsing and rules only, no I/O. */
#define PKG_MAX_MANIFEST 4096u
#define PKG_MAX_FILES 32u
#define PKG_MAX_FILE 262144u
#define PKG_MAX_TOTAL 1048576u
#define PKG_PATH 41
enum { PKG_OK = 0, PKG_E_SYNTAX = -1, PKG_E_NAME = -2, PKG_E_VERSION = -3, PKG_E_PATH = -4, PKG_E_SIZE = -5, PKG_E_TOOMANY = -6, PKG_E_DUP = -7, PKG_E_CAPS = -8, PKG_E_EMPTY = -9, PKG_E_ARCHIVE = -10 };
typedef struct { char path[PKG_PATH]; uint32_t size; uint8_t sha[32]; } pkg_file;
typedef struct { char name[9]; uint32_t version, caps; unsigned nfiles; uint32_t total; pkg_file f[PKG_MAX_FILES]; } pkg_manifest;
int pkg_parse(const char *text, size_t length, pkg_manifest *out);                      /* PKG_OK or the first error found, in reading order; *out is meaningful only on success */
int pkg_valid_name(const char *s);                                                      /* 1 if s is a legal package name */
int pkg_valid_path(const char *s);                                                      /* 1 if s is a legal file path inside a package */
int pkg_archive_header(const uint8_t *buf, size_t n, uint32_t *manifest_len);          /* the first 8 bytes: PKG_OK and the manifest length, or PKG_E_ARCHIVE */
#endif
