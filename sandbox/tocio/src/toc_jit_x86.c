/*
 * tocio - x86-64 JIT code emitter (SSE2 / AVX). Writes machine code for an op
 * chain into a byte buffer; toc_jit.c maps it executable and runs it.
 *
 * The emitted function is `void fn(float *rgba, size_t npix)` over interleaved
 * RGBA. matrix/range are inlined as SIMD (bit-exact with the matching
 * interpreter tier); every other op calls toc_apply_op_pixel(op, px, ch) with
 * the op's address baked in. `channels` is baked at compile time.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_jit.h"

#if defined(__x86_64__) || defined(_M_X64)

#include "toc_jit_buf.h"

/* ---- instruction emitters (SSE2; xmm regs limited to 0,1,5,6 = no REX) --- */
static void mov_rax_imm64(toc_jit_code *c, uint64_t v) { e1(c, 0x48); e1(c, 0xB8); e8(c, v); }
static void mov_rdi_imm64(toc_jit_code *c, uint64_t v) { e1(c, 0x48); e1(c, 0xBF); e8(c, v); }
static void mov_edx_imm32(toc_jit_code *c, uint32_t v) { e1(c, 0xBA); e4(c, v); }
static void mov_rsi_r12(toc_jit_code *c) { e1(c, 0x4C); e1(c, 0x89); e1(c, 0xE6); }
static void call_rax(toc_jit_code *c) { e1(c, 0xFF); e1(c, 0xD0); }

/* movups xmm<reg>, [rax + disp32] */
static void ld_xmm_rax(toc_jit_code *c, int reg, uint32_t disp) {
    e1(c, 0x0F); e1(c, 0x10);
    e1(c, 0x80u | ((unsigned)reg << 3)); /* mod=10, rm=000 (rax) */
    e4(c, disp);
}
/* movups xmm<reg>, [r12]  /  movups [r12], xmm<reg> */
static void ld_xmm_r12(toc_jit_code *c, int reg) {
    e1(c, 0x41); e1(c, 0x0F); e1(c, 0x10);
    e1(c, 0x04u | ((unsigned)reg << 3)); e1(c, 0x24);
}
static void st_xmm_r12(toc_jit_code *c, int reg) {
    e1(c, 0x41); e1(c, 0x0F); e1(c, 0x11);
    e1(c, 0x04u | ((unsigned)reg << 3)); e1(c, 0x24);
}
static void pshufd(toc_jit_code *c, int dst, int src, unsigned imm) {
    e1(c, 0x66); e1(c, 0x0F); e1(c, 0x70);
    e1(c, 0xC0u | ((unsigned)dst << 3) | (unsigned)src); e1(c, imm);
}
static void sse_rr(toc_jit_code *c, unsigned op2, int dst, int src) {
    e1(c, 0x0F); e1(c, op2);
    e1(c, 0xC0u | ((unsigned)dst << 3) | (unsigned)src);
}
/* 66-prefixed packed-integer reg,reg form. */
static void sse66_rr(toc_jit_code *c, unsigned op2, int dst, int src) {
    e1(c, 0x66); e1(c, 0x0F); e1(c, op2);
    e1(c, 0xC0u | ((unsigned)dst << 3) | (unsigned)src);
}
#define mulps(c, d, s) sse_rr(c, 0x59, d, s)
#define addps(c, d, s) sse_rr(c, 0x58, d, s)
#define subps(c, d, s) sse_rr(c, 0x5C, d, s)
#define divps(c, d, s) sse_rr(c, 0x5E, d, s)
#define maxps(c, d, s) sse_rr(c, 0x5F, d, s)
#define minps(c, d, s) sse_rr(c, 0x5D, d, s)
#define movaps(c, d, s) sse_rr(c, 0x28, d, s)
#define cvtdq2ps(c, d, s) sse_rr(c, 0x5B, d, s)
#define cvtps2dq(c, d, s) sse66_rr(c, 0x5B, d, s)
#define pand(c, d, s) sse66_rr(c, 0xDB, d, s)
#define por(c, d, s) sse66_rr(c, 0xEB, d, s)
#define paddd(c, d, s) sse66_rr(c, 0xFE, d, s)
#define psubd(c, d, s) sse66_rr(c, 0xFA, d, s)
/* psrld/pslld xmm, imm8 (66 0F 72 /2 or /6) */
static void psrld_i(toc_jit_code *c, int reg, unsigned imm) {
    e1(c, 0x66); e1(c, 0x0F); e1(c, 0x72);
    e1(c, 0xD0u | (unsigned)reg); e1(c, imm);
}
static void pslld_i(toc_jit_code *c, int reg, unsigned imm) {
    e1(c, 0x66); e1(c, 0x0F); e1(c, 0x72);
    e1(c, 0xF0u | (unsigned)reg); e1(c, imm);
}
/* broadcast a 32-bit constant to all 4 lanes of xmm<reg> via eax. */
static void bcast_bits(toc_jit_code *c, int reg, uint32_t bits) {
    e1(c, 0xB8); e4(c, bits);                 /* mov eax, imm32 */
    e1(c, 0x66); e1(c, 0x0F); e1(c, 0x6E);    /* movd xmm<reg>, eax */
    e1(c, 0xC0u | ((unsigned)reg << 3));
    e1(c, 0x66); e1(c, 0x0F); e1(c, 0x70);    /* pshufd xmm,xmm,0 */
    e1(c, 0xC0u | ((unsigned)reg << 3) | (unsigned)reg); e1(c, 0x00);
}
static void bcast_f(toc_jit_code *c, int reg, float v) {
    bcast_bits(c, reg, toc_f32_bits(v));
}

