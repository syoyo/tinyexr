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

void toc_config_set_file_reader(toc_config *cfg, toc_file_reader fn,
                                void *user) {
    if (!cfg) return;
    cfg->reader = fn;
    cfg->reader_user = user;
}
