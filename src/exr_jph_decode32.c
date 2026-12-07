/*
 * TinyEXR HTJ2K 32-bit code-block coefficient reconstruction.
 * Derived from OpenJPH (BSD-2-Clause, Aous Naman / Kakadu / UNSW).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_block.h"
#include "exr_jph_entropy_reader.h"
#include "exr_jph_readers.h"
#include "exr_safec_helpers.h"

#if defined(EXR_X86)
/* Bounded calls through the legacy SIMD interface. The caller rounds each
 * sample row and its significance map up to the vector's width. */
__unsafe static void jph_decode_two_quad32_frwd_checked(
    uint32_t *__counted_by(4) row0, uint32_t *__counted_by(4) row1,
    uint32_t *__counted_by(4) bottom_vn, const uint16_t *__counted_by(4) inf_uq,
    const uint32_t *__counted_by(2) u_q, JphFrwdAvx2 *reader, unsigned p) {
    jph_decode_two_quad32_frwd_avx2(row0, row1, bottom_vn, inf_uq, u_q, reader, p);
}

__unsafe static void jph_decode_four_quad16_frwd_checked(
    uint32_t *__counted_by(8) row0, uint32_t *__counted_by(8) row1,
    uint16_t *__counted_by(8) bottom_vn, const uint16_t *__counted_by(8) inf_uq,
    const uint32_t *__counted_by(4) u_q, JphFrwdAvx2 *reader, unsigned p16) {
    jph_decode_four_quad16_frwd_avx2(row0, row1, bottom_vn, inf_uq, u_q, reader, p16);
}

__unsafe static void jph_decode_four_quad16_checked(
    uint32_t *__counted_by(8) row0, uint32_t *__counted_by(8) row1,
    uint16_t *__counted_by(8) bottom_vn, const uint16_t *__counted_by(8) inf_uq,
    const uint32_t *__counted_by(4) u_q, const uint64_t *__counted_by(words) bits,
    size_t words, uint64_t real_bits, uint64_t *cursor, unsigned p16) {
    (void)words;
    jph_decode_four_quad16_avx2(
        row0, row1, bottom_vn, inf_uq, u_q, bits, real_bits, cursor, p16);
}

__unsafe static void jph_sigprop_quad_checked(
    uint32_t *__counted_by(3u * stride + 4u) row, uint32_t stride,
    uint16_t *__counted_by(2) prev_sig,
    const uint16_t *__counted_by(sigma_stride + 2u) cur_sig,
    uint32_t sigma_stride, uint32_t prev, uint32_t pattern,
    const uint64_t *__counted_by(words) bits, size_t words,
    uint64_t real_bits, uint64_t *cursor, unsigned p, uint32_t *out_prev) {
    (void)words;
    jph_sigprop_quad_avx2(row, stride, prev_sig, cur_sig, sigma_stride, prev,
                         pattern, bits, real_bits, cursor, p, out_prev);
}
#endif

static inline int jph_reverse_use_avx2(void) {
    return (exr_cpu_caps() & EXR_SIMD_AVX2) != 0u;
}

static uint32_t jph_mask32(uint32_t nbits) {
    return nbits >= 32u ? UINT32_MAX : ((UINT32_C(1) << nbits) - 1u);
}

/* Per-quad MagSgn reader for the int32 path. A whole HT quad of this path
 * consumes <= 4*31 = 124 bits, so one 128-bit window at the quad's start cursor
 * covers it and the 4 samples are extracted at running bit offsets -- replacing
 * the 4 per-sample fetch+advance with (usually) a single 64-bit read. The upper
 * 64 bits are fetched lazily, only when a sample actually crosses bit 64 (rare
 * for HALF data, whose quad magnitudes are small). Bit-identical to the
 * per-sample core of jph_decode_block. */
typedef struct {
    uint64_t lo, hi, base;
    uint32_t off;
    int hi_loaded;
} JphQuadMs;

static inline void jph_quad_ms_begin(JphQuadMs *q, const JphMagSgn *m) {
    q->base = m->cursor;
    q->lo = jph_magsgn_fetch64_at(m, q->base);
    q->hi = 0u;
    q->off = 0u;
    q->hi_loaded = 0;
}

static inline uint32_t jph_quad_ms_sample(JphQuadMs *q, const JphMagSgn *m,
                                          uint32_t inf, uint32_t bit,
                                          uint32_t U_q, uint32_t p,
                                          uint32_t *v_n_out) {
    uint32_t val = 0u, v_n = 0u;
    if (inf & (1u << (4u + bit))) {
        uint32_t o = q->off;
        uint32_t m_n = U_q - ((inf >> (12u + bit)) & 1u);
        uint32_t ms;
        /* Caller must ensure U_q <= 31 so total consumed bits across all four
         * samples stays <= 4*31 = 124 < 128 (the two-word window).  Guard here
         * to prevent UB from a shift >= 64 if that invariant is ever violated. */
        if (o + m_n > 127u) {
            *v_n_out = 0u;
            return 0u;
        }
        if (o + m_n > 64u && !q->hi_loaded) {
            q->hi = jph_magsgn_fetch64_at(m, q->base + 64u);
            q->hi_loaded = 1;
        }
        ms = (o < 64u) ? (uint32_t)((q->lo >> o) | (o ? (q->hi << (64u - o)) : 0u))
                       : (uint32_t)(q->hi >> (o - 64u));
        val = ms << 31;
        v_n = ms & jph_mask32(m_n);
        v_n |= ((inf >> (8u + bit)) & 1u) << m_n;
        v_n |= 1u;
        val |= (v_n + 2u) << (p - 1u);
        q->off = o + m_n;
    }
    *v_n_out = v_n;
    return val;
}