/* 4-wide log2 in place on xmm1; scratch xmm2,xmm3,xmm4,xmm7. Matches the
 * scalar toc_log2f formulation (atanh series). */
static void emit_log2_xmm1(toc_jit_code *c) {
    movaps(c, 2, 1);                 /* xmm2 = bits copy for exponent */
    psrld_i(c, 2, 23);
    bcast_bits(c, 7, 0xffu); pand(c, 2, 7);
    bcast_bits(c, 7, 127u);  psubd(c, 2, 7);
    cvtdq2ps(c, 2, 2);               /* xmm2 = e_f */
    bcast_bits(c, 7, 0x7fffffu); pand(c, 1, 7);
    bcast_bits(c, 7, 0x3f800000u); por(c, 1, 7);  /* xmm1 = m in [1,2) */
    bcast_f(c, 7, 1.0f);
    movaps(c, 3, 1); subps(c, 3, 7); /* m-1 */
    addps(c, 1, 7);                  /* m+1 */
    divps(c, 3, 1);                  /* xmm3 = t */
    movaps(c, 4, 3); mulps(c, 4, 4); /* xmm4 = t2 */
    bcast_f(c, 1, 1.0f / 9.0f);
    mulps(c, 1, 4); bcast_f(c, 7, 1.0f / 7.0f); addps(c, 1, 7);
    mulps(c, 1, 4); bcast_f(c, 7, 1.0f / 5.0f); addps(c, 1, 7);
    mulps(c, 1, 4); bcast_f(c, 7, 1.0f / 3.0f); addps(c, 1, 7);
    mulps(c, 1, 4); bcast_f(c, 7, 1.0f);        addps(c, 1, 7); /* poly */
    bcast_f(c, 7, 2.0f); mulps(c, 3, 7);        /* 2t */
    mulps(c, 1, 3);                              /* ln = poly*2t */
    bcast_f(c, 7, 1.4426950408889634f); mulps(c, 1, 7);
    addps(c, 1, 2);                  /* xmm1 = log2 */
}

/* 4-wide exp2 in place on xmm1; scratch xmm2,xmm3,xmm4,xmm5,xmm7. */
static void emit_exp2_xmm1(toc_jit_code *c) {
    bcast_f(c, 7, 127.0f);  minps(c, 1, 7);
    bcast_f(c, 7, -126.0f); maxps(c, 1, 7);
    cvtps2dq(c, 2, 1);               /* xmm2 = k_int (round nearest) */
    cvtdq2ps(c, 3, 2);               /* xmm3 = k_f */
    movaps(c, 4, 1); subps(c, 4, 3); /* xmm4 = f */
    bcast_f(c, 7, 0.6931471805599453f); mulps(c, 4, 7); /* g = f*ln2 */
    bcast_f(c, 5, 1.0f / 720.0f);
    mulps(c, 5, 4); bcast_f(c, 7, 1.0f / 120.0f); addps(c, 5, 7);
    mulps(c, 5, 4); bcast_f(c, 7, 1.0f / 24.0f);  addps(c, 5, 7);
    mulps(c, 5, 4); bcast_f(c, 7, 1.0f / 6.0f);   addps(c, 5, 7);
    mulps(c, 5, 4); bcast_f(c, 7, 0.5f);          addps(c, 5, 7);
    mulps(c, 5, 4); bcast_f(c, 7, 1.0f);          addps(c, 5, 7);
    mulps(c, 5, 4); bcast_f(c, 7, 1.0f);          addps(c, 5, 7); /* p */
    bcast_bits(c, 7, 127u); paddd(c, 2, 7); pslld_i(c, 2, 23); /* 2^k bits */
    mulps(c, 5, 2);                  /* p * 2^k */
    movaps(c, 1, 5);                 /* xmm1 = exp2 */
}

