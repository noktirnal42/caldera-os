#ifndef CALDERA_UPDATE_MANIFEST_H
#define CALDERA_UPDATE_MANIFEST_H
#include <stddef.h>
#include <stdint.h>
/* The Caldera Update manifest (docs/UPDATES.md): a small text file, one record per line. Parsing is pure and freestanding so the same code runs
 * in the `update` program and in host tests. The parser is strict: anything unexpected is an error, because a manifest decides which files
 * the system replaces.
 *
 *   caldera-manifest 1
 *   channel stable
 *   serial 42
 *   version 0.9.0
 *   file /BIN/ECHO.ELF 4160 <64 hex digits of SHA-256>
 *   kernel <size> <64 hex digits> (optional: a complete kernel image, at most 512 KiB, to stage into the inactive boot slot; served as /files/KERNEL.BIN)
 *   loader <size> <64 hex digits> (optional: a complete boot-loader image, 512 B to 1 MiB, to replace \EFI\BOOT\BOOTAA64.EFI; served as /files/LOADER.EFI)
 *   trust <64 hex digits>         (optional, up to 4: an Ed25519 key to start trusting; see kernel/update_trust.h)
 *   revoke <64 hex digits>        (optional, up to 4: a key to stop trusting for ever)
 *   sig <128 hex digits>          (optional until Ed25519 verification exists; ignored by the parser except for recording where it starts)
 */
#define CALDERA_MANIFEST_MAX_FILES 64
#define CALDERA_MANIFEST_PATH_MAX 64
#define CALDERA_MANIFEST_MAX_BYTES 16384u
#define CALDERA_MANIFEST_MAX_KEYS 4
enum { MANIFEST_OK = 0, MANIFEST_E_TOO_BIG = -1, MANIFEST_E_HEADER = -2, MANIFEST_E_SYNTAX = -3, MANIFEST_E_PATH = -4, MANIFEST_E_DUPLICATE = -5,
       MANIFEST_E_TOO_MANY = -6, MANIFEST_E_MISSING = -7, MANIFEST_E_NUMBER = -8, MANIFEST_E_HEX = -9 };
typedef struct { char path[CALDERA_MANIFEST_PATH_MAX]; uint64_t size; uint8_t sha256[32]; } caldera_manifest_file;
typedef struct {
    char channel[16], version[24];
    uint64_t serial;
    caldera_manifest_file files[CALDERA_MANIFEST_MAX_FILES]; unsigned count;
    int has_kernel; uint64_t kernel_size; uint8_t kernel_sha256[32];
    int has_loader; uint64_t loader_size; uint8_t loader_sha256[32];   /* optional: a complete boot-loader image, served as /files/LOADER.EFI */
    uint8_t trust[CALDERA_MANIFEST_MAX_KEYS][32]; unsigned ntrust;        /* key changes carried by the (signed) manifest */
    uint8_t revoke[CALDERA_MANIFEST_MAX_KEYS][32]; unsigned nrevoke;
    int has_signature; uint8_t signature[64]; size_t signed_length;     /* the signature covers text[0 .. signed_length) */
} caldera_manifest;

int caldera_manifest_parse(const char *text, size_t length, caldera_manifest *m);
/* A path the updater may replace: absolute, under /BIN/ or /ETC/, no "..", no empty or dot components, only [A-Za-z0-9._-] plus '/', at most 63 bytes. */
int caldera_manifest_path_ok(const char *path);
const char *caldera_manifest_error(int code);
#endif