static inline void jph_quad_ms_end(JphQuadMs *q, JphMagSgn *m) {
    m->cursor = q->base + q->off;
}

/* ARM path for the common 32-bit cleanup case.  The entropy fields are
 * deliberately extracted scalarly (their widths are data-dependent), while
 * NEON handles the four-lane bottom-v_n packing/store.  Keeping the reader
 * cursor in one place is important: malformed streams must consume exactly
 * the same bits as the scalar reference. */
#if defined(EXR_NEON)
static inline void jph_decode_two_quad32_neon(
    uint32_t *__counted_by(4) row0, uint32_t *__counted_by(4) row1,
    uint32_t *__counted_by(4) bottom_vn, const uint16_t *__counted_by(4) inf_uq,
    const uint32_t *__counted_by(2) u_q, JphMagSgn *magsgn,
    uint32_t p) {
    uint32_t vn[4] = {0u, 0u, 0u, 0u};
    for (uint32_t qn = 0u; qn < 2u; ++qn) {
        JphQuadMs q;
        uint32_t inf = inf_uq[2u * qn];
        uint32_t U_q = u_q[qn];
        uint32_t ignore;
        jph_quad_ms_begin(&q, magsgn);
        row0[2u * qn + 0u] =
            jph_quad_ms_sample(&q, magsgn, inf, 0u, U_q, p, &ignore);
        row1[2u * qn + 0u] =
            jph_quad_ms_sample(&q, magsgn, inf, 1u, U_q, p, &vn[2u * qn]);
        row0[2u * qn + 1u] =
            jph_quad_ms_sample(&q, magsgn, inf, 2u, U_q, p, &ignore);
        row1[2u * qn + 1u] =
            jph_quad_ms_sample(&q, magsgn, inf, 3u, U_q, p,
                               &vn[2u * qn + 1u]);
        jph_quad_ms_end(&q, magsgn);
    }
    memcpy(bottom_vn, vn, sizeof(vn));
}
#endif

/* Decode a single HT codeblock and write the resulting signed coefficient
 * samples into `out` (int64; 32-bit components can exceed int32), indexed by
 * row*stride + col. kmax is the band's K_max (for shift normalization). */