/* EXPONENT (ch==4): v = pow(max(0,v), e[4]) per lane. NOTE bcast_* clobbers
 * eax (= low 32 of rax), so the op pointer is reloaded after the log2 pass. */
static void emit_exponent(toc_jit_code *c, const toc_op *op) {
    uint32_t E = (uint32_t)offsetof(toc_op, u.exponent.e);
    ld_xmm_r12(c, 0);
    bcast_f(c, 7, 0.0f); maxps(c, 0, 7);             /* max(v,0) */
    bcast_f(c, 7, 1.17549435e-38f); maxps(c, 0, 7);  /* >= FLT_MIN for log2 */
    movaps(c, 1, 0);
    emit_log2_xmm1(c);
    mov_rax_imm64(c, jit_addr(op));                   /* reload (bcast hit eax) */
    ld_xmm_rax(c, 2, E); mulps(c, 1, 2);             /* y = e*log2(v) */
    emit_exp2_xmm1(c);
    movaps(c, 0, 1);
    st_xmm_r12(c, 0);
}

static void emit_matrix(toc_jit_code *c, const toc_op *op) {
    uint32_t M = (uint32_t)offsetof(toc_op, u.matrix.m);
    uint32_t O = (uint32_t)offsetof(toc_op, u.matrix.off);
    mov_rax_imm64(c, jit_addr(op));
    ld_xmm_r12(c, 0);            /* xmm0 = v(r,g,b,a) */
    pshufd(c, 1, 0, 0x00);       /* xmm1 = r */
    ld_xmm_rax(c, 5, M + 0);  mulps(c, 5, 1);
    pshufd(c, 1, 0, 0x55);       /* g */
    ld_xmm_rax(c, 6, M + 16); mulps(c, 6, 1); addps(c, 5, 6);
    pshufd(c, 1, 0, 0xAA);       /* b */
    ld_xmm_rax(c, 6, M + 32); mulps(c, 6, 1); addps(c, 5, 6);
    pshufd(c, 1, 0, 0xFF);       /* a */
    ld_xmm_rax(c, 6, M + 48); mulps(c, 6, 1); addps(c, 5, 6);
    ld_xmm_rax(c, 6, O);      addps(c, 5, 6);
    st_xmm_r12(c, 5);
}

/* ---- AVX (256-bit, 2 pixels/iter) encoders + kernels -------------------- */
/* vmovups ymm<r>,[r12] / [r12],ymm<r> (3-byte VEX, B bit for r12 base) */
static void vld_ymm_r12(toc_jit_code *c, int r) {
    e1(c, 0xC4); e1(c, 0xC1); e1(c, 0x7C); e1(c, 0x10);
    e1(c, 0x04u | ((unsigned)r << 3)); e1(c, 0x24);
}
static void vst_ymm_r12(toc_jit_code *c, int r) {
    e1(c, 0xC4); e1(c, 0xC1); e1(c, 0x7C); e1(c, 0x11);
    e1(c, 0x04u | ((unsigned)r << 3)); e1(c, 0x24);
}
/* vbroadcastf128 ymm<r>, [rax+disp32] */
static void vbcast128_rax(toc_jit_code *c, int r, uint32_t disp) {
    e1(c, 0xC4); e1(c, 0xE2); e1(c, 0x7D); e1(c, 0x1A);
    e1(c, 0x80u | ((unsigned)r << 3)); e4(c, disp);
}
/* vpermilps ymm<d>, ymm<s>, imm8 */
static void vpermilps(toc_jit_code *c, int d, int s, unsigned imm) {
    e1(c, 0xC4); e1(c, 0xE3); e1(c, 0x7D); e1(c, 0x04);
    e1(c, 0xC0u | ((unsigned)d << 3) | (unsigned)s); e1(c, imm);
}
/* 3-operand 256-bit float op (C5 form): dst = op(src1, src2). */
static void vex_rrr(toc_jit_code *c, unsigned op2, int d, int s1, int s2) {
    e1(c, 0xC5);
    e1(c, 0x80u | (((~(unsigned)s1) & 0xfu) << 3) | 0x04u); /* vvvv=~s1, L=1 */
    e1(c, op2);
    e1(c, 0xC0u | ((unsigned)d << 3) | (unsigned)s2);
}
#define vmulps(c, d, a, b) vex_rrr(c, 0x59, d, a, b)
#define vaddps(c, d, a, b) vex_rrr(c, 0x58, d, a, b)
#define vmaxps(c, d, a, b) vex_rrr(c, 0x5F, d, a, b)
#define vminps(c, d, a, b) vex_rrr(c, 0x5D, d, a, b)
static void vzeroupper(toc_jit_code *c) { e1(c, 0xC5); e1(c, 0xF8); e1(c, 0x77); }

