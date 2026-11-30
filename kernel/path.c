#include "path.h"

int caldera_path_resolve(const char *cwd, const char *path, char *out, UINT32 capacity) {
    if (!path || !out || capacity < 2 || path[0] == 0) return PATH_E_ARG;
    if (!cwd) cwd = "/";
    if (cwd[0] != '/') return PATH_E_ARG;
    UINT32 len = 1;                                        /* `out` always holds an absolute path: "/" plus components */
    out[0] = '/'; out[1] = 0;
    /* Two inputs, processed in order: the cwd (only for a relative path), then the path itself. */
    const char *parts[2];
    int count = 0;
    if (path[0] != '/') parts[count++] = cwd;
    parts[count++] = path;
    for (int pi = 0; pi < count; ++pi) {
        const char *s = parts[pi];
        while (*s) {
            while (*s == '/') ++s;
            const char *start = s;
            while (*s && *s != '/') ++s;
            UINT32 n = (UINT32)(s - start);
            if (n == 0) break;
            if (n == 1 && start[0] == '.') continue;
            if (n == 2 && start[0] == '.' && start[1] == '.') {            /* up one component, but never above the root */
                while (len > 1 && out[len - 1] != '/') --len;              /* drop the name... */
                if (len > 1) --len;                                        /* ...and the slash before it */
                out[len] = 0;
                continue;
            }
            UINT32 need = (len > 1 ? 1u : 0u) + n;                         /* a separator unless we are at the root */
            if (len + need + 1 > capacity) return PATH_E_TOO_LONG;
            if (len > 1) out[len++] = '/';
            for (UINT32 i = 0; i < n; ++i) out[len++] = start[i];
            out[len] = 0;
        }
    }
    return PATH_OK;
}