static exr_result jph_decode32_with_workspace(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    const JphHtTables *htab,
    int64_t *_Nullable __counted_by_or_null(out_count) out64,
    int32_t *_Nullable __counted_by_or_null(out_count) out32,
    size_t out_count, uint32_t out_stride, uint32_t kmax,
    const exr_allocator *a, JphDecodeWorkspace *work, int clear, int use_avx2) {
    if ((!out64 && !out32) || (out64 && out32)) return EXR_ERROR_INVALID_ARGUMENT;
    uint32_t width = seg->width;
    uint32_t height = seg->height;
    uint32_t missing_msbs = seg->missing_msbs;
    uint32_t num_passes = seg->active_passes;
    uint32_t lengths1 = seg->length0;
    uint32_t lengths2 = seg->length1;
    uint32_t lcup, scup;
    uint32_t p, mmsbp2;
    uint32_t sstr;
    uint16_t *scratch;
    uint32_t *v_n_scratch;
    uint32_t *buf;
    uint64_t *magsgn_bits;
    uint64_t *sigprop_bits;
    size_t scratch_count, v_n_count, buf_count;
    uint32_t buf_rows;
    exr_jph_mel_reader mel;
    JphVlcRev vlc;
    JphMagSgn magsgn = {0};
#if defined(EXR_X86)
    JphFrwdAvx2 magsgn_frwd = {.data = data, .size = data_size};
#endif
    uint32_t run = 0, vlc_val, c_q;
    uint16_t *sp;
    uint32_t *dp;
    int64_t prev_v_n;
    int use_four16 = 0;
    int use_frwd16 = 0;
    int use_frwd32 = 0;
    int i;
    exr_result rc;
    (void)i;

    /* Defense-in-depth: HT codeblocks are at most 128x32 (callers/validation
     * enforce this).  Re-check locally so the fixed-size scratch math below
     * cannot be driven OOB if a future caller skips the guard. */
    if (width == 0u || height == 0u) return EXR_ERROR_INVALID_ARGUMENT;
    if (width > 128u || height > 32u ||
        !jph_block_destination_fits(width, height, out_stride, out_count))
        return EXR_ERROR_CORRUPT;

    if (num_passes > 1u && lengths2 == 0u) num_passes = 1u;
    if (num_passes < 1u || num_passes > 3u) return EXR_ERROR_UNSUPPORTED;

    if (missing_msbs == 29u && num_passes > 1u) num_passes = 1u;

    if (!data || lengths1 < 2u || lengths1 > data_size ||
        lengths2 > data_size - lengths1) return EXR_ERROR_CORRUPT;
    lcup = lengths1;
    scup = ((uint32_t)data[lcup - 1u] << 4) |
           (data[lcup - 2u] & 0x0Fu);
    if (scup < 2u || scup > lcup || scup > 4079u) return EXR_ERROR_CORRUPT;

    p = 30u - missing_msbs;
    mmsbp2 = missing_msbs + 2u;
    use_frwd16 = use_avx2 && mmsbp2 < 16u;
#if defined(EXR_X86)
    use_frwd32 = use_avx2 && mmsbp2 >= 16u;
#endif
#if defined(EXR_X86) && defined(EXR_JPH_ENABLE_AVX2_FOUR_QUAD16) && \
    EXR_JPH_ENABLE_AVX2_FOUR_QUAD16
    use_four16 = !use_frwd16 && use_avx2 && mmsbp2 < 16u;
#endif
#if !defined(EXR_X86)
    /* The AVX2 forward-magsgn fast paths these gate are compiled out off x86. */
    (void)use_frwd16;
    (void)use_four16;
#endif

    sstr = ((width + 2u) + 7u) & ~7u;

    scratch_count = (size_t)sstr * (((height + 1u) >> 1u) + 1u);
    v_n_count = (use_frwd32 ? 2u : 1u) * JPH_V_N_SIZE;
    /* The vector MagSgn step writes to the second row of every quad pair.  For
     * odd-height codeblocks, keep one padded row so the forward-reader vector
     * path can consume the final paired row instead of falling back to the
     * pre-unstuffed scalar reader. */
    {
        buf_rows = height + (height & 1u);
        if (num_passes > 1u) buf_rows = (height + 3u) & ~3u;
        if (buf_rows < 4u) buf_rows = 4u;
        buf_count = (size_t)sstr * buf_rows;
    }

    size_t magsgn_words = (use_frwd16 || use_frwd32) ? 0u :
                          jph_magsgn_words(lcup - scup);
    size_t sigprop_words = jph_magsgn_words(lengths2);
    rc = jph_prepare_codeblock32(a, work, scratch_count, v_n_count, buf_count,
                                 magsgn_words, sigprop_words, clear);
    if (rc != EXR_SUCCESS) goto done;
    scratch = work->scratch.data;
    v_n_scratch = work->v_n32.data;
    buf = work->buf32.data;
    magsgn_bits = work->magsgn_bits.data;
    sigprop_bits = work->sigprop_bits.data;
    if (!scratch || !v_n_scratch || !buf ||
        (!use_frwd16 && !use_frwd32 && !magsgn_bits) || !sigprop_bits) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }
    if (num_passes > 1u && buf_rows > height)
        memset(buf + (size_t)height * sstr, 0,
               (size_t)(buf_rows - height) * sstr * sizeof(uint32_t));

    mel = exr_jph_mel_make(data + lcup - scup, (size_t)scup - 1u);
    vlc = jph_vlc_rev_make(data, lcup, scup, jph_reverse_use_avx2());
#if defined(EXR_X86)
    if (use_frwd16 || use_frwd32) {
        magsgn_frwd = jph_frwd_make_ff_avx2(data, lcup - scup);
    } else