static void emit_matrix_avx2(toc_jit_code *c, const toc_op *op) {
    uint32_t M = (uint32_t)offsetof(toc_op, u.matrix.m);
    uint32_t O = (uint32_t)offsetof(toc_op, u.matrix.off);
    mov_rax_imm64(c, jit_addr(op));
    vld_ymm_r12(c, 0);                 /* ymm0 = 2 pixels */
    vpermilps(c, 1, 0, 0x00); vbcast128_rax(c, 5, M + 0);  vmulps(c, 5, 5, 1);
    vpermilps(c, 1, 0, 0x55); vbcast128_rax(c, 6, M + 16); vmulps(c, 6, 6, 1); vaddps(c, 5, 5, 6);
    vpermilps(c, 1, 0, 0xAA); vbcast128_rax(c, 6, M + 32); vmulps(c, 6, 6, 1); vaddps(c, 5, 5, 6);
    vpermilps(c, 1, 0, 0xFF); vbcast128_rax(c, 6, M + 48); vmulps(c, 6, 6, 1); vaddps(c, 5, 5, 6);
    vbcast128_rax(c, 6, O); vaddps(c, 5, 5, 6);
    vst_ymm_r12(c, 5);
}

static void emit_range_avx2(toc_jit_code *c, const toc_op *op) {
    uint32_t S = (uint32_t)offsetof(toc_op, u.range.scale);
    uint32_t OF = (uint32_t)offsetof(toc_op, u.range.offset);
    uint32_t MN = (uint32_t)offsetof(toc_op, u.range.min);
    uint32_t MX = (uint32_t)offsetof(toc_op, u.range.max);
    mov_rax_imm64(c, jit_addr(op));
    vld_ymm_r12(c, 0);
    vbcast128_rax(c, 1, S);  vmulps(c, 0, 0, 1);
    vbcast128_rax(c, 1, OF); vaddps(c, 0, 0, 1);
    if (op->u.range.clamp_lo) { vbcast128_rax(c, 1, MN); vmaxps(c, 0, 0, 1); }
    if (op->u.range.clamp_hi) { vbcast128_rax(c, 1, MX); vminps(c, 0, 0, 1); }
    vst_ymm_r12(c, 0);
}

static void emit_range(toc_jit_code *c, const toc_op *op) {
    uint32_t S = (uint32_t)offsetof(toc_op, u.range.scale);
    uint32_t OF = (uint32_t)offsetof(toc_op, u.range.offset);
    uint32_t MN = (uint32_t)offsetof(toc_op, u.range.min);
    uint32_t MX = (uint32_t)offsetof(toc_op, u.range.max);
    mov_rax_imm64(c, jit_addr(op));
    ld_xmm_r12(c, 0);
    ld_xmm_rax(c, 1, S);  mulps(c, 0, 1);
    ld_xmm_rax(c, 1, OF); addps(c, 0, 1);
    if (op->u.range.clamp_lo) { ld_xmm_rax(c, 1, MN); maxps(c, 0, 1); }
    if (op->u.range.clamp_hi) { ld_xmm_rax(c, 1, MX); minps(c, 0, 1); }
    st_xmm_r12(c, 0);
}



