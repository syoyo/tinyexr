/*
 * TinyEXR texcomp - Safe C contracts for functions declared in the legacy
 * texcomp.h: the same functions, re-declared so strict files call them
 * through checked contracts. Annotations match the definitions exactly.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_CONTRACTS_H_
#define TINYEXR_TEXCOMP_CONTRACTS_H_

#include "safec.h"
#include "texcomp.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

/* Platform primitive (plain-C texcomp_platform.c): no pointers. */
unsigned long long tc_xgetbv0_raw(void);

/* Option initializers: no ownership is taken or returned. */
void tc_astc_options_init(tc_astc_options *opt);
void tc_bc7_options_init(tc_bc7_options *opt);
void tc_bc1_options_init(tc_bc1_options *opt);
void tc_etc2_options_init(tc_etc2_options *opt);

void tc_set_bits(uint8_t *__counted_by(16) dst, uint32_t *bitpos,
                 uint32_t val, uint32_t nbits);
void tc_wr_u64(uint8_t *__counted_by(8) p, uint64_t v);
void tc_encode_bc4_block(const uint8_t v[16], uint8_t out[8]);
void tc_decode_bc4_block(const uint8_t in[8], uint8_t v[16]);
void tc_encode_bc1_color_block(const uint8_t px[16][4], int dxt1,
                               uint8_t out[8]);
void tc_decode_bc1_color_block(const uint8_t in[8], int dxt1,
                               uint8_t px[16][4]);

int tc_astc_cem7_unpack(const uint8_t v[4], int out0[3], int out1[3]);
int tc_astc_cem11_unpack(const uint8_t v[6], int out0[3], int out1[3]);
int tc_astc_cem15_unpack(const uint8_t v[8], int out0[4], int out1[4]);

uint32_t tc_luma_u8(const uint8_t *__counted_by(3) p);
size_t tc_astc_compressed_size(uint32_t width, uint32_t height,
                               const tc_astc_options *opt);
void tc_astc_cem11_pack(const int lns0[3], const int lns1[3], int level,
                        uint8_t v[6]);
void tc_astc_cem15_pack(const int lns0[3], const int lns1[3], int alns0,
                        int alns1, int level, uint8_t out[8]);
void tc_astc_cem7_pack(const int e0[3], const int e1[3], int level,
                       uint8_t v[4]);
void tc_wr_u24(uint8_t *__counted_by(3) p, uint32_t v);
int tc_mul_ovf_size(size_t a, size_t b, size_t *out);
void tc_bc6h_options_init(tc_bc6h_options *opt);

uint64_t tc_encode_astc_hdr_cem11_block(const int lns[16][3], uint8_t out[16]);
uint64_t tc_encode_astc_hdr_cem15_block(const int lns[16][4], uint8_t out[16]);
uint64_t tc_encode_astc_hdr_cem11_2subset_block(const int lns[16][3], uint8_t out[16]);
uint64_t tc_encode_astc_hdr_cem7_block(const int lns[16][3], uint8_t out[16]);

tc_result tc_astc_compress_rgba8(
    const uint8_t *__counted_by((size_t)height * stride) rgba,
    uint32_t width, uint32_t height, size_t stride,
    const tc_astc_options *opt,
    uint8_t *__counted_by(out_size) out_astc, size_t out_size);
tc_result tc_bc7_compress_rgba8(
    const uint8_t *__counted_by((size_t)height * stride) rgba,
    uint32_t width, uint32_t height, size_t stride,
    const tc_bc7_options *opt,
    uint8_t *__counted_by(out_size) out_bc7, size_t out_size);
tc_result tc_bc1_compress_rgba8(
    const uint8_t *__counted_by((size_t)height * stride) rgba,
    uint32_t width, uint32_t height, size_t stride,
    const tc_bc1_options *opt,
    uint8_t *__counted_by_or_null(out_size) out_bc1, size_t out_size);
tc_result tc_etc2_compress_rgba8(
    const uint8_t *__counted_by((size_t)height * stride) rgba,
    uint32_t width, uint32_t height, size_t stride,
    const tc_etc2_options *opt,
    uint8_t *__counted_by_or_null(out_size) out_etc2, size_t out_size);
int tc_astc_decode_block_rgba8(const uint8_t block[16], uint32_t bx,
                               uint32_t by,
                               uint8_t *__counted_by(bx * by * 4u) out_rgba);

#endif /* TINYEXR_TEXCOMP_CONTRACTS_H_ */
