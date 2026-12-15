/*
 * TinyEXR - B44 once-init wrappers (plain C11).
 *
 * exr_once_begin/load/finish are static inline atomic helpers in
 * exr_internal.h; Safe C cannot call them from the checked B44 unit
 * (their _Atomic pointer has no ownership contract), so the thin
 * wrappers live here outside the ratchet.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

int b44_once_begin(exr_atomic_long *state) {
    return exr_once_begin(state);
}

long b44_once_load(const exr_atomic_long *state) {
    return exr_once_load(state);
}

void b44_once_finish(exr_atomic_long *state) {
    exr_once_finish(state);
}