/* call toc_apply_op_pixel(op, r12, ch); helper = its address */
static void patch_rel32(toc_jit_code *c, size_t site, size_t target) {
    int32_t r = (int32_t)((int64_t)target - (int64_t)(site + 4));
    patch_u32(c, site, (uint32_t)r);
}


/* ---- inline LUT1D (scalar SSE2, bit-exact with toc_lut1d_apply_pixel) ---- */
static void movss_ld_r12(toc_jit_code *c, int reg, unsigned disp8) {
    e1(c, 0xF3); e1(c, 0x41); e1(c, 0x0F); e1(c, 0x10);
    e1(c, 0x44u | ((unsigned)reg << 3)); e1(c, 0x24); e1(c, disp8);
}
static void movss_st_r12(toc_jit_code *c, int reg, unsigned disp8) {
    e1(c, 0xF3); e1(c, 0x41); e1(c, 0x0F); e1(c, 0x11);
    e1(c, 0x44u | ((unsigned)reg << 3)); e1(c, 0x24); e1(c, disp8);
}
/* movss xmm<reg>, [rax + rdx*4 + disp8] (caller must set edx=0 for scalar) */
static void movss_ld_rax_rdx(toc_jit_code *c, int reg, unsigned disp8) {
    e1(c, 0xF3); e1(c, 0x0F); e1(c, 0x10);
    e1(c, 0x44u | ((unsigned)reg << 3)); e1(c, 0x90); e1(c, disp8);
}
static void ss_rr(toc_jit_code *c, unsigned op2, int dst, int src) {
    e1(c, 0xF3); e1(c, 0x0F); e1(c, op2);
    e1(c, 0xC0u | ((unsigned)dst << 3) | (unsigned)src);
}
#define subss(c, d, s) ss_rr(c, 0x5C, d, s)
#define addss(c, d, s) ss_rr(c, 0x58, d, s)
#define mulss(c, d, s) ss_rr(c, 0x59, d, s)
#define divss(c, d, s) ss_rr(c, 0x5E, d, s)
#define maxss(c, d, s) ss_rr(c, 0x5F, d, s)
#define minss(c, d, s) ss_rr(c, 0x5D, d, s)
static void fconst(toc_jit_code *c, int reg, float v) {
    e1(c, 0xB8); e4(c, toc_f32_bits(v));      /* mov eax, bits */
    e1(c, 0x66); e1(c, 0x0F); e1(c, 0x6E);    /* movd xmm<reg>, eax */
    e1(c, 0xC0u | ((unsigned)reg << 3));
}
static void xor_edx(toc_jit_code *c) { e1(c, 0x31); e1(c, 0xD2); }
static void cvttss2si_edx(toc_jit_code *c) {
    e1(c, 0xF3); e1(c, 0x0F); e1(c, 0x2C); e1(c, 0xD0);
}
static void cvtsi2ss_xmm1_edx(toc_jit_code *c) {
    e1(c, 0xF3); e1(c, 0x0F); e1(c, 0x2A); e1(c, 0xCA);
}
static void cmp_edx_imm32(toc_jit_code *c, uint32_t v) {
    e1(c, 0x81); e1(c, 0xFA); e4(c, v);
}
static void add_edx_imm8(toc_jit_code *c, uint8_t v) {
    e1(c, 0x83); e1(c, 0xC2); e1(c, v);
}
static void shl_edx_imm8(toc_jit_code *c, uint8_t v) {
    e1(c, 0xC1); e1(c, 0xE2); e1(c, v);
}
static void imul_edx_3(toc_jit_code *c) { e1(c, 0x6B); e1(c, 0xD2); e1(c, 0x03); }

/* One channel of `TOC_OP_LUT1D`: scalar SSE2, bit-exact with
 * `toc_lut1d_apply_pixel`. Scratch: rax, edx, xmm0..xmm3. */
