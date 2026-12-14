/*
 * TinyEXR HTJ2K code-block coefficient and significance reconstruction.
 * Derived from OpenJPH (BSD-2-Clause, Aous Naman / Kakadu / UNSW).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_block.h"
#include "exr_jph_entropy_reader.h"
#include "exr_jph_readers.h"
#include "exr_safec_helpers.h"
#include "exr_jph_dbuf.h"

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static void jph_sigma_row_kernel(uint16_t *__counted_by(dst_count) dst,
    size_t dst_count, const uint16_t *__counted_by(2u * stride) src,
    uint32_t stride, uint32_t width) {
    (void)dst_count;
#if defined(EXR_X86)
    jph_build_sigma_row_avx2(dst, src, stride, width);
#else
    jph_build_sigma_row_neon(dst, src, stride, width);
#endif
}

__unsafe static void jph_coefficients64_kernel(int64_t *__counted_by(width) dst,
    const uint64_t *__counted_by(width) src, size_t width, unsigned shift) {
#if defined(EXR_X86)
    jph_extract_signmag_i64_to_i64_avx2(dst, src, width, shift);
#else
    jph_extract_signmag_i64_to_i64_neon(dst, src, width, shift);
#endif
}
#endif

static int jph_build_sigma_row_simd(uint16_t *__counted_by(dst_count) dst,
    size_t dst_count, const uint16_t *__counted_by(2u * stride) src,
    uint32_t stride, uint32_t width, int use_avx2) {
    size_t groups = (width + 7u) / 8u;
    if (groups * 8u > stride || groups * 2u >= dst_count) return 0;
#if defined(EXR_X86)
    if (use_avx2) {
        jph_sigma_row_kernel(dst, dst_count, src, stride, width);
        return 1;
    }
#elif defined(EXR_NEON)
    (void)use_avx2;
    jph_sigma_row_kernel(dst, dst_count, src, stride, width);
    return 1;
#else
    (void)dst;
    (void)src;
    (void)use_avx2;
#endif
    return 0;
}

/* Compact the quad rows in place into four-column significance masks.
 * Each output row precedes the next pair of source rows. */
exr_result jph_build_sigma_map(uint16_t *__counted_by(count) scratch, size_t count,
    uint32_t stride, uint32_t sigma_stride, uint32_t width, uint32_t height,
    int use_avx2) {
    if (!width || width > 128u || !height || height > 32u)
        return EXR_ERROR_CORRUPT;
    uint32_t groups = (width + 3u) / 4u;
    uint32_t rows = (height + 3u) / 4u;
    if (stride < groups * 4u || sigma_stride <= groups || sigma_stride > stride ||
        count / stride < 2u * rows || count / sigma_stride <= rows)
        return EXR_ERROR_CORRUPT;

    for (uint32_t row = 0; row < rows; ++row) {
        const uint16_t *src = scratch + (size_t)(2u * row) * stride;
        uint16_t *dst = scratch + (size_t)row * sigma_stride;
        if (!jph_build_sigma_row_simd(dst, sigma_stride, src, stride, width, use_avx2)) {
            for (uint32_t group = 0; group < groups; ++group) {
                const uint16_t *q = src + group * 4u;
                uint32_t t0 = ((q[0] & 0x30u) >> 4u) | ((q[0] & 0xc0u) >> 2u) |
                              ((q[2] & 0x30u) << 4u) | ((q[2] & 0xc0u) << 6u);
                uint32_t t1 = ((q[stride] & 0x30u) >> 2u) | (q[stride] & 0xc0u) |
                              ((q[stride + 2u] & 0x30u) << 6u) |
                              ((q[stride + 2u] & 0xc0u) << 8u);
                dst[group] = (uint16_t)(t0 | t1);
            }
        }
        dst[groups] = 0;
    }
    memset(scratch + (size_t)rows * sigma_stride, 0,
           sigma_stride * sizeof(uint16_t));
    return EXR_SUCCESS;
}

