#ifndef CALDERA_PATH_H
#define CALDERA_PATH_H
#include "../bootloader/uefi.h"

/* Path resolution shared by every system call that takes a path. A path is resolved against the caller's working directory
 * into one absolute, normalised path: repeated slashes collapse, "." disappears, ".." removes the previous component (and
 * stops at the root, as on Unix), and a trailing slash is dropped. Purely lexical: no symlinks exist, and it never touches
 * the filesystem. */
enum { PATH_OK = 0, PATH_E_ARG = -1, PATH_E_TOO_LONG = -2 };
/* `cwd` must itself be absolute (or null, meaning "/"). `out` receives a NUL-terminated absolute path of fewer than `capacity`
 * bytes. Returns PATH_OK, PATH_E_TOO_LONG if the result does not fit, or PATH_E_ARG for an empty path or bad arguments. */
int caldera_path_resolve(const char *cwd, const char *path, char *out, UINT32 capacity);
#endif
