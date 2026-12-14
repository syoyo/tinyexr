/*
 * tocio - hosted stdio convenience layer (the ONLY <stdio.h> translation unit;
 * excluded from the freestanding core). Loads a config from a path and installs
 * a default file reader that resolves FileTransform LUTs relative to the config
 * directory.
 *
 * Strict Safe C. The public entry point (toc_config_load_file, `T **` out) and
 * the reader callback (its function type has `T **` parameters) are plain-C
 * forwarders in toc_stdio_api.c over the checked cores here.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_config.h"

#include <stdio.h>

/* n bytes from the allocator (caller frees with buf_free), or NULL. */
__unsafe static char *_Owned _Nullable __counted_by(n) buf_alloc(const toc_allocator *a,
                                                                 size_t n) {
    void *__single p = toc_malloc(a, n ? n : 1);
    __unsafe { return __unsafe_forge_bidi_indexable(char *, p, p ? n : 0); }
}
/* Return a buffer to the allocator it came from. */
__unsafe static void buf_free(const toc_allocator *a, char *_Owned buf) {
    toc_free(a, (void *)buf);
}

/* The whole file at `path` in a fresh allocation from `a` (NUL-terminated,
 * *out_len bytes before the terminator), or NULL with *rc set. */
static char *_Owned _Nullable __counted_by(*out_len)
read_whole_file(const char *__null_terminated path, const toc_allocator *a,
                size_t *out_len, toc_result *rc) {
    FILE *f = fopen(path, "rb");
    long sz;
    size_t n, got;
    char *_Owned buf;
    if (!f) { *rc = TOC_ERROR_IO; return NULL; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); *rc = TOC_ERROR_IO; return NULL; }
    sz = ftell(f);
    if (sz < 0) { fclose(f); *rc = TOC_ERROR_IO; return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); *rc = TOC_ERROR_IO; return NULL; }
    n = (size_t)sz;
    buf = buf_alloc(a, n + 1);
    if (!buf) { fclose(f); *rc = TOC_ERROR_OUT_OF_MEMORY; return NULL; }
    got = fread(buf, 1, n, f);
    fclose(f);
    if (got != n) { buf_free(a, buf); *rc = TOC_ERROR_IO; return NULL; }
    buf[n] = 0;
    *out_len = n;
    *rc = TOC_SUCCESS;
    return buf;
}

/* Does name[0..n) contain `pat` (pl bytes) at byte i? */
static int has_at(const char *__counted_by(n) name, size_t n, size_t i,
                  const char *__counted_by(pl) pat, size_t pl) {
    size_t k;
    if (i > n || pl > n - i) return 0;
    for (k = 0; k < pl; ++k)
        if (name[i + k] != pat[k]) return 0;
    return 1;
}
static int contains(const char *__counted_by(n) name, size_t n,
                    const char *__counted_by(pl) pat, size_t pl) {
    size_t i;
    for (i = 0; i < n; ++i)
        if (has_at(name, n, i, pat, pl)) return 1;
    return 0;
}

/* file reader: dir = config base directory (NUL-terminated, owned by arena) */
char *_Owned _Nullable __counted_by(*len) toc_stdio_read_rel(const char *_Nullable __null_terminated dir,
                                          const char *__null_terminated name,
                                          const toc_allocator *a, size_t *len,
                                          toc_result *rc) {
    char path[1024];
    size_t dl = dir ? toc_strlen(dir) : 0, nl = toc_strlen(name), p = 0, i;
    const char *nm = __null_terminated_to_indexable(name);
    /* Basic path-containment hardening: no absolute paths, no NUL, no
     * traversal via ".." components, no backslashes. */
    if (nl == 0 || nm[0] == '/' || has_at(nm, nl, 0, "..", 2) ||
        contains(nm, nl, "/..", 3) || contains(nm, nl, "../", 3)) {
        *rc = TOC_ERROR_INVALID_ARGUMENT;
        return NULL;
    }
    for (i = 0; i < nl; ++i) {
        if (nm[i] == '\\') {
            *rc = TOC_ERROR_INVALID_ARGUMENT;
            return NULL;
        }
    }
    if (dl == 0) {
        if (nl + 1 > sizeof(path)) { *rc = TOC_ERROR_IO; return NULL; }
        memcpy(path, nm, nl);
        path[nl] = 0;
    } else {
        const char *dr = __null_terminated_to_indexable(dir);
        if (dl + 1 + nl + 1 > sizeof(path)) { *rc = TOC_ERROR_IO; return NULL; }
        memcpy(path, dr, dl); p = dl;
        path[p++] = '/';
        memcpy(path + p, nm, nl);
        path[p + nl] = 0;
    }
    return read_whole_file(path, a, len, rc);
}

__unsafe static const toc_allocator *_Static sc_default_allocator(void) {
    return toc_default_allocator();
}

toc_config *_Owned _Nullable toc_stdio_load_config(const char *__null_terminated path,
                                                   const toc_allocator *_Nullable a,
                                                   toc_result *rc, int *parsed) {
    const toc_allocator *al = a ? a : sc_default_allocator();
    char *_Owned text;
    size_t len = 0;
    toc_config *_Owned cfg;
    *parsed = 0;
    text = read_whole_file(path, al, &len, rc);
    if (!text) return NULL;
    *parsed = 1;
    cfg = toc_config_parse_new(text, len, al, rc);
    buf_free(al, text);
    return cfg;
}

/* Copy s[0..n) into the config's arena (toc_arena_strndup). */
__unsafe static char *_Nullable cfg_strndup(toc_config *cfg, const char *__null_terminated s,
                                            size_t n) {
    return toc_arena_strndup(&cfg->ar, s, n);
}

char *_Nullable toc_stdio_config_dir(toc_config *cfg, const char *__null_terminated path) {
    const char *ps = __null_terminated_to_indexable(path);
    size_t n = toc_strlen(path), i, slash = 0;
    int found = 0;
    for (i = 0; i < n; ++i)
        if (ps[i] == '/') { slash = i; found = 1; }
    if (found) return cfg_strndup(cfg, path, slash);
    return cfg_strndup(cfg, ".", 1);
}
