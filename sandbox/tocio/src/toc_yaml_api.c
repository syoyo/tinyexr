/*
 * tocio - plain-C forwarder for toc_yaml_parse, whose `toc_node **` out
 * parameter strict Safe C rejects. The parser is the checked core
 * toc_yaml_parse_tree in toc_yaml.c (declared in toc_config.h).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_config.h"

toc_result toc_yaml_parse(const char *text, size_t len, toc_arena *ar,
                          toc_node **out_root, int *err_line) {
    toc_result rc = TOC_SUCCESS;
    toc_node *root = toc_yaml_parse_tree(ar, text, len, &rc, err_line);
    /* *out_root receives the tree on success; on error its value is
     * unspecified (never a partial tree a caller could walk). */
    if (TOC_OK(rc)) *out_root = root;
    return rc;
}