#endif
    {
        if (!magsgn_bits) {
            rc = EXR_ERROR_OUT_OF_MEMORY;
            goto done;
        }
        magsgn = jph_forward_bits_make(magsgn_bits, magsgn_words,
                                       data, lcup - scup, 0xffu);
    }

    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
    if (i) run = (run << 1) | 1u;
    else run = run << 1;
    (void)i;

    /* Initial row of quads */
    c_q = 0u;
    sp = scratch;
    {
        uint32_t x = 0u;
        while (x < width) {
            uint16_t t0, t1;
            uint32_t uvlc_mode, uvlc_entry, len, tmp;
            uint32_t q0_suffix_len, q0, q1;

            vlc_val = jph_vlc_rev_fetch(&vlc);
            t0 = htab->vlc_tbl0[c_q + (vlc_val & 0x7Fu)];

            if (c_q == 0u) {
                run -= 2u;
                t0 = (run == UINT32_MAX) ? t0 : 0u;
                if ((int32_t)run < 0) {
                    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
                    if (i) run = (run << 1) | 1u;
                    else run = run << 1;
                }
            }
            sp[0] = t0;
            x += 2u;
            c_q = ((t0 & 0x10u) << 3u) | ((t0 & 0xE0u) << 2u);
            vlc_val = jph_vlc_rev_advance(&vlc, t0 & 0x7u);

            t1 = 0u;
            vlc_val = jph_vlc_rev_fetch(&vlc);
            t1 = htab->vlc_tbl0[c_q + (vlc_val & 0x7Fu)];
            if (c_q == 0u && x < width) {
                run -= 2u;
                t1 = (run == UINT32_MAX) ? t1 : 0u;
                if ((int32_t)run < 0) {
                    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
                    if (i) run = (run << 1) | 1u;
                    else run = run << 1;
                }
            }
            t1 = (x < width) ? t1 : 0u;
            sp[2] = t1;
            x += 2u;
            c_q = ((t1 & 0x10u) << 3u) | ((t1 & 0xE0u) << 2u);
            vlc_val = jph_vlc_rev_advance(&vlc, t1 & 0x7u);

            uvlc_mode = ((t0 & 0x8u) << 3u) | ((t1 & 0x8u) << 4u);
            if (uvlc_mode == 0xC0u) {
                run -= 2u;
                uvlc_mode += (run == UINT32_MAX) ? 0x40u : 0u;
                if ((int32_t)run < 0) {
                    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
                    if (i) run = (run << 1) | 1u;
                    else run = run << 1;
                }
            }
            uvlc_entry = htab->uvlc_tbl0[uvlc_mode + (vlc_val & 0x3Fu)];
            vlc_val = jph_vlc_rev_advance(&vlc, uvlc_entry & 0x7u);
            uvlc_entry >>= 3u;
            len = uvlc_entry & 0xFu;
            tmp = vlc_val & ((1u << len) - 1u);
            vlc_val = jph_vlc_rev_advance(&vlc, len);
            uvlc_entry >>= 4u;
            q0_suffix_len = uvlc_entry & 0x7u;
            uvlc_entry >>= 3u;
            /* Quad 0 gets the low q0_suffix_len bits of tmp; quad 1 gets the
             * high (remaining) bits. OpenJPH uses ~(0xFFU<<len) as mask. */
            q0 = (uvlc_entry & 0x7u) + (tmp & ((1u << q0_suffix_len) - 1u));
            sp[1] = (uint16_t)(1u + q0);
            q1 = (uvlc_entry >> 3u) + (tmp >> q0_suffix_len);
            sp[3] = (uint16_t)(1u + q1);
            sp += 4u;
        }
    }
    memset(sp, 0, 8u * sizeof(uint16_t));

    /* Non-initial rows of quads */
    {
        uint32_t y;
        for (y = 2u; y < height; y += 2u) {
            uint32_t x = 0u;
            sp = scratch + (y >> 1u) * sstr;
            c_q = 0u;
            while (x < width) {
                uint16_t t0, t1;
                uint32_t uvlc_entry, len, tmp;
                uint32_t q0, q1, q0_suffix_len;

                c_q |= ((sp[0 - (int32_t)sstr] & 0xA0u) << 2u);
                c_q |= ((sp[2 - (int32_t)sstr] & 0x20u) << 4u);

                vlc_val = jph_vlc_rev_fetch(&vlc);
                t0 = htab->vlc_tbl1[c_q + (vlc_val & 0x7Fu)];

                if (c_q == 0u) {
                    run -= 2u;
                    t0 = (run == UINT32_MAX) ? t0 : 0u;
                    if ((int32_t)run < 0) {
                        if (exr_jph_mel_get_run(&mel, &run, &i) !=
                            EXR_SUCCESS)
                            i = 0;
                        if (i) run = (run << 1) | 1u;
                        else run = run << 1;
                    }
                }
                sp[0] = t0;
                x += 2u;

                c_q = ((t0 & 0x40u) << 2u) | ((t0 & 0x80u) << 1u);
                c_q |= sp[0 - (int32_t)sstr] & 0x80u;
                c_q |= ((sp[2 - (int32_t)sstr] & 0xA0u) << 2u);
                c_q |= ((sp[4 - (int32_t)sstr] & 0x20u) << 4u);

                vlc_val = jph_vlc_rev_advance(&vlc, t0 & 0x7u);

                t1 = 0u;
                vlc_val = jph_vlc_rev_fetch(&vlc);
                t1 = htab->vlc_tbl1[c_q + (vlc_val & 0x7Fu)];
                if (c_q == 0u && x < width) {
                    run -= 2u;
                    t1 = (run == UINT32_MAX) ? t1 : 0u;
                    if ((int32_t)run < 0) {
                        if (exr_jph_mel_get_run(&mel, &run, &i) !=
                            EXR_SUCCESS)
                            i = 0;
                        if (i) run = (run << 1) | 1u;
                        else run = run << 1;
                    }
                }
                t1 = (x < width) ? t1 : 0u;
                sp[2] = t1;
                x += 2u;

                c_q = ((t1 & 0x40u) << 2u) | ((t1 & 0x80u) << 1u);
                c_q |= sp[2 - (int32_t)sstr] & 0x80u;
                vlc_val = jph_vlc_rev_advance(&vlc, t1 & 0x7u);

                {
                    uint32_t uvlc_mode =
                        ((t0 & 0x8u) << 3u) | ((t1 & 0x8u) << 4u);
                            uvlc_entry = htab->uvlc_tbl1[uvlc_mode + (vlc_val & 0x3Fu)];
                    vlc_val = jph_vlc_rev_advance(&vlc, uvlc_entry & 0x7u);
                    uvlc_entry >>= 3u;
                    len = uvlc_entry & 0xFu;
                    tmp = vlc_val & ((1u << len) - 1u);
                    vlc_val = jph_vlc_rev_advance(&vlc, len);
                    uvlc_entry >>= 4u;
                    q0_suffix_len = uvlc_entry & 0x7u;
                    uvlc_entry >>= 3u;
                    q0 = (uvlc_entry & 0x7u) +
                         (tmp & ((1u << q0_suffix_len) - 1u));
                    sp[1] = (uint16_t)q0;
                    q1 = (uvlc_entry >> 3u) + (tmp >> q0_suffix_len);
                    sp[3] = (uint16_t)q1;
                }
                sp += 4u;
            }
            memset(sp, 0, 8u * sizeof(uint16_t));
        }
    }

    /* Step 2: decode MagSgn for the initial row */
    {
        uint32_t x = 0u;
        uint32_t *vp = v_n_scratch;
        prev_v_n = 0;
        sp = scratch;
        dp = buf;
#if defined(EXR_NEON)
        while (x + 4u <= width && mmsbp2 <= 31u) {
            uint32_t u_q[2] = {sp[1], sp[3]};
            uint32_t bottom_vn[4];
            if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }
            jph_decode_two_quad32_neon(dp, dp + sstr, bottom_vn, sp, u_q,
                                       &magsgn, p);
            for (uint32_t qn = 0u; qn < 2u; ++qn) {
                vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                prev_v_n = bottom_vn[2u * qn + 1u];
                ++vp;
            }
            dp += 4u;
            x += 4u;
            sp += 4u;
        }
