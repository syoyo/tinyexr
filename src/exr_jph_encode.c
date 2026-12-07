/*
 * TinyEXR HTJ2K code-block coefficient traversal and entropy encoding.
 * Derived from OpenJPH (BSD-2-Clause, Aous Naman / Kakadu / UNSW).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_block.h"
#include "exr_jph_entropy_writer.h"
#include "exr_internal.h"

#if defined(EXR_X86)
__unsafe static void jph_enc_proc_pixel_8q_checked(
    const int32_t *__counted_by(16 + 16 * contiguous) row0,
    const int32_t *__counted_by(16) row1, int contiguous,
    uint32_t shift, uint32_t p, int32_t *__counted_by(32) eq,
    int32_t *__counted_by(32) samples, int32_t *__counted_by(8) rho,
    int32_t *__counted_by(8) max_eq, uint64_t *max_val) {
    jph_enc_proc_pixel_8q_avx2(row0, row1, contiguous, shift, p,
                              eq, samples, rho, max_eq, max_val);
}

__unsafe static void jph_enc_context_8q_checked(int initial,
    const int32_t *__counted_by(32) eq, const int32_t *__counted_by(8) rho,
    const int32_t *__counted_by(8) max_eq, int32_t *__counted_by(528) e_line,
    int32_t *__counted_by(528) cx_line, uint32_t group, int *prev_cq,
    int *prev_e, int *prev_cx, int32_t *__counted_by(8) cq,
    int32_t *__counted_by(8) eps, int32_t *__counted_by(8) uq,
    int32_t *__counted_by(8) Uq) {
    jph_enc_context_8q_avx2(initial, eq, rho, max_eq, e_line, cx_line,
                          group, prev_cq, prev_e, prev_cx, cq, eps, uq, Uq);
}

__unsafe static void jph_enc_ms_prep_8q_checked(
    const int32_t *__counted_by(8) rho, const int32_t *__counted_by(8) Uq,
    const int32_t *__counted_by(8) tuple, const int32_t *__counted_by(32) samples,
    int32_t *__counted_by(32) lengths, int32_t *__counted_by(32) words) {
    jph_enc_ms_prep_8q_avx2(rho, Uq, tuple, samples, lengths, words);
}
#endif

static inline void jph_encode_block_prepare_sample(const int64_t *__counted_by(count) plane_data, size_t count,
                                                    uint32_t plane_stride,
                                                    uint32_t cb_x0,
                                                    uint32_t cb_y0, uint32_t x,
                                                    uint32_t y, uint32_t shift,
                                                    uint32_t p, int *rho,
                                                    int *e_qmax, int *e_q,
                                                    uint64_t *s, int bit,
                                                    uint64_t *max_val) {
    (void)count;
    int64_t sample = plane_data[((size_t)cb_y0 + y) * plane_stride + ((size_t)cb_x0 + x)];
    uint64_t mag = jph_abs_i64_to_u64(sample);
    if (max_val && mag > *max_val) *max_val = mag;
    uint64_t t = (sample < 0 ? UINT64_C(0x8000000000000000) : 0u) | (mag << shift);
    uint64_t val = t + t;
    val >>= p;
    val &= ~UINT64_C(1);
    if (val) {
        int eq;
        *rho |= bit;
        eq = 64 - jph_clz64(--val);
        *e_q = eq;
        if (eq > *e_qmax) *e_qmax = eq;
        *s = --val + (t >> 63);
    } else {
        *e_q = 0;
        *s = 0;
    }
}

static inline void jph_encode_block_prepare_sample32(const int64_t *__counted_by(count) plane_data, size_t count,
                                                      uint32_t plane_stride,
                                                      uint32_t cb_x0,
                                                      uint32_t cb_y0,
                                                      uint32_t x, uint32_t y,
                                                      uint32_t shift, uint32_t p,
                                                      int *rho, int *e_qmax,
                                                      int *e_q, uint64_t *s,
                                                      int bit,
                                                      uint64_t *max_val) {
    (void)count;
    int64_t sv = plane_data[((size_t)cb_y0 + y) * plane_stride + ((size_t)cb_x0 + x)];
    uint32_t mag = (uint32_t)jph_abs_i64_to_u64(sv);
    if (max_val) {
        uint64_t absv = (uint64_t)mag;
        if (absv > *max_val) *max_val = absv;
    }
    uint32_t t = (sv < 0 ? UINT32_C(0x80000000) : 0u) | (mag << shift);
    uint32_t val = t + t;
    val >>= p;
    val &= ~UINT32_C(1);
    if (val) {
        int eq;
        *rho |= bit;
        eq = 32 - jph_clz32(--val);
        *e_q = eq;
        if (eq > *e_qmax) *e_qmax = eq;
        *s = (uint64_t)(--val + (t >> 31u));
    } else {
        *e_q = 0;
        *s = 0;
    }
}

/* int32-native variant of jph_encode_block_prepare_sample32: reads the sample
 * straight from an int32 plane (all-HALF path) instead of an int64 plane. The
 * arithmetic is identical to the int64 version's low-32-bit result, so the
 * encoded output is byte-for-byte the same. */
static inline void jph_encode_block_prepare_sample_from32(
    const int32_t *__counted_by(count) plane_data, size_t count, uint32_t plane_stride, uint32_t cb_x0,
    uint32_t cb_y0, uint32_t x, uint32_t y, uint32_t shift, uint32_t p,
    int *rho, int *e_qmax, int *e_q, uint64_t *s, int bit, uint64_t *max_val) {
    (void)count;
    int32_t sv = plane_data[((size_t)cb_y0 + y) * plane_stride + ((size_t)cb_x0 + x)];
    uint32_t mag = (uint32_t)jph_abs_i64_to_u64((int64_t)sv);
    if (max_val) {
        uint64_t absv = (uint64_t)mag;
        if (absv > *max_val) *max_val = absv;
    }
    uint32_t t = (sv < 0 ? UINT32_C(0x80000000) : 0u) | (mag << shift);
    uint32_t val = t + t;
    val >>= p;
    val &= ~UINT32_C(1);
    if (val) {
        int eq;
        *rho |= bit;
        eq = 32 - jph_clz32(--val);
        *e_q = eq;
        if (eq > *e_qmax) *e_qmax = eq;
        *s = (uint64_t)(--val + (t >> 31u));
    } else {
        *e_q = 0;
        *s = 0;
    }
}

