/*
 * exr_eb1 — portable pure-C11 error-bounded floating-point block codec.
 *
 * Self-contained: depends only on C11 <stdint.h>/<stddef.h>/<string.h>.
 * No libm, no FMA/fast-math, no UB, deterministic (bit-identical across
 * x86/ARM/WASM), no internal allocation (caller provides output + scratch),
 * hostile-input safe (explicit length checks + overflow checks), scalar
 * source-of-truth. Works standalone or as a TinyEXR EXR-chunk payload.
 *
 * Algorithm ("C11 SZ3-style", minimal):
 *   per-sample reconstructed-data-driven Lorenzo-1 predictor
 *     x̂ = rec[left] + rec[up] − rec[upLeft]   (clamped finite; edges adjusted)
 *   uniform quantization with guaranteed bound, step δ = 2·eps_abs:
 *     q = round((x − x̂) / δ);  x̂_rec = x̂ + q·δ
 *   SAFE-ROUNDING (LC-style): a sample is only quantized if, in double,
 *     |x − x̂_rec| <= eps_abs  can be verified; otherwise it is emitted on a
 *     LOSSLESS EXCEPTION LIST (original 32-bit pattern) → bound always holds.
 *   non-finite (NaN/±Inf) and ±0/subnormal originals are handled safely;
 *   non-finite originals are losslessly preserved (exception list); finite
 *   bound applies to finite samples. Prediction chain uses reconstructed
 *   values on both sides (recoverable recursive scanning); exceptional
 *   samples contribute 0 to prediction on both sides.
 *   stream = header + zigzag-varint codes + (index+bits) exception list.
 *   STORE-RAW-IF-BIGGER: if the coded stream would not be smaller than raw
 *     (n*4 bytes), emit raw original 32-bit words instead (trivially in-bound).
 * REVERSIBLE mode: bit-exact lossless (raw original words); satisfies bound.
 *
 * Entropy/second-stage (e.g. zstd/deflate) may be applied OUTSIDE this module
 * to the produced stream; this module itself pulls in no compression library.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_EB1_H
#define EXR_EB1_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXR_EB1_VERSION 1u

typedef enum {
    EXR_EB1_REVERSIBLE = 0, /* bit-exact lossless */
    EXR_EB1_ABS = 1,        /* pointwise |x - x̂| <= eps_abs for finite x */
    EXR_EB1_REL = 2         /* pointwise |x - x̂| <= eps_rel * |x| (no libm; exception fallback) */
} exr_eb1_mode;

typedef enum {
    EXR_EB1_OK = 0,
    EXR_EB1_ERR_ARG = 1,
    EXR_EB1_ERR_CAPACITY = 2,
    EXR_EB1_ERR_CORRUPT = 3,
    EXR_EB1_ERR_OVERFLOW = 4
} exr_eb1_result;

/* Worst-case output bytes for `n` float32 samples. */
size_t exr_eb1_bound_f32(size_t n);

/* Scratch floats required (n). Returned scratch is caller-owned; not written
 * out. `scratch` must hold at least `nx*ny` floats. */
size_t exr_eb1_scratch_f32(size_t n);

/* Compress a contiguous float32 plane of nx*ny samples (row-major, no
 * padding). `eps_abs` finite >= 0 for EXR_EB1_ABS; ignored for REVERSIBLE.
 * Writes <= exr_eb1_bound_f32(nx*ny) bytes. On success *out_len set.
 * On any error *out_len=0, out untouched past what's written, no allocation.
 * in may be any float32 incl. NaN/Inf/±0/subnormal; original bits preserved
 * for losslessly-stored samples. */
exr_eb1_result exr_eb1_compress_f32(const float *in, size_t nx, size_t ny,
                                    exr_eb1_mode mode, float eps_abs,
                                    unsigned char *out, size_t out_cap,
                                    size_t *out_len, float *scratch);

/* As exr_eb1_compress_f32; *maxerr_achieved_out (if non-NULL) receives the
 * actual maximum pointwise |x - x̂| over lossy-quantized samples (0 for
 * exceptions/non-finite, REVERSIBLE, store-raw, eps=0); guaranteed
 * <= eps_abs. */
exr_eb1_result exr_eb1_compress_f32_ex(const float *in, size_t nx, size_t ny,
                                    exr_eb1_mode mode, float eps_abs,
                                    unsigned char *out, size_t out_cap,
                                    size_t *out_len, float *scratch,
                                    float *maxerr_achieved_out);

/* Decompress. `out_cap_floats` >= nx*ny. scratch >= nx*ny floats.
 * Reconstructed finite samples satisfy |x - x̂| <= eps recorded in stream.
 * No allocation. Fails closed (EXR_EB1_ERR_CORRUPT) on any inconsistency. */
exr_eb1_result exr_eb1_decompress_f32(const unsigned char *in, size_t in_len,
                                      float *out, size_t out_cap_floats,
                                      size_t *nx_out, size_t *ny_out,
                                      float *scratch);


/* Inspect a `XB1` (EXR_COMPRESSION_EB1) chunk payload header (not the
 * incl. the zstd-wrapped XB1Z form via in-tree zstd). Any out pointer may
 * be NULL. Fails closed on
 * corrupt headers. `*maxerr_out` is the per-chunk `maxerr_achieved`
 * (reserved header word at offset 16); `*eps_out` is unused (0; epsilon is
 * an EXR header attribute). */
exr_eb1_result exr_eb1_stream_info(const unsigned char *stream, size_t len,
                                   size_t *nx_out, size_t *ny_out,
                                   int *mode_out, float *eps_out,
                                   float *maxerr_out);

#ifdef __cplusplus
}
#endif

#endif /* EXR_EB1_H */