#endif
#if defined(EXR_X86)
        if (use_frwd32) {
            while (x < width) {
                uint32_t u_q[2];
                uint32_t bottom_vn[4];
                u_q[0] = sp[1];
                u_q[1] = sp[3];
                if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }
                jph_decode_two_quad32_frwd_checked(
                    dp, dp + sstr, bottom_vn, sp, u_q, &magsgn_frwd, p);
                for (uint32_t qn = 0u; qn < 2u; ++qn) {
                    vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                    prev_v_n = bottom_vn[2u * qn + 1u];
                    ++vp;
                }
                dp += 4u;
                x += 4u;
                sp += 4u;
            }
        } else if (use_frwd16) {
            while (x < width) {
                uint32_t u_q[4];
                uint16_t bottom_vn[8];
                u_q[0] = sp[1];
                u_q[1] = sp[3];
                u_q[2] = sp[5];
                u_q[3] = sp[7];
                if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2 ||
                    u_q[2] > mmsbp2 || u_q[3] > mmsbp2) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }
                jph_decode_four_quad16_frwd_checked(dp, dp + sstr, bottom_vn, sp,
                                                 u_q, &magsgn_frwd, p - 16u);
                for (uint32_t qn = 0u; qn < 4u; ++qn) {
                    vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                    prev_v_n = bottom_vn[2u * qn + 1u];
                    ++vp;
                }
                dp += 8u;
                x += 8u;
                sp += 8u;
            }
        } else if (use_four16 && height > 1u) {
            while (x + 8u <= width) {
                uint32_t u_q[4];
                uint16_t bottom_vn[8];
                u_q[0] = sp[1];
                u_q[1] = sp[3];
                u_q[2] = sp[5];
                u_q[3] = sp[7];
                if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2 ||
                    u_q[2] > mmsbp2 || u_q[3] > mmsbp2) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }
                jph_decode_four_quad16_checked(dp, dp + sstr, bottom_vn, sp, u_q,
                                            magsgn.buf, magsgn.words, magsgn.real_bits,
                                            &magsgn.cursor, p - 16u);
                for (uint32_t qn = 0u; qn < 4u; ++qn) {
                    vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                    prev_v_n = bottom_vn[2u * qn + 1u];
                    ++vp;
                }
                dp += 8u;
                x += 8u;
                sp += 8u;
            }
        }