#if defined(EXR_X86)
/* Dispatch the SSE2 quad prepare to the int32-native or int64 loader. */
__unsafe static void jph_encode_prepare_quad_dispatch(
    const int64_t *_Nullable __counted_by_or_null(count) plane_data,
    const int32_t *_Nullable __counted_by_or_null(count) plane_data32,
    size_t count, uint32_t stride,
    uint32_t x0, uint32_t y0, uint32_t x, uint32_t y, uint32_t shift,
    uint32_t p, int *rho, int *e_qmax, int *__counted_by(4) e_q, uint64_t *__counted_by(4) s,
    uint64_t *max_val) {
    (void)count;
    if (plane_data32)
        jph_encode_prepare_quad_from32_sse2(plane_data32, stride, x0, y0, x, y,
                                            shift, p, rho, e_qmax, e_q, s,
                                            max_val);
    else if (plane_data)
        jph_encode_prepare_quad_i32_sse2(plane_data, stride, x0, y0, x, y,
                                         shift, p, rho, e_qmax, e_q, s,
                                         max_val);
}
#endif

static inline void jph_encode_block_prepare_sample_fast(
    const int64_t *_Nullable __counted_by_or_null(count) plane_data,
    const int32_t *_Nullable __counted_by_or_null(count) plane_data32, size_t count,
    uint32_t plane_stride, uint32_t cb_x0,
    uint32_t cb_y0, uint32_t x, uint32_t y, uint32_t shift, uint32_t p,
    int use_i32, int *rho, int *e_qmax, int *e_q, uint64_t *s, int bit,
    uint64_t *max_val) {
    if (plane_data32) {
        jph_encode_block_prepare_sample_from32(plane_data32, count, plane_stride,
                                               cb_x0, cb_y0, x, y, shift, p,
                                               rho, e_qmax, e_q, s, bit,
                                               max_val);
    } else if (plane_data && use_i32) {
        jph_encode_block_prepare_sample32(plane_data, count, plane_stride, cb_x0,
                                          cb_y0, x, y, shift, p, rho, e_qmax,
                                          e_q, s, bit, max_val);
    } else if (plane_data) {
        jph_encode_block_prepare_sample(plane_data, count, plane_stride, cb_x0, cb_y0,
                                        x, y, shift, p, rho, e_qmax, e_q, s,
                                        bit, max_val);
    }
}

static inline exr_result jph_encode_uvlc_pair(JphVlcEnc *vlc, const JphEncodeTables *tables, int u_q0,
                                       int u_q1, int initial_line) {
    uint32_t cwd = 0u;
    int cwd_len = 0;
    const JphUvlcEnc *_Nullable a, *_Nullable b;
    if (u_q0 < 0 || u_q1 < 0 || u_q0 >= 75 || u_q1 >= 75)
        return EXR_ERROR_CORRUPT;
    if (initial_line && u_q0 > 0 && u_q1 > 0) {
        if (u_q0 > 2 && u_q1 > 2) {
            if (u_q0 - 2 >= 75 || u_q1 - 2 >= 75) return EXR_ERROR_CORRUPT;
            a = &tables->uvlc[u_q0 - 2];
            b = &tables->uvlc[u_q1 - 2];
            cwd |= (uint32_t)a->pre << cwd_len; cwd_len += a->pre_len;
            cwd |= (uint32_t)b->pre << cwd_len; cwd_len += b->pre_len;
            cwd |= (uint32_t)a->suf << cwd_len; cwd_len += a->suf_len;
            cwd |= (uint32_t)b->suf << cwd_len; cwd_len += b->suf_len;
            cwd |= (uint32_t)a->ext << cwd_len; cwd_len += a->ext_len;
            cwd |= (uint32_t)b->ext << cwd_len; cwd_len += b->ext_len;
            return jph_vlc_enc_encode(vlc, (int)cwd, cwd_len);
        }
        if (u_q0 > 2) {
            a = &tables->uvlc[u_q0];
            cwd |= (uint32_t)a->pre << cwd_len; cwd_len += a->pre_len;
            cwd |= (uint32_t)(u_q1 - 1) << cwd_len; cwd_len++;
            cwd |= (uint32_t)a->suf << cwd_len; cwd_len += a->suf_len;
            cwd |= (uint32_t)a->ext << cwd_len; cwd_len += a->ext_len;
            return jph_vlc_enc_encode(vlc, (int)cwd, cwd_len);
        }
    }
    a = &tables->uvlc[u_q0];
    b = &tables->uvlc[u_q1];
    cwd |= (uint32_t)a->pre << cwd_len; cwd_len += a->pre_len;
    cwd |= (uint32_t)b->pre << cwd_len; cwd_len += b->pre_len;
    cwd |= (uint32_t)a->suf << cwd_len; cwd_len += a->suf_len;
    cwd |= (uint32_t)b->suf << cwd_len; cwd_len += b->suf_len;
    cwd |= (uint32_t)a->ext << cwd_len; cwd_len += a->ext_len;
    cwd |= (uint32_t)b->ext << cwd_len; cwd_len += b->ext_len;
    return jph_vlc_enc_encode(vlc, (int)cwd, cwd_len);
}

static inline exr_result jph_encode_tuple_pair(JphVlcEnc *vlc, uint16_t tuple0,
                                               uint16_t tuple1, int has_second) {
    uint32_t cwd = tuple0 >> 8u;
    int cwd_len = (int)((tuple0 >> 4u) & 7u);
    if (has_second) {
        cwd |= (uint32_t)(tuple1 >> 8u) << cwd_len;
        cwd_len += (int)((tuple1 >> 4u) & 7u);
    }
    return jph_vlc_enc_encode(vlc, (int)cwd, cwd_len);
}