static void emit_lut1d_channel(toc_jit_code *c, const toc_op *op, unsigned ch) {
    const toc_lut1d *L = &op->lut1d;
    int N = L->length, stride = L->channels == 1 ? 1 : 3;
    float den = L->domain_max - L->domain_min;
    uint32_t D = (uint32_t)offsetof(toc_op, lut1d.data);
    uint32_t dmin = (uint32_t)offsetof(toc_op, lut1d.domain_min);

    movss_ld_r12(c, 0, ch * 4);                  /* xmm0 = px[ch] */
    mov_rax_imm64(c, jit_addr(op));
    xor_edx(c);
    movss_ld_rax_rdx(c, 1, dmin);                /* xmm1 = domain_min */
    subss(c, 0, 1);                              /* x - domain_min */
    fconst(c, 2, den);
    divss(c, 0, 2);                              /* u */
    fconst(c, 1, 0.0f); maxss(c, 0, 1);          /* !(u>0) -> 0 (NaN -> 0) */
    fconst(c, 1, 1.0f); minss(c, 0, 1);          /* u>1 -> 1 */
    fconst(c, 1, (float)(N - 1)); mulss(c, 0, 1);/* g = u*(N-1) */
    cvttss2si_edx(c);                            /* i = (int)g */
    cmp_edx_imm32(c, (uint32_t)(N - 1));
    e1(c, 0x7C); e1(c, 0x05);                    /* jl +5 -> keep i */
    mov_edx_imm32(c, (uint32_t)(N - 2));         /* else i = N-2 */
    cvtsi2ss_xmm1_edx(c);
    subss(c, 0, 1);                              /* xmm0 = f = g - i */
    mov_rax_imm64(c, jit_addr(op) + D);
    e1(c, 0x48); e1(c, 0x8B); e1(c, 0x00);      /* mov rax, [rax] (lut1d.data) */
    if (stride == 3) imul_edx_3(c);
    else if (stride == 2) shl_edx_imm8(c, 1);
    {   /* interleaved LUT: channel offset applies only for 3-channel LUTs */
        unsigned disp = (stride == 3) ? ch * 4u : 0u;
        movss_ld_rax_rdx(c, 2, disp);            /* xmm2 = a */
        add_edx_imm8(c, (uint8_t)stride);
        movss_ld_rax_rdx(c, 3, disp);            /* xmm3 = b */
    }
    if (L->interp == TOC_INTERP_NEAREST) {
        fconst(c, 1, 0.5f);
        e1(c, 0x0F); e1(c, 0x2F); e1(c, 0xC8);   /* comiss xmm1(0.5), xmm0(f) */
        e1(c, 0x77); e1(c, 2);                   /* ja -> pick a (f < 0.5) */
        e1(c, 0xEB); e1(c, 17);                  /* jmp -> store (keep b) */
        movaps(c, 3, 2);                         /* xmm3 = a (3 bytes) */
        e1(c, 0xEB); e1(c, 12);                  /* jmp -> store */
    }
    subss(c, 3, 2); mulss(c, 3, 0); addss(c, 3, 2); /* a + (b-a)*f */
    movss_st_r12(c, 3, ch * 4);
}

static int can_inline_lut1d(const toc_op *op) {
    if (op->kind != TOC_OP_LUT1D || op->lut1d.hue_adjust) return 0;
    if (op->lut1d.length < 2 || (op->lut1d.channels != 1 && op->lut1d.channels != 3)) return 0;
    if (op->lut1d.interp != TOC_INTERP_LINEAR && op->lut1d.interp != TOC_INTERP_NEAREST) return 0;
    return 1;
}

static void emit_helper_call(toc_jit_code *c, const toc_op *op, int ch,
                             uint64_t helper) {
    mov_rdi_imm64(c, jit_addr(op));
    mov_rsi_r12(c);
    mov_edx_imm32(c, (uint32_t)ch);
    mov_rax_imm64(c, helper);
    call_rax(c);
}

static void emit_op_sse(toc_jit_code *c, const toc_op *op, int channels,
                        uint64_t helper) {
    if (channels == 4 && op->kind == TOC_OP_MATRIX) emit_matrix(c, op);
    else if (channels == 4 && op->kind == TOC_OP_RANGE) emit_range(c, op);
    else if (channels == 4 && op->kind == TOC_OP_EXPONENT && !op->u.exponent.mirror)
        emit_exponent(c, op); /* clamp style only; the others call the kernel */
    else if (can_inline_lut1d(op)) {
        unsigned ch;
        for (ch = 0; ch < 3; ++ch) emit_lut1d_channel(c, op, ch);
    }
    else if (op->kind != TOC_OP_NOOP) emit_helper_call(c, op, channels, helper);
}

