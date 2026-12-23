/*
 * tocio - the interpreter SIMD dispatch table's definition (scalar defaults).
 *
 * toc_simd_init() / toc_simd_force() in toc_interp.c upgrade the entries. The
 * static initializer of kernel addresses stays plain C11: strict Safe C
 * (-fsafe-c) checks a kernel only when it is called by name, so toc_interp.c
 * stores addresses through the plain-C helpers in toc_platform.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"

toc_simd_vtbl toc_simd = {toc_matrix_batch_scalar, toc_range_batch_scalar,
                          toc_exponent_batch_scalar, toc_log_batch_scalar,
                          toc_logcam_batch_scalar,   toc_explin_batch_scalar,
                          toc_cdl_batch_scalar};