static inline exr_result jph_encode_mag_bits_pair(JphMsEnc *ms, uint64_t s0,
                                                  uint64_t s1, int rho,
                                                  int bit0, int bit1, int Uq,
                                                  uint16_t tuple) {
    int m0 = (rho & bit0) ? Uq - ((tuple & bit0) ? 1 : 0) : 0;
    int m1 = (rho & bit1) ? Uq - ((tuple & bit1) ? 1 : 0) : 0;
    uint64_t cwd;
    int cwd_len;

    if (m0 < 0 || m1 < 0 || m0 >= 64 || m1 >= 64) return EXR_ERROR_CORRUPT;
    if ((m0 | m1) == 0) return EXR_SUCCESS;
    if (m0 == 0) return jph_ms_encode64(ms, s1 & jph_mask64((uint32_t)m1), m1);
    if (m1 == 0) return jph_ms_encode64(ms, s0 & jph_mask64((uint32_t)m0), m0);

    cwd_len = m0 + m1;
    if (cwd_len < 64) {
        cwd = s0 & jph_mask64((uint32_t)m0);
        cwd |= (s1 & jph_mask64((uint32_t)m1)) << (uint32_t)m0;
        return jph_ms_encode64(ms, cwd, cwd_len);
    }

    {
        exr_result rc =
            jph_ms_encode64(ms, s0 & jph_mask64((uint32_t)m0), m0);
        if (rc != EXR_SUCCESS) return rc;
        return jph_ms_encode64(ms, s1 & jph_mask64((uint32_t)m1), m1);
    }
}

static inline exr_result jph_encode_mag_bits_quad(JphMsEnc *ms,
                                                  const uint64_t *__counted_by(4) s, int rho,
                                                  int Uq, uint16_t tuple) {
    exr_result rc;
    rc = jph_encode_mag_bits_pair(ms, s[0], s[1], rho, 1, 2, Uq, tuple);
    if (rc != EXR_SUCCESS) return rc;
    return jph_encode_mag_bits_pair(ms, s[2], s[3], rho, 4, 8, Uq, tuple);
}

#if defined(EXR_X86)
/* Emit one quad's MagSgn bits from the Stage-C precomputed m_n / masked cwd_s
 * (sample-major [k*8+q]); the pair assembly + bit-append match the scalar
 * jph_encode_mag_bits_pair exactly but skip the now-vectorized m_n + masking. */
static inline exr_result jph_emit_mag_quad_pre(JphMsEnc *ms, const int32_t *__counted_by(32) m_n,
    const int32_t *__counted_by(32) cwd_s, int q) {
    /* The MagSgn writer is a continuous bitstream, so emitting the quad's four
     * samples [s0|s1|s2|s3] as one codeword produces the exact same bytes as the
     * per-pair emit but with one ms_encode64 call instead of two. cwd_s is
     * pre-masked to m_n bits, so zero-magnitude samples contribute nothing. */
    int m0 = m_n[q], m1 = m_n[8 + q], m2 = m_n[16 + q], m3 = m_n[24 + q];
    int L;
    if ((unsigned)m0 >= 64u || (unsigned)m1 >= 64u ||
        (unsigned)m2 >= 64u || (unsigned)m3 >= 64u)
        return EXR_ERROR_CORRUPT;       /* also catches negative (wraps high) */
    L = m0 + m1 + m2 + m3;
    if (L == 0) return EXR_SUCCESS;
    if (L < 64) {
        uint64_t cwd = (uint32_t)cwd_s[q];
        cwd |= (uint64_t)(uint32_t)cwd_s[8 + q] << m0;
        cwd |= (uint64_t)(uint32_t)cwd_s[16 + q] << (m0 + m1);
        cwd |= (uint64_t)(uint32_t)cwd_s[24 + q] << (m0 + m1 + m2);
        return jph_ms_encode64(ms, cwd, L);
    }
    /* Rare L>=64: emit per pair (continuous-bitstream equivalent). */
    {
        int pr;
        for (pr = 0; pr < 2; ++pr) {
            int k0 = pr * 2;
            int a0 = m_n[k0 * 8 + q], a1 = m_n[(k0 + 1) * 8 + q];
            uint64_t d0 = (uint32_t)cwd_s[k0 * 8 + q];
            uint64_t d1 = (uint32_t)cwd_s[(k0 + 1) * 8 + q];
            exr_result rc;
            if ((a0 | a1) == 0) continue;
            if (a0 == 0) rc = jph_ms_encode64(ms, d1, a1);
            else if (a1 == 0) rc = jph_ms_encode64(ms, d0, a0);
            else if (a0 + a1 < 64)
                rc = jph_ms_encode64(ms, d0 | (d1 << (uint32_t)a0), a0 + a1);
            else {
                rc = jph_ms_encode64(ms, d0, a0);
                if (rc != EXR_SUCCESS) return rc;
                rc = jph_ms_encode64(ms, d1, a1);
            }
            if (rc != EXR_SUCCESS) return rc;
        }
    }
    return EXR_SUCCESS;
}

/* Build a zero-padded 16x2 int32 tile for the 8-quad AVX2 prepare kernel: tile
 * columns [0,16) map to codeblock columns [xg, xg+16); out-of-range columns and
 * (for odd height) the absent bottom row are zeroed, matching the scalar
 * prepare's treatment of edge samples. tile[0..15]=row y, tile[16..31]=row y+1. */
static inline void jph_enc_build_tile_i32(int32_t *__counted_by(32) tile,
    const int64_t *_Nullable __counted_by_or_null(count) p64,
    const int32_t *_Nullable __counted_by_or_null(count) p32, size_t count,
                                          uint32_t stride, uint32_t x0,
                                          uint32_t y0, uint32_t xg, uint32_t y,
                                          uint32_t width, uint32_t height) {
    (void)count;
    uint32_t cmax = width - xg;          /* real columns in this group (>=1) */
    int has_row1 = (y + 1u < height);
    uint32_t c;
    if (cmax > 16u) cmax = 16u;
    memset(tile, 0, 32 * sizeof(int32_t));
    if (p32) {
        const int32_t *r0 = p32 + (size_t)(y0 + y) * stride + (x0 + xg);
        memcpy(tile, r0, cmax * sizeof(int32_t));
        if (has_row1)
            memcpy(tile + 16,
                   p32 + (size_t)(y0 + y + 1u) * stride + (x0 + xg),
                   cmax * sizeof(int32_t));
    } else if (p64) {
        const int64_t *r0 = p64 + (size_t)(y0 + y) * stride + (x0 + xg);
        const int64_t *r1 = has_row1
            ? p64 + (size_t)(y0 + y + 1u) * stride + (x0 + xg) : NULL;
        for (c = 0; c < cmax; ++c) {
            tile[c] = (int32_t)r0[c];
            if (r1) tile[16 + c] = (int32_t)r1[c];
        }
    }
}

