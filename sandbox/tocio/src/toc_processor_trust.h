/*
 * tocio - processor audited helpers whose legacy contracts (the file
 * reader hook's `char **` out parameter, toc_cfg_view_looks' `const
 * char **` names array) Safe C cannot state. Included only by
 * toc_processor.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_PROCESSOR_TRUST_H
#define TOCIO_PROCESSOR_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

typedef struct proc_looks {
    const char *_Unchecked _Nullable name[8]; /* into the config arena */
} proc_looks;

__unsafe static toc_op_list *_Owned _Nullable new_list_raw(const toc_allocator *a) {
    toc_op_list *l = (toc_op_list *)toc_malloc(a, sizeof(toc_op_list));
    if (l) memset(l, 0, sizeof(*l));
    return l;
}
__unsafe static void proc_list_free(toc_op_list *_Owned list) { toc_op_list_free(list); }

__unsafe static int proc_view_looks(const toc_node *vnode, proc_looks *out) {
    return toc_cfg_view_looks(vnode, (const char **)out->name, 8);
}
__unsafe static const char *_Nullable __null_terminated
proc_look_name(const proc_looks *l, int i) {
    return __unsafe_forge_null_terminated(const char *, l->name[i]);
}

/* Read a FileTransform's LUT through the config's file-reader hook and lower
 * it into `list`. The reader's buffer (allocated with cfg->alloc) is freed
 * here whatever the loader returns. */
__unsafe static toc_result proc_load_file(const toc_config *cfg, toc_op_list *list,
                                          const char *__null_terminated src,
                                          int invert) {
    char *__single data = NULL;
    size_t len = 0;
    toc_result rc = cfg->reader(cfg->reader_user, src, &cfg->alloc, &data, &len);
    if (!TOC_OK(rc)) return rc;
    rc = toc_load_lutfile(list, src, data, len, invert);
    toc_free(&cfg->alloc, data);
    return rc;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_PROCESSOR_TRUST_H */
