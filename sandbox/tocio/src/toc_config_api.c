/*
 * tocio - plain-C forwarders for the config entry points that take `T **`
 * arguments or a function pointer with them (strict Safe C rejects both). The work is done by the checked
 * cores in toc_config.c (declared in toc_config.h).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_config.h"

toc_result toc_config_parse(const char *yaml, size_t len, const toc_allocator *a,
                            toc_config **out) {
    toc_result rc = TOC_SUCCESS;
    if (!yaml || !out) return TOC_ERROR_INVALID_ARGUMENT;
    *out = NULL;
    *out = toc_config_parse_new(yaml, len, a, &rc);
    return rc;
}

int toc_cfg_view_looks(const toc_node *vnode, const char **names, int max) {
    const toc_node *lk = toc_node_map_get(vnode, "looks");
    const char *s;
    size_t pos = 0, start = 0;
    int n = 0;
    if (!lk || lk->kind != TOC_NODE_SCALAR) return 0;
    s = toc_node_scalar(lk);
    while (n < max && toc_cfg_view_looks_next(lk, &pos, &start))
        names[n++] = s + start;
    return n;
}

void toc_config_set_file_reader(toc_config *cfg, toc_file_reader fn,
                                void *user) {
    if (!cfg) return;
    cfg->reader = fn;
    cfg->reader_user = user;
}