/* AVX2 i32 codeblock encoder (kmax<=30). Functionally identical to the scalar
 * jph_encode_block below but processes the cleanup pass in 8-quad (16-column)
 * batches: one jph_enc_proc_pixel_8q_avx2 call prepares e_q/s/rho/e_qmax for 8
 * quads, then tinyexr's exact scalar bookkeeping + MEL/VLC/MagSgn emit run per
 * quad-pair (byte-identical output). The remaining per-quad bookkeeping is the
 * vectorization target of later stages; here it stays scalar. */
static exr_result jph_encode_block_i32_avx2(
    const JphEncodeTables *tables,
    const int64_t *_Nullable __counted_by_or_null(plane_count) plane64,
    const int32_t *_Nullable __counted_by_or_null(plane_count) plane32,
    size_t plane_count, uint32_t plane_stride,
    uint32_t cb_x0, uint32_t cb_y0, uint32_t cb_w, uint32_t cb_h, uint32_t kmax,
    uint32_t *out_missing_msbs, uint32_t *__counted_by(2) out_lengths,
    uint8_t *__counted_by(out_cap) out_buf,
    size_t out_cap, size_t *out_size) {
    uint8_t ms_buf[65536u];
    uint8_t mel_vlc_buf[3072];
    uint8_t *mel_buf = mel_vlc_buf;
    uint8_t *vlc_buf = mel_vlc_buf + 192;
    uint32_t ms_cap = (uint32_t)sizeof(ms_buf), mel_cap = 192;
    uint32_t vlc_cap = 3072u - 192u;
    uint32_t shift, p, width = cb_w, height = cb_h;
    uint32_t n_vec = (width + 15u) / 16u;
    uint64_t max_val = 0;
    exr_result rc;
    int32_t geq[32], gsa[32], grho[8], gem[8], tile[32];
    int32_t cq8[8], eps8[8], uq8[8], Uq8[8];
    int32_t tuple8[8], m_n[32], cwd_s[32];
    /* Flat E/CX line-state indexed by quad position; the slack covers the
     * unaligned neighbour reads (max_e, proc_cq2) one+ vectors past the end.
     * A 128-wide codeblock yields n_vec<=8 (<=64 quad positions). */
    int32_t e_line[528] = {0};
    int32_t cx_line[528] = {0};
    int prev_cq, prev_e, prev_cx;
    uint32_t xv, xi, y;

    *out_missing_msbs = kmax - 1u;
    p = 31u - kmax;          /* use_i32 path (kmax<=30) guaranteed by caller */
    shift = p;

    JphMelEnc mel = jph_mel_enc_make(mel_buf, mel_cap);
    JphVlcEnc vlc = jph_vlc_enc_make(vlc_buf, vlc_cap);
    JphMsEnc ms = jph_ms_make(ms_buf, ms_cap);

    /* Initial row pair (y=0): tbl0, kappa==1, the min(u_q)>2 MEL, uvlc initial.
     * The context kernel computes c_q/eps/u_q/U_q + line-state for all 8 quads;
     * the serial emit then drives MEL/VLC/MagSgn per quad-pair in scalar order. */
    prev_cq = 0; prev_e = 0; prev_cx = 0;
    for (xv = 0u; xv < n_vec; ++xv) {
        uint32_t xg = xv * 16u;
        if (plane32 && xg + 16u <= width && height > 1u) {
            const int32_t *r0 = plane32 + (size_t)(cb_y0) * plane_stride +
                                 cb_x0 + xg;
            const int32_t *r1 = r0 + plane_stride;
            jph_enc_proc_pixel_8q_checked(r0, r1, 0, shift, p, geq, gsa, grho,
                                       gem, &max_val);
        } else {
            jph_enc_build_tile_i32(tile, plane64, plane32, plane_count, plane_stride,
                                   cb_x0, cb_y0, xg, 0u, width, height);
            jph_enc_proc_pixel_8q_checked(tile, tile + 16, 1, shift, p, geq, gsa,
                                       grho, gem, &max_val);
        }
        jph_enc_context_8q_checked(1, geq, grho, gem, e_line, cx_line, xv,
                                &prev_cq, &prev_e, &prev_cx, cq8, eps8, uq8, Uq8);
        for (int q = 0; q < 8; ++q)
            tuple8[q] = tables->vlc0[(cq8[q] << 8) + (grho[q] << 4) + eps8[q]];
        jph_enc_ms_prep_8q_checked(grho, Uq8, tuple8, gsa, m_n, cwd_s);
        for (xi = 0u; xi < 16u && xg + xi < width; xi += 4u) {
            uint32_t x = xg + xi;
            int q0 = (int)(xi >> 1), q1 = q0 + 1;
            int uq0 = uq8[q0], uq1 = 0;
            uint16_t tuple0 = (uint16_t)tuple8[q0];
            uint16_t tuple1 = 0;

            if (cq8[q0] == 0) {
                rc = jph_mel_enc_encode(&mel, grho[q0] != 0);
                if (rc != EXR_SUCCESS) return rc;
            }
            rc = jph_emit_mag_quad_pre(&ms, m_n, cwd_s, q0);
            if (rc != EXR_SUCCESS) return rc;

            if (x + 2u < width) {
                tuple1 = (uint16_t)tuple8[q1];
                uq1 = uq8[q1];
                if (cq8[q1] == 0) {
                    rc = jph_mel_enc_encode(&mel, grho[q1] != 0);
                    if (rc != EXR_SUCCESS) return rc;
                }
                rc = jph_emit_mag_quad_pre(&ms, m_n, cwd_s, q1);
                if (rc != EXR_SUCCESS) return rc;
            }

            rc = jph_encode_tuple_pair(&vlc, tuple0, tuple1,
                                       x + 2u < width);
            if (rc != EXR_SUCCESS) return rc;

            if (uq0 > 0 && uq1 > 0) {
                int min_uq = uq0 < uq1 ? uq0 : uq1;
                rc = jph_mel_enc_encode(&mel, min_uq > 2);
                if (rc != EXR_SUCCESS) return rc;
            }
            rc = jph_encode_uvlc_pair(&vlc, tables, uq0, uq1, 1);
            if (rc != EXR_SUCCESS) return rc;
        }
    }
    /* Emulate the absent xv=n_vec vector's lane-0 line-state write (the carry-out
     * of the last quad): the last real quad's max_e / proc_cq2 reads position
     * n_vec*8, which the scalar encoder fills via its final lep[0]=e_q3 /
     * lcxp[0]=(rho&8)>>3 store after the last lep/lcxp++. */
    e_line[n_vec * 8] = prev_e;
    cx_line[n_vec * 8] = (prev_cx & 8) >> 3;

    for (y = 2u; y < height; y += 2u) {
        /* Reseed c_q for this row from the previous row's first-vector CX
         * line-state (matches the scalar row-start c_q0 = lcxp[0]+(lcxp[1]<<2));
         * the E/CX line-state itself carries (not reset) as the previous row. */
        prev_cq = cx_line[0] + (cx_line[1] << 2);
        prev_e = 0; prev_cx = 0;
        for (xv = 0u; xv < n_vec; ++xv) {
            uint32_t xg = xv * 16u;
            if (plane32 && xg + 16u <= width && y + 1u < height) {
                const int32_t *r0 = plane32 +
                                    (size_t)(cb_y0 + y) * plane_stride +
                                    cb_x0 + xg;
                const int32_t *r1 = r0 + plane_stride;
                jph_enc_proc_pixel_8q_checked(r0, r1, 0, shift, p, geq, gsa,
                                           grho, gem, &max_val);
            } else {
                jph_enc_build_tile_i32(tile, plane64, plane32, plane_count, plane_stride,
                                       cb_x0, cb_y0, xg, y, width, height);
                jph_enc_proc_pixel_8q_checked(tile, tile + 16, 1, shift, p, geq,
                                           gsa, grho, gem, &max_val);
            }
            jph_enc_context_8q_checked(0, geq, grho, gem, e_line, cx_line, xv,
                                    &prev_cq, &prev_e, &prev_cx, cq8, eps8, uq8,
                                    Uq8);
            for (int q = 0; q < 8; ++q)
                tuple8[q] = tables->vlc1[(cq8[q] << 8) + (grho[q] << 4) +
                                          eps8[q]];
            jph_enc_ms_prep_8q_checked(grho, Uq8, tuple8, gsa, m_n, cwd_s);
            for (xi = 0u; xi < 16u && xg + xi < width; xi += 4u) {
                uint32_t x = xg + xi;
                int q0 = (int)(xi >> 1), q1 = q0 + 1;
                int uq0 = uq8[q0], uq1 = 0;
                uint16_t tuple0 = (uint16_t)tuple8[q0];
                uint16_t tuple1 = 0;

                if (cq8[q0] == 0) {
                    rc = jph_mel_enc_encode(&mel, grho[q0] != 0);
                    if (rc != EXR_SUCCESS) return rc;
                }
                rc = jph_emit_mag_quad_pre(&ms, m_n, cwd_s, q0);
                if (rc != EXR_SUCCESS) return rc;

                if (x + 2u < width) {
                    tuple1 = (uint16_t)tuple8[q1];
                    uq1 = uq8[q1];
                    if (cq8[q1] == 0) {
                        rc = jph_mel_enc_encode(&mel, grho[q1] != 0);
                        if (rc != EXR_SUCCESS) return rc;
                    }
                    rc = jph_emit_mag_quad_pre(&ms, m_n, cwd_s, q1);
                    if (rc != EXR_SUCCESS) return rc;
                }

                rc = jph_encode_tuple_pair(&vlc, tuple0, tuple1,
                                           x + 2u < width);
                if (rc != EXR_SUCCESS) return rc;

                rc = jph_encode_uvlc_pair(&vlc, tables, uq0, uq1, 0);
                if (rc != EXR_SUCCESS) return rc;
            }
        }
        e_line[n_vec * 8] = prev_e;          /* carry-out (see initial row) */
        cx_line[n_vec * 8] = (prev_cx & 8) >> 3;
    }

    if (max_val == 0) {
        *out_missing_msbs = kmax;
        out_lengths[0] = 0u; out_lengths[1] = 0u; *out_size = 0u;
        return EXR_SUCCESS;
    }
    if (max_val >= (UINT64_C(1) << kmax)) return EXR_ERROR_CORRUPT;

    rc = jph_ms_terminate(&ms);
    if (rc != EXR_SUCCESS) return rc;
    JphMelFinish mel_finish = jph_mel_finish(&mel, &vlc);
    if (mel_finish == JPH_MEL_FINISH_ERROR) return EXR_ERROR_CORRUPT;
    if (mel_finish == JPH_MEL_FINISH_VLC_BYTE) jph_vlc_finish_byte(&vlc);

    size_t lcup = jph_write_cleanup_pass(out_buf, out_cap, &ms, &mel, &vlc);
    if (lcup == 0) return EXR_ERROR_CORRUPT;
    out_lengths[0] = (uint32_t)lcup;
    out_lengths[1] = 0;
    *out_size = lcup;
    return EXR_SUCCESS;
}
#endif /* EXR_X86 */

