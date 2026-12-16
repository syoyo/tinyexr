/*
 * tir - checked inline helpers and core declarations.
 *
 * Included by tir_internal.h *before* its `safe_c legacy` pragma, so strict
 * files see these with their bounds (the legacy region below hides every
 * contract). Only what the checked files call lives here.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TIR_CHECKED_H_
#define TIR_CHECKED_H_

#include <stddef.h>

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Overflow-checked size arithmetic (all hostile-input math goes through it). */
static inline int tir__mul_ok(size_t a, size_t b, size_t *__single out) {
    if (b != 0 && a > (size_t)-1 / b) return 0;
    *out = a * b;
    return 1;
}
static inline int tir__add_ok(size_t a, size_t b, size_t *__single out) {
    if (a > (size_t)-1 - b) return 0;
    *out = a + b;
    return 1;
}
static inline size_t tir__align_up(size_t v, size_t a) {
    return (v + (a - 1)) & ~(a - 1);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TIR_CHECKED_H_ */