void toc_jit_emit(const toc_op_list *ops, int channels, int host_avx,
                  uint64_t helper, toc_jit_code *c) {
    size_t k, n = toc_sc_op_count(ops);
    const toc_op *list = toc_sc_ops(ops, n);
    int avx_pure;

    /* prologue: save callee-saved, load args, align stack for calls.
     * SysV entry rsp%16==8; push r12,r13 then sub 8 -> rsp%16==0. */
    e1(c, 0x41); e1(c, 0x54);            /* push r12 */
    e1(c, 0x41); e1(c, 0x55);            /* push r13 */
    e1(c, 0x48); e1(c, 0x83); e1(c, 0xEC); e1(c, 0x08); /* sub rsp,8 */
    e1(c, 0x49); e1(c, 0x89); e1(c, 0xFC); /* mov r12, rdi (px = rgba) */
    e1(c, 0x49); e1(c, 0x89); e1(c, 0xF5); /* mov r13, rsi (counter = npix) */

    /* Use the AVX 2-pixel path only for pure matrix/range pipelines (the common
     * colorspace-conversion case): it avoids mixing AVX/SSE inline and keeps the
     * inline-pow SSE path for everything else. */
    avx_pure = (channels == 4 && host_avx);
    for (k = 0; avx_pure && k < n; ++k) {
        toc_op_kind kk = list[k].kind;
        if (kk != TOC_OP_MATRIX && kk != TOC_OP_RANGE && kk != TOC_OP_NOOP)
            avx_pure = 0;
    }

    if (avx_pure) {
        size_t main_pos, jb_at, jmp_at, jz_at;
        main_pos = c->len;
        e1(c, 0x49); e1(c, 0x83); e1(c, 0xFD); e1(c, 0x02); /* cmp r13,2 */
        e1(c, 0x0F); e1(c, 0x82); jb_at = c->len; e4(c, 0);   /* jb -> tail */
        for (k = 0; k < n; ++k) {
            const toc_op *op = &list[k];
            if (op->kind == TOC_OP_MATRIX) emit_matrix_avx2(c, op);
            else if (op->kind == TOC_OP_RANGE) emit_range_avx2(c, op);
        }
        e1(c, 0x49); e1(c, 0x83); e1(c, 0xC4); e1(c, 0x20); /* add r12,32 */
        e1(c, 0x49); e1(c, 0x83); e1(c, 0xED); e1(c, 0x02); /* sub r13,2 */
        e1(c, 0xE9); jmp_at = c->len; e4(c, 0);                /* jmp -> main */
        patch_rel32(c, jmp_at, main_pos);
        patch_rel32(c, jb_at, c->len);                          /* tail: */
        e1(c, 0x4D); e1(c, 0x85); e1(c, 0xED);               /* test r13,r13 */
        e1(c, 0x0F); e1(c, 0x84); jz_at = c->len; e4(c, 0);   /* jz -> done */
        for (k = 0; k < n; ++k) emit_op_sse(c, &list[k], channels, helper);
        patch_rel32(c, jz_at, c->len);                          /* done: */
        vzeroupper(c);
    } else {
        size_t loop_pos, jz_at, jmp_at;
        loop_pos = c->len;
        e1(c, 0x4D); e1(c, 0x85); e1(c, 0xED);               /* test r13,r13 */
        e1(c, 0x0F); e1(c, 0x84); jz_at = c->len; e4(c, 0);   /* jz -> done */
        for (k = 0; k < n; ++k) emit_op_sse(c, &list[k], channels, helper);
        e1(c, 0x49); e1(c, 0x83); e1(c, 0xC4);               /* add r12,imm8 */
        e1(c, (unsigned)(channels * 4));
        e1(c, 0x49); e1(c, 0xFF); e1(c, 0xCD);               /* dec r13 */
        e1(c, 0xE9); jmp_at = c->len; e4(c, 0);                /* jmp -> loop */
        patch_rel32(c, jmp_at, loop_pos);
        patch_rel32(c, jz_at, c->len);                          /* done: */
    }

    e1(c, 0x48); e1(c, 0x83); e1(c, 0xC4); e1(c, 0x08); /* add rsp,8 */
    e1(c, 0x41); e1(c, 0x5D);            /* pop r13 */
    e1(c, 0x41); e1(c, 0x5C);            /* pop r12 */
    e1(c, 0xC3);                          /* ret */
}

#endif /* x86-64 */
