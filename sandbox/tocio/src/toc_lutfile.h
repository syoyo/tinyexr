/*
 * tocio - checked cores of the file-LUT loaders (toc_lutfile.c, toc_clf.c,
 * toc_csp.c).
 *
 * A non-legacy header, so strict translation units see the bounds of the
 * text span. toc_internal.h keeps the legacy entry points toc_load_lutfile /
 * toc_load_clf / toc_load_csp, which forward to these.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_LUTFILE_H_
#define TOCIO_LUTFILE_H_

#include <stddef.h>

#include "../../../src/safec.h"
#include "toc_internal.h"

/* Stock clang warns (-Wnullability-completeness) on a header that marks some
 * pointers _Nullable and leaves the rest unmarked; Safe C assumes non-null by
 * default, so this pragma matches (and Safe C accepts it). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

#ifndef __SAFE_C__
/* Plain-C declarations; strict Safe C uses toc_contracts.h instead. */
typedef struct {
    char *_Nullable data;
    size_t len;
} toc_clf_file;
typedef toc_result (*toc_clf_reader)(void *user, const char *__null_terminated name,
    const toc_allocator *a, toc_clf_file *out);
toc_result toc_clf_load_r(toc_op_list *list, const char *data, size_t len,
                          toc_clf_reader _Nullable reader, void *_Nullable user, int depth);
toc_result toc_load_lutfile_r(toc_op_list *list,
                              const char *_Nullable __null_terminated name _Noescape,
                              const char *_Nullable __counted_by_or_null(len) data,
                              size_t len, int invert, toc_clf_reader _Nullable reader,
                              void *_Nullable user, int depth);
#endif

/* Parse data[0..len) and append its ops to list. `depth` bounds nested
 * <Reference> resolution (0 at the outer file). */
toc_result toc_clf_load(toc_op_list *list, const char *__counted_by(len) data, size_t len);
toc_result toc_csp_load(toc_op_list *list, const char *__counted_by(len) data, size_t len);

/* Free a sample array from toc_sc_alloc_f32 that was not handed to
 * toc_op_list_own (NULL is ignored). */
static inline void toc_lutfile_free(const toc_allocator *a, float *_Nullable p) {
    toc_sc_free_floats(a, p);
}

/* Hand a sample array to the list (toc_op_list_own); 0 on OOM, when the
 * caller still owns it. */
static inline int toc_lutfile_own(toc_op_list *list, float *p) {
    return toc_op_list_own(list, p);
}

/* Append an op (toc_op_list_push); NULL on OOM or a full list. The op
 * stays owned by the list. */
static inline toc_op *_Nullable toc_lutfile_push(toc_op_list *list, toc_op_kind kind) {
    return toc_op_list_push(list, kind);
}

/* Point a LUT op at a sample array already handed to toc_lutfile_own: the
 * op borrows it from the list (tocio.h: "borrowed from the op list"). */
void toc_lutfile_set_lut1d(toc_op *op, const float *data);
void toc_lutfile_set_lut3d(toc_op *op, const float *data);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_LUTFILE_H_ */
