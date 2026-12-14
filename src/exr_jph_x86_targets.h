/*
 * TinyEXR HTJ2K x86 target declarations.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_JPH_X86_TARGETS_H_
#define TINYEXR_EXR_JPH_X86_TARGETS_H_

/* Safe C rejects target on a checked definition. Inherit the ISA from these
 * declarations. All kernel bodies are compiled with their Safe C contracts. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

#define JPH_DECLARE_LOAD(name, vec, bytes, init, isa, type, tag) \
    EXR_TARGET(isa) static inline vec name##_##tag(const type *p);
#define JPH_DECLARE_STORE(name, vec, bytes, init, isa, type, tag) \
    EXR_TARGET(isa) static inline void name##_##tag(type *p, vec value);
JPH_VECTOR_OPERATIONS(JPH_DECLARE_LOAD, JPH_DECLARE_STORE)
#undef JPH_DECLARE_LOAD
#undef JPH_DECLARE_STORE

EXR_TARGET("avx2")
exr_result jph_validate_forward_stuffing_avx2(const uint8_t *data, size_t size,
                                              uint8_t max_after_ff);

EXR_TARGET("avx2")
JphReverseWord jph_vlc_unpack_avx2(uint32_t val, uint32_t prior_unstuff);

EXR_TARGET("avx2")
void jph_build_sigma_row_avx2(uint16_t *dst, const uint16_t *src,
                                     uint32_t stride, uint32_t width);

EXR_TARGET("sse2")
void jph_nlt_type3_i64_sse2(int64_t *data, size_t count, int64_t bias);

EXR_TARGET("avx2")
void jph_nlt_type3_i64_avx2(int64_t *data, size_t count, int64_t bias);

EXR_TARGET("sse2")
void jph_nlt_type3_i32_sse2(int32_t *data, size_t count, int32_t biasm1);

EXR_TARGET("avx2")
void jph_nlt_type3_i32_avx2(int32_t *data, size_t count, int32_t biasm1);

EXR_TARGET("sse4.1")
void jph_pack_i32_to_half_sse41(uint8_t *dst, const int32_t *src, size_t n);

EXR_TARGET("avx2")
void jph_pack_i32_to_half_avx2(uint8_t *dst, const int32_t *src, size_t n);

EXR_TARGET("avx2")
static __m256i jph_sra64x4(__m256i x, int s);

EXR_TARGET("avx2")
static __m256i jph_widen_i32x4(const int32_t *p);

EXR_TARGET("avx2")
static __m128i jph_narrow_i64x4(__m256i v);

EXR_TARGET("avx2")
exr_result jph_inverse_53_i32_avx2(const int32_t *low, size_t low_count,
                                   const int32_t *high, size_t high_count,
                                   int32_t *out, size_t out_count,
                                   int64_t *ev, int64_t *od);

EXR_TARGET("avx2")
exr_result jph_inverse_53_i32_bounded_avx2(const int32_t *low,
                                           size_t low_count,
                                           const int32_t *high,
                                           size_t high_count, int32_t *out,
                                           size_t out_count, int64_t *ev,
                                           int64_t *od);

EXR_TARGET("avx2")
static inline exr_result jph_inverse_53_i32_bounded_fast_core(
    const int32_t *low, size_t low_count, const int32_t *high,
    size_t high_count, int32_t *out, size_t out_count, int32_t *ev,
    int32_t *od);

EXR_TARGET("avx2")
exr_result jph_inverse_53_i32_bounded_fast_avx2(
    const int32_t *low, size_t low_count, const int32_t *high,
    size_t high_count, int32_t *out, size_t out_count, int32_t *ev,
    int32_t *od);

EXR_TARGET("avx2")
exr_result jph_inverse_53_i32_bounded_rows_avx2(
    const int32_t *data, size_t width, size_t rw, size_t rh, int32_t *temp,
    int32_t *ev, int32_t *od);

EXR_TARGET("avx2")
exr_result jph_inverse_53_vert_i32_avx2(const int32_t *temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int32_t *data, size_t width);

EXR_TARGET("avx2")
exr_result jph_inverse_53_vert_i32_bounded_avx2(const int32_t *temp, size_t rw,
                                               size_t lh, size_t hh,
                                               int32_t *data, size_t width);

EXR_TARGET("avx2")
void jph_inv53_even_row_i32_avx2(int32_t *lo, const int32_t *hl, const int32_t *hr,
                                 size_t n);

EXR_TARGET("avx2")
void jph_inv53_odd_row_i32_avx2(int32_t *hi, const int32_t *e0, const int32_t *e1,
                                size_t n);

EXR_TARGET("avx2")
exr_result jph_inverse_53_i64_avx2(const int64_t *low, size_t low_count,
                                   const int64_t *high, size_t high_count,
                                   int64_t *out, size_t out_count,
                                   int64_t *ev, int64_t *od);

EXR_TARGET("avx2")
exr_result jph_inverse_53_vert_i64_avx2(const int64_t *temp, size_t rw,
                                        size_t lh, size_t hh,
                                        int64_t *data, size_t width);

EXR_TARGET("avx2")
void jph_extract_signmag_i32_to_i64_avx2(int64_t *out, const uint32_t *buf,
                                         size_t n, unsigned shift);

EXR_TARGET("avx2")
void jph_extract_signmag_i32_to_i32_avx2(int32_t *out, const uint32_t *buf,
                                         size_t n, unsigned shift);

EXR_TARGET("avx2")
void jph_extract_signmag_i64_to_i64_avx2(int64_t *out, const uint64_t *buf,
                                         size_t n, unsigned shift);

EXR_TARGET("avx2")
static inline void jph_frwd_read_ff_avx2(JphFrwdAvx2 *msp);

EXR_TARGET("avx2")
JphFrwdAvx2 jph_frwd_make_ff_avx2(const uint8_t *data, size_t size);

EXR_TARGET("avx2")
static inline __m128i jph_frwd_fetch_ff_avx2(JphFrwdAvx2 *msp);

EXR_TARGET("avx2")
static inline void jph_frwd_advance_avx2(JphFrwdAvx2 *msp, uint32_t num_bits);

EXR_TARGET("avx2")
void jph_decode_four_quad16_avx2(uint32_t *row0, uint32_t *row1,
                                 uint16_t *bottom_vn,
                                 const uint16_t *inf_uq,
                                 const uint32_t *u_q,
                                 const uint64_t *bits, uint64_t real_bits,
                                 uint64_t *cursor, unsigned p16);

EXR_TARGET("avx2")
void jph_decode_four_quad16_frwd_avx2(uint32_t *row0, uint32_t *row1,
                                      uint16_t *bottom_vn,
                                      const uint16_t *inf_uq,
                                      const uint32_t *u_q,
                                      JphFrwdAvx2 *magsgn,
                                      unsigned p16);

EXR_TARGET("avx2")
uint32_t jph_destuff_frwd_ff_avx2(const uint8_t *src, uint32_t size,
                                  uint8_t *dst, size_t cap);

EXR_TARGET("avx2")
static inline __m128i jph_dfetch(const uint8_t *dbuf, size_t cap,
                                 size_t limit, size_t pos);

EXR_TARGET("avx2")
static inline __m256i jph_two_quad32_dbuf(__m256i inf, __m256i Uq,
                                          const uint8_t *dbuf, size_t cap,
                                          size_t limit, size_t *pos, unsigned p,
                                          __m128i *vn);

EXR_TARGET("avx2")
static inline __m256i jph_quad_pair_inf(const uint16_t *sp);

EXR_TARGET("avx2")
static inline __m256i jph_quad_pair_uq(uint32_t u0, uint32_t u1);

EXR_TARGET("avx2")
int jph_step2_32_dbuf_avx2(uint32_t *buf, size_t buf_count,
                           const uint16_t *scratch, size_t scratch_count,
                           uint32_t *vns, size_t vn_count,
                           const uint8_t *dbuf, size_t dcap,
                           uint32_t limit, uint32_t width, uint32_t height,
                           uint32_t sstr, uint32_t mmsbp2, unsigned p);

EXR_TARGET("avx2")
void jph_decode_two_quad32_frwd_avx2(uint32_t *row0, uint32_t *row1,
                                     uint32_t *bottom_vn,
                                     const uint16_t *inf_uq,
                                     const uint32_t *u_q,
                                     JphFrwdAvx2 *magsgn, unsigned p);

EXR_TARGET("avx2")
void jph_sigprop_quad_avx2(uint32_t *dpp, uint32_t sstr,
                           uint16_t *prev_sig, const uint16_t *cur_sig,
                           uint32_t mstr, uint32_t prev, uint32_t pattern,
                           const uint64_t *bits, uint64_t real_bits,
                           uint64_t *cursor, unsigned p,
                           uint32_t *out_prev);

EXR_TARGET("avx2")
exr_result jph_forward_53_i64_avx2(const int64_t *src, size_t n, int64_t *low,
                                   size_t low_count, int64_t *high,
                                   size_t high_count, int64_t *ev, int64_t *od);

EXR_TARGET("avx2")
exr_result jph_forward_53_vert_i64_avx2(const int64_t *data, size_t width,
                                        size_t rw, size_t lh, size_t hh,
                                        int64_t *temp);

EXR_TARGET("avx2")
exr_result jph_forward_53_i32_avx2(const int32_t *src, size_t n, int32_t *low,
                                    size_t low_count, int32_t *high,
                                    size_t high_count, int64_t *ev, int64_t *od);

EXR_TARGET("avx2")
exr_result jph_forward_53_vert_i32_avx2(const int32_t *data, size_t width,
                                        size_t rw, size_t lh, size_t hh,
                                        int32_t *temp);

EXR_TARGET("avx2")
static inline __m256i jph_even8_i32(__m256i a, __m256i b);

EXR_TARGET("avx2")
static inline __m256i jph_odd8_i32(__m256i a, __m256i b);

EXR_TARGET("avx2")
exr_result jph_forward_53_i32_bounded_avx2(const int32_t *src, size_t n,
                                           int32_t *low, size_t low_count,
                                           int32_t *high, size_t high_count);

EXR_TARGET("avx2")
exr_result jph_forward_53_vert_i32_bounded_avx2(const int32_t *data, size_t width,
                                                size_t rw, size_t lh, size_t hh,
                                                int32_t *temp);

EXR_TARGET("sse2")
static inline void jph_prep_quad_body_sse2(__m128i samples, uint32_t shift,
                                           uint32_t p, int *rho, int *e_qmax,
                                           int *e_q, uint64_t *s,
                                           uint64_t *max_val);

EXR_TARGET("sse2")
void jph_encode_prepare_quad_i32_sse2(const int64_t *plane_data,
                                       uint32_t stride, uint32_t x0,
                                       uint32_t y0, uint32_t x, uint32_t y,
                                       uint32_t shift, uint32_t p,
                                       int *rho, int *e_qmax, int *e_q,
                                       uint64_t *s, uint64_t *max_val);

EXR_TARGET("sse2")
void jph_encode_prepare_quad_from32_sse2(const int32_t *plane_data,
                                          uint32_t stride, uint32_t x0,
                                          uint32_t y0, uint32_t x, uint32_t y,
                                          uint32_t shift, uint32_t p,
                                          int *rho, int *e_qmax, int *e_q,
                                          uint64_t *s, uint64_t *max_val);

EXR_TARGET("avx2")
void jph_enc_proc_pixel_8q_avx2(const int32_t *row0, const int32_t *row1,
                                int contiguous, uint32_t shift, uint32_t p,
                                int32_t *eq, int32_t *sarr,
                                int32_t *rho8, int32_t *eqmax8,
                                uint64_t *max_val);

EXR_TARGET("avx2")
void jph_enc_context_8q_avx2(int initial, const int32_t *eq,
                             const int32_t *rho8, const int32_t *eqmax8,
                             int32_t *e_line, int32_t *cx_line, uint32_t xv,
                             int *prev_cq, int *prev_e, int *prev_cx,
                             int32_t *cq8, int32_t *eps8, int32_t *uq8,
                             int32_t *Uq8);

EXR_TARGET("avx2")
void jph_enc_ms_prep_8q_avx2(const int32_t *rho8, const int32_t *Uq8,
                             const int32_t *tuple8, const int32_t *sarr,
                             int32_t *m_n, int32_t *cwd_s);

EXR_TARGET("sse2")
size_t jph_deinterleave_half_sse2(const uint8_t *src, int32_t *dst,
                                   size_t count);

EXR_TARGET("avx2")
size_t jph_deinterleave_half_avx2(const uint8_t *src, int32_t *dst,
                                   size_t count);

EXR_TARGET("avx2")
size_t jph_inverse_rct_i32_avx2(int32_t *c0, int32_t *c1, int32_t *c2,
                                size_t count);

EXR_TARGET("avx2")
size_t jph_forward_rct_i32_avx2(int32_t *c0, int32_t *c1, int32_t *c2,
                                size_t count);

EXR_TARGET("sse2")
static inline __m128i jph_abs_epi32_sse2(__m128i v);

EXR_TARGET("sse2")
size_t jph_inverse_rct_i32_sse2(int32_t *c0, int32_t *c1, int32_t *c2,
                                size_t count);

EXR_TARGET("sse2")
size_t jph_forward_rct_i32_sse2(int32_t *c0, int32_t *c1, int32_t *c2,
                                size_t count);

#endif