#endif /* EXR_X86 */
        while (x < width) {
            uint32_t inf = sp[0];
            uint32_t U_q = sp[1];
            uint32_t v_n = 0u, ignore;
            JphQuadMs q;

            if (U_q > mmsbp2) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }
            jph_quad_ms_begin(&q, &magsgn);
            dp[0] = jph_quad_ms_sample(&q, &magsgn, inf, 0u, U_q, p, &ignore);
            {
                uint32_t val =
                    jph_quad_ms_sample(&q, &magsgn, inf, 1u, U_q, p, &v_n);
                if (1u < height) dp[sstr] = val;
            }
            vp[0] = (uint32_t)(prev_v_n | v_n);
            prev_v_n = 0;
            ++dp;
            ++x;
            if (x >= width) {
                jph_quad_ms_end(&q, &magsgn);
                ++vp;
                break;
            }
            dp[0] = jph_quad_ms_sample(&q, &magsgn, inf, 2u, U_q, p, &ignore);
            {
                uint32_t val =
                    jph_quad_ms_sample(&q, &magsgn, inf, 3u, U_q, p, &v_n);
                if (1u < height) dp[sstr] = val;
            }
            jph_quad_ms_end(&q, &magsgn);
            prev_v_n = v_n;
            ++dp;
            ++x;
            sp += 2u;
            ++vp;
        }
        vp[0] = (uint32_t)prev_v_n;
    }

    /* Non-initial rows of MagSgn */
    {
        uint32_t y;
        for (y = 2u; y < height; y += 2u) {
            uint32_t x = 0u;
            uint32_t *vp = v_n_scratch;
            prev_v_n = 0;
            sp = scratch + (y >> 1u) * sstr;
            dp = buf + (size_t)y * sstr;
#if defined(EXR_NEON)
            while (x + 4u <= width && mmsbp2 <= 31u) {
                uint32_t u_q[2];
                uint32_t bottom_vn[4];
                for (uint32_t qn = 0u; qn < 2u; ++qn) {
                    uint32_t inf = sp[2u * qn];
                    uint32_t gamma = inf & 0xF0u;
                    uint32_t emax_src = vp[qn] | vp[qn + 1u] | 2u;
                    uint32_t emax = 31u - (uint32_t)jph_clz32(emax_src);
                    gamma &= gamma - 0x10u;
                    u_q[qn] = (uint32_t)sp[2u * qn + 1u] +
                              (gamma ? emax : 1u);
                }
                if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }
                jph_decode_two_quad32_neon(dp, dp + sstr, bottom_vn, sp, u_q,
                                           &magsgn, p);
                for (uint32_t qn = 0u; qn < 2u; ++qn) {
                    vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                    prev_v_n = bottom_vn[2u * qn + 1u];
                    ++vp;
                }
                dp += 4u;
                x += 4u;
                sp += 4u;
            }
#endif
#if defined(EXR_X86)
            if (use_frwd32) {
                while (x < width) {
                    uint32_t u_q[2];
                    uint32_t bottom_vn[4];
                    for (uint32_t qn = 0u; qn < 2u; ++qn) {
                        uint32_t inf = sp[2u * qn];
                        uint32_t gamma = inf & 0xF0u;
                        uint32_t emax_src = vp[qn] | vp[qn + 1u] | 2u;
                        uint32_t emax = 31u - (uint32_t)jph_clz32(emax_src);
                        uint32_t kappa;
                        gamma &= gamma - 0x10u;
                        kappa = gamma ? emax : 1u;
                        u_q[qn] = (uint32_t)sp[2u * qn + 1u] + kappa;
                    }
                    if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2) {
                        rc = EXR_ERROR_CORRUPT;
                        goto done;
                    }
                    jph_decode_two_quad32_frwd_checked(
                        dp, dp + sstr, bottom_vn, sp, u_q, &magsgn_frwd, p);
                    for (uint32_t qn = 0u; qn < 2u; ++qn) {
                        vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                        prev_v_n = bottom_vn[2u * qn + 1u];
                        ++vp;
                    }
                    dp += 4u;
                    x += 4u;
                    sp += 4u;
                }
            } else if (use_frwd16) {
                while (x < width) {
                    uint32_t u_q[4];
                    uint16_t bottom_vn[8];
                    for (uint32_t qn = 0u; qn < 4u; ++qn) {
                        uint32_t inf = sp[2u * qn];
                        uint32_t gamma = inf & 0xF0u;
                        uint32_t emax_src = vp[qn] | vp[qn + 1u] | 2u;
                        uint32_t emax = 31u - (uint32_t)jph_clz32(emax_src);
                        uint32_t kappa;
                        gamma &= gamma - 0x10u;
                        kappa = gamma ? emax : 1u;
                        u_q[qn] = (uint32_t)sp[2u * qn + 1u] + kappa;
                    }
                    if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2 ||
                        u_q[2] > mmsbp2 || u_q[3] > mmsbp2) {
                        rc = EXR_ERROR_CORRUPT;
                        goto done;
                    }
                    jph_decode_four_quad16_frwd_checked(dp, dp + sstr, bottom_vn,
                                                     sp, u_q, &magsgn_frwd,
                                                     p - 16u);
                    for (uint32_t qn = 0u; qn < 4u; ++qn) {
                        vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                        prev_v_n = bottom_vn[2u * qn + 1u];
                        ++vp;
                    }
                    dp += 8u;
                    x += 8u;
                    sp += 8u;
                }
            } else if (use_four16 && y + 1u < height) {
                while (x + 8u <= width) {
                    uint32_t u_q[4];
                    uint16_t bottom_vn[8];
                    for (uint32_t qn = 0u; qn < 4u; ++qn) {
                        uint32_t inf = sp[2u * qn];
                        uint32_t gamma = inf & 0xF0u;
                        uint32_t emax_src = vp[qn] | vp[qn + 1u] | 2u;
                        uint32_t emax = 31u - (uint32_t)jph_clz32(emax_src);
                        uint32_t kappa;
                        gamma &= gamma - 0x10u;
                        kappa = gamma ? emax : 1u;
                        u_q[qn] = (uint32_t)sp[2u * qn + 1u] + kappa;
                    }
                    if (u_q[0] > mmsbp2 || u_q[1] > mmsbp2 ||
                        u_q[2] > mmsbp2 || u_q[3] > mmsbp2) {
                        rc = EXR_ERROR_CORRUPT;
                        goto done;
                    }
                    jph_decode_four_quad16_checked(dp, dp + sstr, bottom_vn, sp,
                                                u_q, magsgn.buf, magsgn.words,
                                                magsgn.real_bits,
                                                &magsgn.cursor, p - 16u);
                    for (uint32_t qn = 0u; qn < 4u; ++qn) {
                        vp[0] = (uint32_t)(prev_v_n | bottom_vn[2u * qn]);
                        prev_v_n = bottom_vn[2u * qn + 1u];
                        ++vp;
                    }
                    dp += 8u;
                    x += 8u;
                    sp += 8u;
                }
            }
