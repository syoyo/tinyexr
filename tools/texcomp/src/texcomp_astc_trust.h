/*
 * TinyEXR texcomp - ASTC thread entry trust wrappers.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_ASTC_TRUST_H
#define TINYEXR_TEXCOMP_ASTC_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

static int tc_astc_thread_worker(tc_astc_thread_job *job);

__unsafe static inline int tc_astc_thread_entry(void *arg) {
    return tc_astc_thread_worker((tc_astc_thread_job *)arg);
}

__unsafe static inline int tc_astc_start_thread(thrd_t *tid, tc_astc_thread_job *job) {
    return thrd_create(tid, (thrd_start_t)tc_astc_thread_entry, (void *)job);
}

__unsafe static inline int tc_astc_join_thread(thrd_t tid, int *res) {
    return thrd_join(tid, res);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_TEXCOMP_ASTC_TRUST_H */