#if defined(EXR_X86) || defined(EXR_NEON)
__unsafe static void jph_coefficients32_to64_kernel(int64_t *__counted_by(width) dst,
    const uint32_t *__counted_by(width) src, size_t width, unsigned shift) {
#if defined(EXR_X86)
    jph_extract_signmag_i32_to_i64_avx2(dst, src, width, shift);
#else
    jph_extract_signmag_i32_to_i64_neon(dst, src, width, shift);
#endif
}
#endif

#if defined(EXR_X86)
__unsafe static void jph_coefficients32_kernel(int32_t *__counted_by(width) dst,
    const uint32_t *__counted_by(width) src, size_t width, unsigned shift) {
    jph_extract_signmag_i32_to_i32_avx2(dst, src, width, shift);
}
#endif

exr_result jph_store_codeblock32(const uint32_t *__counted_by(src_count) src,
    size_t src_count, size_t src_stride,
    int64_t *_Nullable __counted_by_or_null(out_count) out64,
    int32_t *_Nullable __counted_by_or_null(out_count) out32,
    size_t out_count, size_t out_stride, size_t width, size_t height,
    unsigned shift, int use_avx2) {
    if ((!out64 && !out32) || (out64 && out32) || shift >= 32u)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (!jph_block_destination_fits(width, height, src_stride, src_count) ||
        !jph_block_destination_fits(width, height, out_stride, out_count))
        return EXR_ERROR_CORRUPT;
    for (size_t y = 0; y < height; ++y) {
        const uint32_t *row = src + y * src_stride;
        size_t offset = y * out_stride;
#if defined(EXR_X86)
        if (use_avx2) {
            if (out64) jph_coefficients32_to64_kernel(out64 + offset, row, width, shift);
            if (out32) jph_coefficients32_kernel(out32 + offset, row, width, shift);
            continue;
        }
#elif defined(EXR_NEON)
        (void)use_avx2;
        if (out64) {
            jph_coefficients32_to64_kernel(out64 + offset, row, width, shift);
            continue;
        }
#else
        (void)use_avx2;
#endif
        for (size_t x = 0; x < width; ++x) {
            uint32_t word = row[x];
            int32_t magnitude = (int32_t)((word & 0x7fffffffu) >> shift);
            int32_t value = (word >> 31u) ? -magnitude : magnitude;
            if (out32) out32[offset + x] = value;
            if (out64) out64[offset + x] = value;
        }
    }
    return EXR_SUCCESS;
}

static void jph_extract_coefficients64(int64_t *__counted_by(width) dst,
    const uint64_t *__counted_by(width) src, size_t width, unsigned shift,
    int use_avx2) {
#if defined(EXR_X86)
    if (use_avx2) {
        jph_coefficients64_kernel(dst, src, width, shift);
        return;
    }
#elif defined(EXR_NEON)
    (void)use_avx2;
    jph_coefficients64_kernel(dst, src, width, shift);
    return;
#else
    (void)use_avx2;
#endif
    for (size_t x = 0; x < width; ++x) {
        uint64_t word = src[x];
        int64_t magnitude = (int64_t)((word & UINT64_C(0x7fffffffffffffff)) >> shift);
        dst[x] = (word >> 63u) ? -magnitude : magnitude;
    }
}

/* A quad's U_q above this would need more than the 57 bits OpenJPH's 64-bit
 * MagSgn reader is guaranteed to hold (it asserts on such streams). */
#define JPH_MS64_MAX_UQ 57u

static inline uint64_t jph_decode_magsgn_sample64(
    const uint8_t *__counted_by(cap) dbuf, size_t cap, uint32_t limit,
    size_t *pos, uint32_t inf, uint32_t bit, uint32_t u_q, uint32_t p,
    uint64_t *v_n) {
    uint64_t val = 0u;
    *v_n = 0u;
    if (inf & (1u << (4u + bit))) {
        uint64_t ms_val = jph_dfetch64(dbuf, cap, limit, *pos);
        uint32_t m_n = u_q - ((inf >> (12u + bit)) & 1u);
        if (m_n >= 63u) return 0u;
        *pos += m_n;
        val = ms_val << 63u;
        *v_n = ms_val & jph_mask64(m_n);
        *v_n |= (uint64_t)((inf >> (8u + bit)) & 1u) << m_n;
        *v_n |= 1u;
        val |= (*v_n + 2u) << (p - 1u);
    }
    return val;
}