#endif /* EXR_X86 */
            while (x < width) {
                uint32_t inf = sp[0];
                uint32_t u_q = sp[1];
                uint32_t gamma = inf & 0xF0u;
                gamma &= gamma - 0x10u;
                uint32_t emax = vp[0] | vp[1];
                int lz = 0;
                uint32_t v, U_q, kappa;
                v = emax | 2u;
                if ((v & 0xFFFF0000u) == 0u) {
                    lz += 16u;
                    v <<= 16u;
                }
                if ((v & 0xFF000000u) == 0u) {
                    lz += 8u;
                    v <<= 8u;
                }
                if ((v & 0xF0000000u) == 0u) {
                    lz += 4u;
                    v <<= 4u;
                }
                if ((v & 0xC0000000u) == 0u) {
                    lz += 2u;
                    v <<= 2u;
                }
                if ((v & 0x80000000u) == 0u) lz += 1u;
                emax = 31u - (uint32_t)lz;
                /* gamma is 0 when the quad's first sample is significant; in
                 * that case kappa is 1, otherwise kappa is emax. */
                kappa = gamma ? emax : 1u;
                U_q = u_q + kappa;
                if (U_q > mmsbp2) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }

                {
                    uint32_t v_n = 0u, ignore;
                    JphQuadMs q;
                    jph_quad_ms_begin(&q, &magsgn);
                    dp[0] = jph_quad_ms_sample(&q, &magsgn, inf, 0u, U_q, p,
                                               &ignore);
                    {
                        uint32_t val = jph_quad_ms_sample(&q, &magsgn, inf, 1u,
                                                          U_q, p, &v_n);
                        if (y + 1u < height) dp[sstr] = val;
                    }
                    vp[0] = (uint32_t)(prev_v_n | v_n);
                    prev_v_n = 0;
                    ++dp;
                    ++x;
                    if (x >= width) {
                        jph_quad_ms_end(&q, &magsgn);
                        ++vp;
                        break;
                    }
                    dp[0] = jph_quad_ms_sample(&q, &magsgn, inf, 2u, U_q, p,
                                               &ignore);
                    {
                        uint32_t val = jph_quad_ms_sample(&q, &magsgn, inf, 3u,
                                                          U_q, p, &v_n);
                        if (y + 1u < height) dp[sstr] = val;
                    }
                    jph_quad_ms_end(&q, &magsgn);
                    prev_v_n = v_n;
                    ++dp;
                    ++x;
                }
                sp += 2u;
                ++vp;
            }
            vp[0] = (uint32_t)prev_v_n;
        }
    }

    if (num_passes > 1u) {
        uint16_t *sigma = scratch;
        uint32_t mstr = (width + 3u) >> 2u;
        uint16_t prev_row_sig[256u + 8u];
        JphMagSgn sigprop;

        mstr = ((mstr + 2u) + 7u) & ~7u;
        rc = jph_build_sigma_map(scratch, scratch_count, sstr, mstr, width, height, use_avx2);
        if (rc != EXR_SUCCESS) goto done;

        memset(prev_row_sig, 0, sizeof(prev_row_sig));
        sigprop = jph_forward_bits_make(sigprop_bits, sigprop_words,
                                        data + lengths1, lengths2, 0u);

        {
            uint32_t y;
            for (y = 0u; y < height; y += 4u) {
                uint32_t row_pattern = 0xffffu;
                uint32_t prev = 0u;
                uint16_t *prev_sig = prev_row_sig;
                uint16_t *cur_sig = sigma + (y >> 2u) * mstr;
                uint32_t *dpp = buf + (size_t)y * sstr;
                if (height - y < 4u) {
                    row_pattern = 0x7777u;
                    if (height - y < 3u) {
                        row_pattern = 0x3333u;
                        if (height - y < 2u) row_pattern = 0x1111u;
                    }
                }

                for (uint32_t x = 0u; x < width; x += 4u, ++cur_sig, ++prev_sig) {
                    uint32_t s = x + 4u - width;
                    uint32_t pattern = row_pattern >> ((s < 4u ? s : 0u) * 4u);
#if defined(EXR_X86)
                    if (use_avx2) {
                        jph_sigprop_quad_checked(
                            dpp + x, sstr, prev_sig, cur_sig, mstr, prev,
                            pattern, sigprop.buf, sigprop.words, sigprop.real_bits,
                            &sigprop.cursor, p, &prev);
                        continue;
                    }
#endif
                    uint32_t ps = jph_load_u32_from_u16(prev_sig);
                    uint32_t ns = jph_load_u32_from_u16(cur_sig + mstr);
                    uint32_t u = (ps & 0x88888888u) >> 3u;
                    uint32_t cs = jph_load_u32_from_u16(cur_sig);
                    uint32_t mbr, t, new_sig;

                    u |= (ns & 0x11111111u) << 3u;
                    mbr = cs;
                    mbr |= (cs & 0x77777777u) << 1u;
                    mbr |= (cs & 0xeeeeeeeeu) >> 1u;
                    mbr |= u;
                    t = mbr;
                    mbr |= t << 4u;
                    mbr |= t >> 4u;
                    mbr |= prev >> 12u;
                    mbr &= pattern;
                    mbr &= ~cs;

                    new_sig = mbr;
                    if (new_sig) {
                        uint32_t cwd = jph_magsgn_fetch(&sigprop);
                        uint32_t cnt = 0u;
                        uint32_t col_mask = 0x0fu;
                        uint32_t inv_sig = ~cs & pattern;
                        for (int bi = 0; bi < 16; bi += 4, col_mask <<= 4u) {
                            uint32_t sample_mask;
                            if ((col_mask & new_sig) == 0u) continue;

                            sample_mask = 0x1111u & col_mask;
                            if (new_sig & sample_mask) {
                                new_sig &= ~sample_mask;
                                if (cwd & 1u) new_sig |= (0x33u << bi) & inv_sig;
                                cwd >>= 1u;
                                ++cnt;
                            }
                            sample_mask <<= 1u;
                            if (new_sig & sample_mask) {
                                new_sig &= ~sample_mask;
                                if (cwd & 1u) new_sig |= (0x76u << bi) & inv_sig;
                                cwd >>= 1u;
                                ++cnt;
                            }
                            sample_mask <<= 1u;
                            if (new_sig & sample_mask) {
                                new_sig &= ~sample_mask;
                                if (cwd & 1u) new_sig |= (0xecu << bi) & inv_sig;
                                cwd >>= 1u;
                                ++cnt;
                            }
                            sample_mask <<= 1u;
                            if (new_sig & sample_mask) {
                                new_sig &= ~sample_mask;
                                if (cwd & 1u) new_sig |= (0xc8u << bi) & inv_sig;
                                cwd >>= 1u;
                                ++cnt;
                            }
                        }

                        if (new_sig) {
                            uint32_t *rdp = dpp + x;
                            uint32_t val = 3u << (p - 2u);
                            col_mask = 0x0fu;
                            for (int bi = 0; bi < 4; ++bi, ++rdp, col_mask <<= 4u) {
                                uint32_t sample_mask;
                                if ((col_mask & new_sig) == 0u) continue;

                                sample_mask = 0x1111u & col_mask;
                                if (new_sig & sample_mask) {
                                    rdp[0] = (cwd << 31u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                                sample_mask <<= 1u;
                                if ((new_sig & sample_mask) && y + 1u < height) {
                                    rdp[sstr] = (cwd << 31u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                                sample_mask <<= 1u;
                                if ((new_sig & sample_mask) && y + 2u < height) {
                                    rdp[2u * sstr] = (cwd << 31u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                                sample_mask <<= 1u;
                                if ((new_sig & sample_mask) && y + 3u < height) {
                                    rdp[3u * sstr] = (cwd << 31u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                            }
                        }
                        jph_magsgn_advance(&sigprop, cnt);
                    }

                    new_sig |= cs;
                    *prev_sig = (uint16_t)new_sig;
                    t = new_sig;
                    new_sig |= (t & 0x7777u) << 1u;
                    new_sig |= (t & 0xeeeeu) >> 1u;
                    prev = (new_sig | u) & 0xf000u;
                }
            }
        }

        if (num_passes > 2u) {
            JphVlcRev magref;
            magref = jph_mrp_rev_make(data + lengths1, lengths2,
                                       jph_reverse_use_avx2());

            for (uint32_t y = 0u; y < height; y += 4u) {
                uint16_t *cur_sig = sigma + (y >> 2u) * mstr;
                uint32_t *dpp = buf + (size_t)y * sstr;
                uint32_t half = 1u << (p - 2u);
                for (uint32_t x = 0u; x < width; x += 8u, cur_sig += 2u) {
                    uint32_t cwd = jph_mrp_rev_fetch(&magref);
                    uint32_t sig = jph_load_u32_from_u16(cur_sig);
                    uint32_t col_mask = 0x0fu;
                    if (sig) {
                        for (int j = 0; j < 8; ++j, col_mask <<= 4u) {
                            uint32_t sample_mask;
                            uint32_t *rdp;
                            if ((sig & col_mask) == 0u) continue;
                            rdp = dpp + x + (uint32_t)j;
                            sample_mask = 0x11111111u & col_mask;
                            for (int k = 0; k < 4; ++k) {
                                if (sig & sample_mask) {
                                    uint32_t sym = cwd & 1u;
                                    sym = (1u - sym) << (p - 1u);
                                    sym |= half;
                                    rdp[(size_t)k * sstr] ^= sym;
                                    cwd >>= 1u;
                                }
                                sample_mask <<= 1u;
                            }
                        }
                    }
                    (void)jph_vlc_rev_advance(&magref, jph_popcount32(sig));
                }
            }
        }
    }

    rc = jph_store_codeblock32(buf, buf_count, sstr, out64, out32, out_count,
                               out_stride, width, height,
                               kmax < 31u ? 31u - kmax : 0u, use_avx2);

done:
    return rc;
}


exr_result jph_decode_block_coefficients(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    const JphHtTables *htab,
    int64_t *_Nullable __counted_by_or_null(out_count) out64,
    int32_t *_Nullable __counted_by_or_null(out_count) out32,
    size_t out_count, uint32_t out_stride, uint32_t kmax,
    const exr_allocator *a, JphDecodeWorkspace *_Nullable ws, int use_avx2) {
    if (seg->missing_msbs >= 30u || kmax > 30u) {
        if (!out64 || out32) return EXR_ERROR_UNSUPPORTED;
        return jph_decode_block64_cleanup(seg, data, data_size, htab, out64,
                                          out_count, out_stride, kmax, a, ws);
    }
    if (ws)
        return jph_decode32_with_workspace(seg, data, data_size, htab, out64, out32,
            out_count, out_stride, kmax, a, ws, 0, use_avx2);
    JphDecodeWorkspace local = {0};
    exr_result rc = jph_decode32_with_workspace(seg, data, data_size, htab, out64, out32,
        out_count, out_stride, kmax, a, &local, 1, use_avx2);
    jph_decode_workspace_free(a, &local);
    return rc;
}
