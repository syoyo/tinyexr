/*
 * tocio - plain-C forwarders of the hosted loader: toc_config_load_file
 * (`toc_config **` out) and the default file reader (a toc_file_reader, whose
 * type has `T **` parameters), which strict Safe C rejects. The work is done
 * by the checked cores in toc_stdio.c. Hosted only: empty in freestanding and
 * WASM builds, which leave out toc_stdio.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_config.h"

#if !defined(TOC_FREESTANDING) && !defined(__EMSCRIPTEN__)

/* file reader: user = config base directory (NUL-terminated, owned by arena) */
static toc_result default_reader(void *user, const char *name,
                                 const toc_allocator *a, char **data,
                                 size_t *len) {
    toc_result rc = TOC_SUCCESS;
    size_t n = 0;
    char *buf;
    if (!name) return TOC_ERROR_INVALID_ARGUMENT;
    buf = toc_stdio_read_rel((const char *)user, name, a, &n, &rc);
    if (!buf) return rc;
    *data = buf;
    *len = n;
    return TOC_SUCCESS;
}

toc_result toc_config_load_file(const char *path, const toc_allocator *a,
                                toc_config **out) {
    toc_result rc = TOC_SUCCESS;
    toc_config *cfg;
    int parsed = 0;
    if (!path || !out) return TOC_ERROR_INVALID_ARGUMENT;
    cfg = toc_stdio_load_config(path, a, &rc, &parsed);
    if (parsed) *out = cfg; /* NULL on a parse failure, as before */
    if (!cfg) return rc;
    /* install a reader rooted at the config's directory */
    toc_config_set_file_reader(cfg, default_reader, toc_stdio_config_dir(cfg, path));
    return TOC_SUCCESS;
}

#endif