static exr_result jph_decode_block64_with_workspace(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    const JphHtTables *htab, int64_t *__counted_by(out_count) out,
    size_t out_count, uint32_t out_stride, uint32_t kmax,
    const exr_allocator *a, JphDecodeWorkspace *work) {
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
    uint64_t *v_n_scratch;
    uint64_t *signmag;
    size_t scratch_count, v_n_count;
    exr_jph_mel_reader mel;
    uint8_t vlc_buf[JPH_VLC_DBUF_CAP + 72u];
    uint32_t vlc_bits = 0u, vlc_off = 0u, vlc_limit;
    uint8_t *msbuf;
    size_t ms_pos = 0u, mscap;
    uint32_t ms_limit;
    uint32_t run = 0, c_q;
    uint64_t vlc_val = 0u;
    uint16_t *sp;
    uint64_t *dp;
    uint64_t prev_v_n;
    int i;
    exr_result rc;

    int use_avx2 = (exr_cpu_caps() & EXR_SIMD_AVX2) != 0;

    /* Defense-in-depth: HT codeblocks are at most 128x32 (callers/validation
     * enforce this). Re-check locally so the fixed-size scratch math below
     * cannot be driven OOB if a future caller skips the guard. */
    if (width == 0u || height == 0u || width > 128u || height > 32u ||
        !jph_block_destination_fits(width, height, out_stride, out_count))
        return EXR_ERROR_CORRUPT;

    if (num_passes > 1u && lengths2 == 0u) num_passes = 1u;
    if (num_passes < 1u || num_passes > 3u) return EXR_ERROR_UNSUPPORTED;
    if (missing_msbs > 62u) return EXR_ERROR_CORRUPT;
    if (!data || lengths1 < 2u || lengths1 > data_size ||
        lengths2 > data_size - lengths1) return EXR_ERROR_CORRUPT;

    lcup = lengths1;
    scup = ((uint32_t)data[lcup - 1u] << 4) |
           (data[lcup - 2u] & 0x0Fu);
    if (scup < 2u || scup > lcup || scup > 4079u) return EXR_ERROR_CORRUPT;

    p = 62u - missing_msbs;
    if (p == 0u || (p == 1u && num_passes > 1u)) return EXR_ERROR_UNSUPPORTED;
    mmsbp2 = missing_msbs + 2u;
    sstr = ((width + 2u) + 7u) & ~7u;

    scratch_count = (size_t)sstr * (((height + 1u) >> 1u) + 1u);
    v_n_count = JPH_V_N_SIZE;
    rc = jph_prepare_codeblock64(a, work, scratch_count, v_n_count, (size_t)width * height);
    if (rc != EXR_SUCCESS) goto done;
    scratch = work->scratch64.data;
    v_n_scratch = work->v_n64.data;
    signmag = work->signmag64.data;
    if (!scratch || !v_n_scratch || !signmag) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }

    mel = exr_jph_mel_make(data + lcup - scup, (size_t)scup - 1u);
    vlc_limit = jph_destuff_vlc(data, lcup, scup, vlc_buf, sizeof(vlc_buf));
    rc = jph_buffer_reserve_u8(a, &work->magsgn_dbuf, (size_t)(lcup - scup) + 65u);
    if (rc != EXR_SUCCESS) goto done;
    msbuf = work->magsgn_dbuf.data;
    mscap = work->magsgn_dbuf.capacity;
    if (!msbuf) {
        rc = EXR_ERROR_OUT_OF_MEMORY;
        goto done;
    }
    ms_limit = jph_destuff_frwd64(data, lcup - scup, msbuf, mscap);

    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
    run = i ? ((run << 1u) | 1u) : (run << 1u);

    c_q = 0u;
    sp = scratch;
    {
        uint32_t x = 0u;
        while (x < width) {
            uint16_t t0, t1;
            uint32_t uvlc_mode, uvlc_entry, len, tmp;
            uint32_t q0_suffix_len, q0, q1, idx, u_bias;
            uint32_t cond0, cond1, u_ext;

            JPH_VLC_REFILL();
            t0 = htab->vlc_tbl0[c_q + ((uint32_t)vlc_val & 0x7Fu)];
            if (c_q == 0u) {
                run -= 2u;
                t0 = (run == UINT32_MAX) ? t0 : 0u;
                if ((int32_t)run < 0) {
                    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
                    run = i ? ((run << 1u) | 1u) : (run << 1u);
                }
            }
            sp[0] = t0;
            x += 2u;
            c_q = ((t0 & 0x10u) << 3u) | ((t0 & 0xE0u) << 2u);
            JPH_VLC_CONSUME(t0 & 0x7u);

            t1 = htab->vlc_tbl0[c_q + ((uint32_t)vlc_val & 0x7Fu)];
            if (c_q == 0u && x < width) {
                run -= 2u;
                t1 = (run == UINT32_MAX) ? t1 : 0u;
                if ((int32_t)run < 0) {
                    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
                    run = i ? ((run << 1u) | 1u) : (run << 1u);
                }
            }
            t1 = (x < width) ? t1 : 0u;
            sp[2] = t1;
            x += 2u;
            c_q = ((t1 & 0x10u) << 3u) | ((t1 & 0xE0u) << 2u);
            JPH_VLC_CONSUME(t1 & 0x7u);

            uvlc_mode = ((t0 & 0x8u) << 3u) | ((t1 & 0x8u) << 4u);
            if (uvlc_mode == 0xC0u) {
                run -= 2u;
                uvlc_mode += (run == UINT32_MAX) ? 0x40u : 0u;
                if ((int32_t)run < 0) {
                    if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS) i = 0;
                    run = i ? ((run << 1u) | 1u) : (run << 1u);
                }
            }
            idx = uvlc_mode + ((uint32_t)vlc_val & 0x3Fu);
            uvlc_entry = htab->uvlc_tbl0[idx];
            u_bias = htab->uvlc_bias[idx];
            JPH_VLC_CONSUME(uvlc_entry & 0x7u);
            uvlc_entry >>= 3u;
            len = uvlc_entry & 0xFu;
            tmp = (uint32_t)(vlc_val & ((UINT32_C(1) << len) - 1u));
            JPH_VLC_CONSUME(len);
            uvlc_entry >>= 4u;
            q0_suffix_len = uvlc_entry & 0x7u;
            uvlc_entry >>= 3u;
            q0 = (uvlc_entry & 0x7u) +
                 (tmp & ((UINT32_C(1) << q0_suffix_len) - 1u));
            q1 = (uvlc_entry >> 3u) + (tmp >> q0_suffix_len);

            cond0 = q0 - (u_bias & 0x3u) > 32u;
            u_ext = cond0 ? ((uint32_t)vlc_val & 0xFu) : 0u;
            JPH_VLC_CONSUME(cond0 ? 4u : 0u);
            q0 += u_ext << 2u;
            sp[1] = (uint16_t)(1u + q0);

            cond1 = q1 - (u_bias >> 2u) > 32u;
            u_ext = cond1 ? ((uint32_t)vlc_val & 0xFu) : 0u;
            JPH_VLC_CONSUME(cond1 ? 4u : 0u);
            q1 += u_ext << 2u;
            sp[3] = (uint16_t)(1u + q1);
            sp += 4u;
        }
    }
    sp[0] = sp[1] = 0u;

    {
        uint32_t y;
        for (y = 2u; y < height; y += 2u) {
            uint32_t x = 0u;
            sp = scratch + (y >> 1u) * sstr;
            c_q = 0u;
            while (x < width) {
                uint16_t t0, t1;
                uint32_t uvlc_entry, len, tmp;
                uint32_t q0, q1, q0_suffix_len, cond0, cond1, u_ext;

                c_q |= ((sp[0 - (int32_t)sstr] & 0xA0u) << 2u);
                c_q |= ((sp[2 - (int32_t)sstr] & 0x20u) << 4u);
                JPH_VLC_REFILL();
                t0 = htab->vlc_tbl1[c_q + ((uint32_t)vlc_val & 0x7Fu)];
                if (c_q == 0u) {
                    run -= 2u;
                    t0 = (run == UINT32_MAX) ? t0 : 0u;
                    if ((int32_t)run < 0) {
                        if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS)
                            i = 0;
                        run = i ? ((run << 1u) | 1u) : (run << 1u);
                    }
                }
                sp[0] = t0;
                x += 2u;

                c_q = ((t0 & 0x40u) << 2u) | ((t0 & 0x80u) << 1u);
                c_q |= sp[0 - (int32_t)sstr] & 0x80u;
                c_q |= ((sp[2 - (int32_t)sstr] & 0xA0u) << 2u);
                c_q |= ((sp[4 - (int32_t)sstr] & 0x20u) << 4u);
                JPH_VLC_CONSUME(t0 & 0x7u);

                t1 = htab->vlc_tbl1[c_q + ((uint32_t)vlc_val & 0x7Fu)];
                if (c_q == 0u && x < width) {
                    run -= 2u;
                    t1 = (run == UINT32_MAX) ? t1 : 0u;
                    if ((int32_t)run < 0) {
                        if (exr_jph_mel_get_run(&mel, &run, &i) != EXR_SUCCESS)
                            i = 0;
                        run = i ? ((run << 1u) | 1u) : (run << 1u);
                    }
                }
                t1 = (x < width) ? t1 : 0u;
                sp[2] = t1;
                x += 2u;

                c_q = ((t1 & 0x40u) << 2u) | ((t1 & 0x80u) << 1u);
                c_q |= sp[2 - (int32_t)sstr] & 0x80u;
                JPH_VLC_CONSUME(t1 & 0x7u);

                uvlc_entry = htab->uvlc_tbl1[((t0 & 0x8u) << 3u) |
                                             ((t1 & 0x8u) << 4u) |
                                             ((uint32_t)vlc_val & 0x3Fu)];
                JPH_VLC_CONSUME(uvlc_entry & 0x7u);
                uvlc_entry >>= 3u;
                len = uvlc_entry & 0xFu;
                tmp = (uint32_t)(vlc_val & ((UINT32_C(1) << len) - 1u));
                JPH_VLC_CONSUME(len);
                uvlc_entry >>= 4u;
                q0_suffix_len = uvlc_entry & 0x7u;
                uvlc_entry >>= 3u;
                q0 = (uvlc_entry & 0x7u) +
                     (tmp & ((UINT32_C(1) << q0_suffix_len) - 1u));
                q1 = (uvlc_entry >> 3u) + (tmp >> q0_suffix_len);

                cond0 = q0 > 32u;
                u_ext = cond0 ? ((uint32_t)vlc_val & 0xFu) : 0u;
                JPH_VLC_CONSUME(cond0 ? 4u : 0u);
                sp[1] = (uint16_t)(q0 + (u_ext << 2u));

                cond1 = q1 > 32u;
                u_ext = cond1 ? ((uint32_t)vlc_val & 0xFu) : 0u;
                JPH_VLC_CONSUME(cond1 ? 4u : 0u);
                sp[3] = (uint16_t)(q1 + (u_ext << 2u));
                sp += 4u;
            }
            sp[0] = sp[1] = 0u;
        }
    }

    {
        uint32_t x = 0u;
        uint64_t *vp = v_n_scratch;
        prev_v_n = 0u;
        sp = scratch;
        dp = signmag;
        while (x < width) {
            uint32_t inf = sp[0];
            uint32_t u_q = sp[1];
            uint64_t v_n;
            if (u_q > mmsbp2 || u_q > JPH_MS64_MAX_UQ) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }
            dp[0] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 0u, u_q, p,
                                                    &v_n);
            if (1u < height) {
                dp[width] =
                    jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 1u, u_q, p,
                                                     &v_n);
            } else {
                (void)jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 1u, u_q,
                                                      p, &v_n);
            }
            vp[0] = prev_v_n | v_n;
            prev_v_n = 0u;
            ++dp;
            ++x;
            if (x >= width) {
                ++vp;
                break;
            }
            dp[0] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 2u, u_q, p,
                                                    &v_n);
            if (1u < height) {
                dp[width] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 3u, u_q, p, &v_n);
            } else {
                (void)jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 3u, u_q, p, &v_n);
            }
            prev_v_n = v_n;
            ++dp;
            ++x;
            sp += 2u;
            ++vp;
        }
        vp[0] = prev_v_n;
    }

    {
        uint32_t y;
        for (y = 2u; y < height; y += 2u) {
            uint32_t x = 0u;
            uint64_t *vp = v_n_scratch;
            prev_v_n = 0u;
            sp = scratch + (y >> 1u) * sstr;
            dp = signmag + (size_t)y * width;
            while (x < width) {
                uint32_t inf = sp[0];
                uint32_t u_q = sp[1];
                uint32_t gamma = inf & 0xF0u;
                uint64_t emax_src;
                uint32_t emax, kappa, u_q_eff;
                uint64_t v_n;
                gamma &= gamma - 0x10u;
                emax_src = vp[0] | vp[1] | 2u; /* nonzero (| 2u) */
                emax = 63u - (uint32_t)jph_clz64(emax_src);
                kappa = gamma ? emax : 1u;
                u_q_eff = u_q + kappa;
                if (u_q_eff > mmsbp2 || u_q_eff > JPH_MS64_MAX_UQ) {
                    rc = EXR_ERROR_CORRUPT;
                    goto done;
                }
                dp[0] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 0u, u_q_eff, p, &v_n);
                if (y + 1u < height) {
                    dp[width] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 1u, u_q_eff, p, &v_n);
                } else {
                    (void)jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 1u, u_q_eff, p, &v_n);
                }
                vp[0] = prev_v_n | v_n;
                prev_v_n = 0u;
                ++dp;
                ++x;
                if (x >= width) {
                    ++vp;
                    break;
                }
                dp[0] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 2u, u_q_eff, p, &v_n);
                if (y + 1u < height) {
                    dp[width] = jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 3u, u_q_eff, p, &v_n);
                } else {
                    (void)jph_decode_magsgn_sample64(msbuf, mscap, ms_limit, &ms_pos, inf, 3u, u_q_eff, p, &v_n);
                }
                prev_v_n = v_n;
                ++dp;
                ++x;
                sp += 2u;
                ++vp;
            }
            vp[0] = prev_v_n;
        }
    }

    /* ---- SPP pass (significance propagation) ---- */
    if (num_passes > 1u) {
        uint16_t *sigma = scratch;
        uint32_t mstr = (width + 3u) >> 2u;
        uint16_t prev_row_sig[256u + 8u];
        JphFrwd64 sigprop;

        mstr = ((mstr + 2u) + 7u) & ~7u;
        rc = jph_build_sigma_map(scratch, scratch_count, sstr, mstr, width, height, use_avx2);
        if (rc != EXR_SUCCESS) goto done;

        memset(prev_row_sig, 0, sizeof(prev_row_sig));
        sigprop = jph_frwd64_make(data + lengths1, lengths2, 0u);

        {
            uint32_t y;
            for (y = 0u; y < height; y += 4u) {
                uint32_t row_pattern = 0xffffu;
                uint32_t prev = 0u;
                uint16_t *prev_sig = prev_row_sig;
                uint16_t *cur_sig = sigma + (y >> 2u) * mstr;
                uint64_t *dpp = signmag + (size_t)y * width;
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
                        uint32_t cwd = jph_frwd64_fetch32(&sigprop, 0u);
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
                            uint64_t *rdp = dpp + x;
                            uint64_t val = (uint64_t)3u << (p - 2u);
                            col_mask = 0x0fu;
                            for (uint32_t bi = 0; bi < 4u && bi < width - x; ++bi, ++rdp, col_mask <<= 4u) {
                                uint32_t sample_mask;
                                if ((col_mask & new_sig) == 0u) continue;

                                sample_mask = 0x1111u & col_mask;
                                if (new_sig & sample_mask) {
                                    rdp[0] = ((uint64_t)(cwd & 1u) << 63u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                                sample_mask <<= 1u;
                                if ((new_sig & sample_mask) && y + 1u < height) {
                                    rdp[width] = ((uint64_t)(cwd & 1u) << 63u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                                sample_mask <<= 1u;
                                if ((new_sig & sample_mask) && y + 2u < height) {
                                    rdp[2u * width] = ((uint64_t)(cwd & 1u) << 63u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                                sample_mask <<= 1u;
                                if ((new_sig & sample_mask) && y + 3u < height) {
                                    rdp[3u * width] = ((uint64_t)(cwd & 1u) << 63u) | val;
                                    cwd >>= 1u;
                                    ++cnt;
                                }
                            }
                        }
                        jph_frwd64_advance(&sigprop, cnt);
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
                                       use_avx2);

            for (uint32_t y = 0u; y < height; y += 4u) {
                uint16_t *cur_sig = sigma + (y >> 2u) * mstr;
                uint64_t *dpp = signmag + (size_t)y * width;
                uint64_t half = (uint64_t)1u << (p - 2u);
                for (uint32_t x = 0u; x < width; x += 8u, cur_sig += 2u) {
                    uint32_t cwd = jph_mrp_rev_fetch(&magref);
                    uint32_t sig = jph_load_u32_from_u16(cur_sig);
                    uint32_t col_mask = 0x0fu;
                    if (sig) {
                        for (uint32_t j = 0; j < 8u && j < width - x; ++j, col_mask <<= 4u) {
                            uint32_t sample_mask;
                            uint64_t *rdp;
                            if ((sig & col_mask) == 0u) continue;
                            rdp = dpp + x + (uint32_t)j;
                            sample_mask = 0x11111111u & col_mask;
                            for (uint32_t k = 0; k < 4u && k < height - y; ++k) {
                                if (sig & sample_mask) {
                                    uint64_t sym = ((uint64_t)(1u - (cwd & 1u))) << (p - 1u);
                                    sym |= half;
                                    rdp[(size_t)k * width] ^= sym;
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

    {
        uint32_t shift = kmax < 63u ? 63u - kmax : 0u;
        for (uint32_t y = 0; y < height; ++y) {
            const uint64_t *src = signmag + (size_t)y * width;
            int64_t *dst = out + (size_t)y * out_stride;
            jph_extract_coefficients64(dst, src, width, shift, use_avx2);
        }
    }
    rc = EXR_SUCCESS;

done:
    return rc;
}

exr_result jph_decode_block64_cleanup(const JphCodeblockSeg *seg,
    const uint8_t *__counted_by(data_size) data, size_t data_size,
    const JphHtTables *htab, int64_t *__counted_by(out_count) out,
    size_t out_count, uint32_t out_stride, uint32_t kmax,
    const exr_allocator *a, JphDecodeWorkspace *_Nullable ws) {
    if (ws)
        return jph_decode_block64_with_workspace(seg, data, data_size, htab,
                                                out, out_count, out_stride, kmax, a, ws);
    JphDecodeWorkspace local;
    jph_decode_workspace_init(&local);
    exr_result rc = jph_decode_block64_with_workspace(seg, data, data_size, htab,
        out, out_count, out_stride, kmax, a, &local);
    jph_decode_workspace_free(a, &local);
    return rc;
}