/* Encode one HT codeblock. When plane32 is non-NULL, read samples from the
 * int32 plane (widening to int64 on the fly via a local per-codeblock buffer). */
exr_result jph_encode_block(
    const int64_t *_Nullable __counted_by_or_null(plane_count) plane64,
    const int32_t *_Nullable __counted_by_or_null(plane_count) plane32,
    size_t plane_count, uint32_t plane_stride,
    uint32_t cb_x0, uint32_t cb_y0, uint32_t cb_w, uint32_t cb_h, uint32_t kmax,
    uint32_t *out_missing_msbs, uint32_t *__counted_by(2) out_lengths,
    uint8_t *__counted_by(out_cap) out_buf, size_t out_cap, size_t *out_size) {
    /* Buffer allocation for the three segments */
    uint8_t ms_buf[65536u];
    uint8_t mel_vlc_buf[3072];
    uint8_t *mel_buf = mel_vlc_buf;
    uint8_t *vlc_buf = mel_vlc_buf + 192;
    uint32_t ms_cap = (uint32_t)sizeof(ms_buf), mel_cap = 192;
    uint32_t vlc_cap = 3072u - 192u;
    uint32_t shift, p;
    int use_i32;
    uint64_t max_val = 0;
    exr_result rc;

    if (cb_w == 0 || cb_h == 0) { *out_size = 0; return EXR_SUCCESS; }
    if ((!plane64 && !plane32) || (plane64 && plane32) || !out_missing_msbs ||
        !out_lengths || !out_buf || kmax == 0u || kmax > JPH_MAX_ENCODE_KMAX)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (cb_w > 128u || cb_h > 32u || cb_w > plane_stride ||
        cb_x0 > plane_stride - cb_w || cb_y0 > UINT32_MAX - cb_h ||
        cb_y0 > plane_count / plane_stride)
        return EXR_ERROR_CORRUPT;
    size_t start = (size_t)cb_y0 * plane_stride;
    if (cb_x0 > plane_count - start ||
        !jph_block_destination_fits(cb_w, cb_h, plane_stride, plane_count - start - cb_x0))
        return EXR_ERROR_CORRUPT;
    const JphEncodeTables *tables = jph_encoder_tables();

    /* int32 codeblock data is read natively (no int32->int64 widening) when
     * plane32 is provided; otherwise the int64 plane is the source. */
    const int64_t *plane_data = plane64;
    const int32_t *plane_data32 = plane32;

    /* Missing MSBs, shift and precision are directly computed from Kmax.
     * The max-value scan is folded into the main encode loop below. */
    *out_missing_msbs = kmax - 1u;
    use_i32 = kmax <= 30u;
    p = (use_i32 ? 31u : 63u) - kmax;
    shift = p;
#if defined(EXR_X86)
    /* AVX2 i32 fast path: 8-quad-batched cleanup pass, byte-identical output. */
    if (use_i32 && (exr_cpu_caps() & EXR_SIMD_AVX2))
        return jph_encode_block_i32_avx2(tables, plane64, plane32, plane_count, plane_stride, cb_x0,
                                         cb_y0, cb_w, cb_h, kmax,
                                         out_missing_msbs, out_lengths, out_buf,
                                         out_cap, out_size);
    int use_sse2 = use_i32 && (exr_cpu_caps() & EXR_SIMD_SSE2);
#else
    int use_sse2 = 0;
#endif
    (void)use_sse2;

    /* Initialize encoders */
    JphMelEnc mel = jph_mel_enc_make(mel_buf, mel_cap);
    JphVlcEnc vlc = jph_vlc_enc_make(vlc_buf, vlc_cap);
    JphMsEnc ms = jph_ms_make(ms_buf, ms_cap);

    uint8_t e_val[513] = {0};
    uint8_t cx_val[513] = {0};
    uint8_t *lep = e_val; lep[0] = 0;
    uint8_t *lcxp = cx_val; lcxp[0] = 0;

    uint32_t width = cb_w, height = cb_h;
    int c_q0 = 0;

    {
        uint32_t x;
        int e_qmax[2] = {0, 0};
        int e_q[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        int rho[2] = {0, 0};
        uint64_t s[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (x = 0u; x < width; x += 4u) {
            int Uq0, Uq1 = 1, u_q0, u_q1 = 0, eps0 = 0, eps1 = 0;
            int c_q1;
            uint16_t tuple0, tuple1 = 0;
            rho[0] = rho[1] = 0;
            e_qmax[0] = e_qmax[1] = 0;

#if defined(EXR_X86)
            if (use_sse2 && height > 1u && x + 1u < width) {
                jph_encode_prepare_quad_dispatch(plane_data, plane_data32, plane_count, plane_stride,
                                                  cb_x0, cb_y0, x, 0u,
                                                  shift, p, &rho[0],
                                                  &e_qmax[0], e_q, s,
                                                  &max_val);
            } else
#endif
            {
            jph_encode_block_prepare_sample_fast(plane_data, plane_data32, plane_count, plane_stride,
                                                  cb_x0, cb_y0, x, 0u, shift,
                                                  p, use_i32, &rho[0],
                                                  &e_qmax[0], &e_q[0], &s[0],
                                                   1, &max_val);
            if (height > 1u)
                jph_encode_block_prepare_sample_fast(
                    plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x, 1u, shift, p,
                    use_i32, &rho[0], &e_qmax[0], &e_q[1], &s[1], 2, &max_val);
            else { e_q[1] = 0; s[1] = 0; }
            if (x + 1u < width) {
                jph_encode_block_prepare_sample_fast(
                    plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 1u, 0u, shift,
                    p, use_i32, &rho[0], &e_qmax[0], &e_q[2], &s[2], 4, &max_val);
                if (height > 1u)
                    jph_encode_block_prepare_sample_fast(
                        plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 1u, 1u,
                        shift, p, use_i32, &rho[0], &e_qmax[0], &e_q[3],
                        &s[3], 8, &max_val);
                else { e_q[3] = 0; s[3] = 0; }
            } else { e_q[2] = 0; s[2] = 0; e_q[3] = 0; s[3] = 0; }
            }

            Uq0 = e_qmax[0] > 1 ? e_qmax[0] : 1;
            u_q0 = Uq0 - 1;
            if (u_q0 > 0) {
                eps0 |= (e_q[0] == e_qmax[0]);
                eps0 |= (e_q[1] == e_qmax[0]) << 1;
                eps0 |= (e_q[2] == e_qmax[0]) << 2;
                eps0 |= (e_q[3] == e_qmax[0]) << 3;
            }
            lep[0] = lep[0] > (uint8_t)e_q[1] ? lep[0] : (uint8_t)e_q[1];
            lep++;
            lep[0] = (uint8_t)e_q[3];
            lcxp[0] = (uint8_t)(lcxp[0] | (uint8_t)((rho[0] & 2) >> 1));
            lcxp++;
            lcxp[0] = (uint8_t)((rho[0] & 8) >> 3);

            tuple0 = tables->vlc0[(c_q0 << 8) + (rho[0] << 4) + eps0];
            if (c_q0 == 0) {
                rc = jph_mel_enc_encode(&mel, rho[0] != 0);
                if (rc != EXR_SUCCESS) return rc;
            }
            rc = jph_encode_mag_bits_quad(&ms, &s[0], rho[0], Uq0, tuple0);
            if (rc != EXR_SUCCESS) return rc;

            if (x + 2u < width) {
#if defined(EXR_X86)
                if (use_sse2 && height > 1u && x + 3u < width) {
                    jph_encode_prepare_quad_dispatch(plane_data, plane_data32, plane_count, plane_stride,
                                                      cb_x0, cb_y0, x + 2u, 0u,
                                                      shift, p, &rho[1],
                                                      &e_qmax[1], e_q + 4, s + 4,
                                                      &max_val);
                } else
#endif
                {
                jph_encode_block_prepare_sample_fast(
                    plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 2u, 0u, shift,
                    p, use_i32, &rho[1], &e_qmax[1], &e_q[4], &s[4], 1, &max_val);
                if (height > 1u)
                    jph_encode_block_prepare_sample_fast(
                        plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 2u, 1u,
                        shift, p, use_i32, &rho[1], &e_qmax[1], &e_q[5],
                        &s[5], 2, &max_val);
                else { e_q[5] = 0; s[5] = 0; }
                if (x + 3u < width) {
                    jph_encode_block_prepare_sample_fast(
                        plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 3u, 0u,
                        shift, p, use_i32, &rho[1], &e_qmax[1], &e_q[6],
                        &s[6], 4, &max_val);
                    if (height > 1u)
                        jph_encode_block_prepare_sample_fast(
                            plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 3u,
                            1u, shift, p, use_i32, &rho[1], &e_qmax[1],
                            &e_q[7], &s[7], 8, &max_val);
                    else { e_q[7] = 0; s[7] = 0; }
                } else { e_q[6] = 0; s[6] = 0; e_q[7] = 0; s[7] = 0; }
                }

                c_q1 = (rho[0] >> 1) | (rho[0] & 1);
                Uq1 = e_qmax[1] > 1 ? e_qmax[1] : 1;
                u_q1 = Uq1 - 1;
                if (u_q1 > 0) {
                    eps1 |= (e_q[4] == e_qmax[1]);
                    eps1 |= (e_q[5] == e_qmax[1]) << 1;
                    eps1 |= (e_q[6] == e_qmax[1]) << 2;
                    eps1 |= (e_q[7] == e_qmax[1]) << 3;
                }
                lep[0] = lep[0] > (uint8_t)e_q[5] ? lep[0] : (uint8_t)e_q[5];
                lep++;
                lep[0] = (uint8_t)e_q[7];
                lcxp[0] = (uint8_t)(lcxp[0] |
                                    (uint8_t)((rho[1] & 2) >> 1));
                lcxp++;
                lcxp[0] = (uint8_t)((rho[1] & 8) >> 3);

                tuple1 = tables->vlc0[(c_q1 << 8) + (rho[1] << 4) + eps1];
                if (c_q1 == 0) {
                    rc = jph_mel_enc_encode(&mel, rho[1] != 0);
                    if (rc != EXR_SUCCESS) return rc;
                }
                rc = jph_encode_mag_bits_quad(&ms, &s[4], rho[1], Uq1, tuple1);
                if (rc != EXR_SUCCESS) return rc;
            }

            rc = jph_encode_tuple_pair(&vlc, tuple0, tuple1,
                                       x + 2u < width);
            if (rc != EXR_SUCCESS) return rc;

            if (u_q0 > 0 && u_q1 > 0) {
                int min_uq = u_q0 < u_q1 ? u_q0 : u_q1;
                rc = jph_mel_enc_encode(&mel, min_uq > 2);
                if (rc != EXR_SUCCESS) return rc;
            }
            rc = jph_encode_uvlc_pair(&vlc, tables, u_q0, u_q1, 1);
            if (rc != EXR_SUCCESS) return rc;
            c_q0 = (rho[1] >> 1) | (rho[1] & 1);
        }
    }

    lep[1] = 0;

    for (uint32_t y = 2u; y < height; y += 2u) {
        int max_e;
        lep = e_val;
        max_e = (lep[0] > lep[1] ? lep[0] : lep[1]) - 1;
        lep[0] = 0;
        lcxp = cx_val;
        c_q0 = lcxp[0] + (lcxp[1] << 2);
        lcxp[0] = 0;

        for (uint32_t x = 0u; x < width; x += 4u) {
            int e_qmax[2] = {0, 0};
            int e_q[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            int rho[2] = {0, 0};
            uint64_t s[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            int kappa, Uq0, Uq1 = 1, u_q0, u_q1 = 0;
            int eps0 = 0, eps1 = 0, c_q1;
            uint16_t tuple0, tuple1 = 0;

#if defined(EXR_X86)
            if (use_sse2 && y + 1u < height && x + 1u < width) {
                jph_encode_prepare_quad_dispatch(plane_data, plane_data32, plane_count, plane_stride,
                                                  cb_x0, cb_y0, x, y,
                                                  shift, p, &rho[0],
                                                  &e_qmax[0], e_q, s,
                                                  &max_val);
            } else
#endif
            {
            jph_encode_block_prepare_sample_fast(plane_data, plane_data32, plane_count, plane_stride,
                                                  cb_x0, cb_y0, x, y, shift, p,
                                                  use_i32, &rho[0],
                                                  &e_qmax[0], &e_q[0], &s[0],
                                                   1, &max_val);
            if (y + 1u < height)
                jph_encode_block_prepare_sample_fast(
                    plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x, y + 1u, shift,
                    p, use_i32, &rho[0], &e_qmax[0], &e_q[1], &s[1], 2, &max_val);
            else { e_q[1] = 0; s[1] = 0; }
            if (x + 1u < width) {
                jph_encode_block_prepare_sample_fast(
                    plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 1u, y, shift,
                    p, use_i32, &rho[0], &e_qmax[0], &e_q[2], &s[2], 4, &max_val);
                if (y + 1u < height)
                    jph_encode_block_prepare_sample_fast(
                        plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 1u,
                        y + 1u, shift, p, use_i32, &rho[0], &e_qmax[0],
                        &e_q[3], &s[3], 8, &max_val);
                else { e_q[3] = 0; s[3] = 0; }
            } else { e_q[2] = 0; s[2] = 0; e_q[3] = 0; s[3] = 0; }
            }

            kappa = (rho[0] & (rho[0] - 1)) ? (max_e > 1 ? max_e : 1) : 1;
            Uq0 = e_qmax[0] > kappa ? e_qmax[0] : kappa;
            u_q0 = Uq0 - kappa;
            if (u_q0 > 0) {
                eps0 |= (e_q[0] == e_qmax[0]);
                eps0 |= (e_q[1] == e_qmax[0]) << 1;
                eps0 |= (e_q[2] == e_qmax[0]) << 2;
                eps0 |= (e_q[3] == e_qmax[0]) << 3;
            }
            lep[0] = lep[0] > (uint8_t)e_q[1] ? lep[0] : (uint8_t)e_q[1];
            lep++;
            max_e = (lep[0] > lep[1] ? lep[0] : lep[1]) - 1;
            lep[0] = (uint8_t)e_q[3];
            lcxp[0] = (uint8_t)(lcxp[0] | (uint8_t)((rho[0] & 2) >> 1));
            lcxp++;
            c_q1 = lcxp[0] + (lcxp[1] << 2);
            lcxp[0] = (uint8_t)((rho[0] & 8) >> 3);

            tuple0 = tables->vlc1[(c_q0 << 8) + (rho[0] << 4) + eps0];
            if (c_q0 == 0) {
                rc = jph_mel_enc_encode(&mel, rho[0] != 0);
                if (rc != EXR_SUCCESS) return rc;
            }
            rc = jph_encode_mag_bits_quad(&ms, &s[0], rho[0], Uq0, tuple0);
            if (rc != EXR_SUCCESS) return rc;

            if (x + 2u < width) {
#if defined(EXR_X86)
                if (use_sse2 && y + 1u < height && x + 3u < width) {
                    jph_encode_prepare_quad_dispatch(plane_data, plane_data32, plane_count, plane_stride,
                                                      cb_x0, cb_y0, x + 2u, y,
                                                      shift, p, &rho[1],
                                                      &e_qmax[1], e_q + 4,
                                                      s + 4, &max_val);
                } else
#endif
                {
                jph_encode_block_prepare_sample_fast(
                    plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 2u, y, shift,
                    p, use_i32, &rho[1], &e_qmax[1], &e_q[4], &s[4], 1, &max_val);
                if (y + 1u < height)
                    jph_encode_block_prepare_sample_fast(
                        plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 2u,
                        y + 1u, shift, p, use_i32, &rho[1], &e_qmax[1],
                        &e_q[5], &s[5], 2, &max_val);
                else { e_q[5] = 0; s[5] = 0; }
                if (x + 3u < width) {
                    jph_encode_block_prepare_sample_fast(
                        plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 3u, y,
                        shift, p, use_i32, &rho[1], &e_qmax[1], &e_q[6],
                        &s[6], 4, &max_val);
                    if (y + 1u < height)
                        jph_encode_block_prepare_sample_fast(
                            plane_data, plane_data32, plane_count, plane_stride, cb_x0, cb_y0, x + 3u,
                            y + 1u, shift, p, use_i32, &rho[1], &e_qmax[1],
                            &e_q[7], &s[7], 8, &max_val);
                    else { e_q[7] = 0; s[7] = 0; }
                } else { e_q[6] = 0; s[6] = 0; e_q[7] = 0; s[7] = 0; }
                }

                kappa = (rho[1] & (rho[1] - 1)) ? (max_e > 1 ? max_e : 1) : 1;
                c_q1 |= ((rho[0] & 4) >> 1) | ((rho[0] & 8) >> 2);
                Uq1 = e_qmax[1] > kappa ? e_qmax[1] : kappa;
                u_q1 = Uq1 - kappa;
                if (u_q1 > 0) {
                    eps1 |= (e_q[4] == e_qmax[1]);
                    eps1 |= (e_q[5] == e_qmax[1]) << 1;
                    eps1 |= (e_q[6] == e_qmax[1]) << 2;
                    eps1 |= (e_q[7] == e_qmax[1]) << 3;
                }
                lep[0] = lep[0] > (uint8_t)e_q[5] ? lep[0] : (uint8_t)e_q[5];
                lep++;
                max_e = (lep[0] > lep[1] ? lep[0] : lep[1]) - 1;
                lep[0] = (uint8_t)e_q[7];
                lcxp[0] = (uint8_t)(lcxp[0] |
                                    (uint8_t)((rho[1] & 2) >> 1));
                lcxp++;
                c_q0 = lcxp[0] + (lcxp[1] << 2);
                lcxp[0] = (uint8_t)((rho[1] & 8) >> 3);

                tuple1 = tables->vlc1[(c_q1 << 8) + (rho[1] << 4) + eps1];
                if (c_q1 == 0) {
                    rc = jph_mel_enc_encode(&mel, rho[1] != 0);
                    if (rc != EXR_SUCCESS) return rc;
                }
                rc = jph_encode_mag_bits_quad(&ms, &s[4], rho[1], Uq1, tuple1);
                if (rc != EXR_SUCCESS) return rc;
            }

            rc = jph_encode_tuple_pair(&vlc, tuple0, tuple1,
                                       x + 2u < width);
            if (rc != EXR_SUCCESS) return rc;

            rc = jph_encode_uvlc_pair(&vlc, tables, u_q0, u_q1, 0);
            if (rc != EXR_SUCCESS) return rc;
            c_q0 |= ((rho[1] & 4) >> 1) | ((rho[1] & 8) >> 2);
        }
    }

    /* After tracking max_val during the main loop, handle all-zero/corrupt */
    if (max_val == 0) {
        *out_missing_msbs = kmax;
        out_lengths[0] = 0u;
        out_lengths[1] = 0u;
        *out_size = 0u;
        return EXR_SUCCESS;
    }
    if (max_val >= (UINT64_C(1) << kmax)) return EXR_ERROR_CORRUPT;

    /* Terminate encoders and assemble cleanup pass */
    rc = jph_ms_terminate(&ms);
    if (rc != EXR_SUCCESS) return rc;
    JphMelFinish mel_finish = jph_mel_finish(&mel, &vlc);
    if (mel_finish == JPH_MEL_FINISH_ERROR) return EXR_ERROR_CORRUPT;
    if (mel_finish == JPH_MEL_FINISH_VLC_BYTE) jph_vlc_finish_byte(&vlc);

    size_t lcup = jph_write_cleanup_pass(out_buf, out_cap, &ms, &mel, &vlc);
    if (lcup == 0) return EXR_ERROR_CORRUPT;
    out_lengths[0] = (uint32_t)lcup;
    out_lengths[1] = 0;
    *out_size = lcup;
    return EXR_SUCCESS;
}

/* ----------------------------------------------------------------------------
 * Codestream & HT wrapper writer (encode path).
 * ------------------------------------------------------------------------- */
