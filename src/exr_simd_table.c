/*
 * TinyEXR - the SIMD dispatch table's definition (scalar defaults).
 *
 * exr_simd_init() / exr_simd_force() in exr_cpu.c upgrade the entries. The
 * static initializer of kernel addresses stays plain C11: strict Safe C
 * (-fsafe-c) checks a kernel only when it is called by name, so exr_cpu.c
 * stores addresses only from audited __unsafe functions.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

exr_simd_vtbl exr_simd = {
    exr_half_to_float_scalar, exr_float_to_half_scalar,
    exr_interleave_scalar, exr_predictor_decode_scalar,
    exr_predictor_encode_scalar, exr_u8_to_f32_scalar,
    exr_u16_to_f32_scalar, exr_f32_to_u8_scalar,
    exr_f32_to_u16_scalar, exr_axpy_scalar, exr_mat3_scalar,
    exr_adler32_scalar, exr_zx_join16_scalar, exr_zx_join32_scalar
};
