/*
 * tocio - AArch64 (ARM64) JIT code emitter (NEON). Writes A64 machine code for
 * an op chain into a byte buffer; toc_jit.c maps it executable and runs it.
 * Mirrors the x86-64 emitter: the emitted `void fn(float *rgba, size_t npix)`
 * runs a per-pixel loop with `channels` baked in. For channels==4, MATRIX and
 * RANGE are inlined as NEON (bit-exact with the NEON interpreter tier: same
 * dup+fmul+fadd order, no FMA contraction); every other op (and all of
 * channels==3, to avoid a 16-byte vector touching past a 12-byte pixel) is a
 * `blr` to toc_apply_op_pixel(op, px, ch) with the op address baked as a
 * movz/movk imm64.
 *
 * ABI (AAPCS64): args x0=rgba, x1=npix. rgba/counter live in callee-saved
 * x19/x20 so they survive helper calls; x9 is a scratch for the op/helper
 * address. The stack stays 16-byte aligned for the calls.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_jit.h"

#if defined(__aarch64__) || defined(_M_ARM64)

#include "toc_jit_buf.h"

/* emit one little-endian 32-bit A64 instruction word */
static void e32(toc_jit_code *c, uint32_t w) { e4(c, w); }

/* ---- instruction encoders ------------------------------------------------ */
/* mov Xd, Xm  (ORR Xd, XZR, Xm) */
static void emit_mov_reg(toc_jit_code *c, int xd, int xm) {
    e32(c, 0xAA0003E0u | ((unsigned)xm << 16) | (unsigned)xd);
}
static void emit_movz_x(toc_jit_code *c, int xd, unsigned imm16, unsigned hw) {
    e32(c, 0xD2800000u | (hw << 21) | (imm16 << 5) | (unsigned)xd);
}
static void emit_movk_x(toc_jit_code *c, int xd, unsigned imm16, unsigned hw) {
    e32(c, 0xF2800000u | (hw << 21) | (imm16 << 5) | (unsigned)xd);
}
/* load a full 64-bit immediate into Xd via movz + 3x movk */
static void emit_load_imm64(toc_jit_code *c, int xd, uint64_t v) {
    emit_movz_x(c, xd, (unsigned)(v & 0xffffu), 0);
    emit_movk_x(c, xd, (unsigned)((v >> 16) & 0xffffu), 1);
    emit_movk_x(c, xd, (unsigned)((v >> 32) & 0xffffu), 2);
    emit_movk_x(c, xd, (unsigned)((v >> 48) & 0xffffu), 3);
}
/* mov Wd, #imm16 (movz, 32-bit) */
static void emit_movz_w(toc_jit_code *c, int wd, unsigned imm16) {
    e32(c, 0x52800000u | (imm16 << 5) | (unsigned)wd);
}
/* LDUR/STUR Qt, [Xn, #simm9]  (unscaled byte offset; any field offset fits) */
static void emit_ldur_q(toc_jit_code *c, int qt, int xn, int off) {
    e32(c, 0x3CC00000u | (((unsigned)off & 0x1ffu) << 12) | ((unsigned)xn << 5) |
               (unsigned)qt);
}
static void emit_stur_q(toc_jit_code *c, int qt, int xn, int off) {
    e32(c, 0x3C800000u | (((unsigned)off & 0x1ffu) << 12) | ((unsigned)xn << 5) |
               (unsigned)qt);
}
/* DUP Vd.4S, Vn.S[idx] */
static void emit_dup_s(toc_jit_code *c, int vd, int vn, int idx) {
    unsigned imm5 = ((unsigned)idx << 3) | 4u;
    e32(c, 0x4E000400u | (imm5 << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
/* three-same FP ops on .4S */
static void emit_fmul(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x6E20DC00u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fadd(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x4E20D400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fmax(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x4E20F400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fmin(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x4EA0F400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_add_imm(toc_jit_code *c, int xd, int xn, unsigned imm12) {
    e32(c, 0x91000000u | ((imm12 & 0xfffu) << 10) | ((unsigned)xn << 5) | (unsigned)xd);
}
static void emit_sub_imm(toc_jit_code *c, int xd, int xn, unsigned imm12) {
    e32(c, 0xD1000000u | ((imm12 & 0xfffu) << 10) | ((unsigned)xn << 5) | (unsigned)xd);
}
static void emit_blr(toc_jit_code *c, int xn) { e32(c, 0xD63F0000u | ((unsigned)xn << 5)); }

/* ---- additional NEON encoders for the inline-pow (log2/exp2) path --------- */
static void emit_fsub(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x4EA0D400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fdiv(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x6E20FC00u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_add_i32(toc_jit_code *c, int vd, int vn, int vm) { /* ADD Vd.4S */
    e32(c, 0x4EA08400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_sub_i32(toc_jit_code *c, int vd, int vn, int vm) { /* SUB Vd.4S */
    e32(c, 0x6EA08400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_and16(toc_jit_code *c, int vd, int vn, int vm) { /* AND Vd.16B */
    e32(c, 0x4E201C00u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_orr16(toc_jit_code *c, int vd, int vn, int vm) { /* ORR Vd.16B */
    e32(c, 0x4EA01C00u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_mov_v(toc_jit_code *c, int vd, int vn) { emit_orr16(c, vd, vn, vn); }
static void emit_ushr_i32(toc_jit_code *c, int vd, int vn, int sh) { /* USHR Vd.4S,#sh */
    e32(c, 0x6F000400u | (((unsigned)(64 - sh)) << 16) | ((unsigned)vn << 5) |
               (unsigned)vd);
}
static void emit_shl_i32(toc_jit_code *c, int vd, int vn, int sh) { /* SHL Vd.4S,#sh */
    e32(c, 0x4F005400u | (((unsigned)(32 + sh)) << 16) | ((unsigned)vn << 5) |
               (unsigned)vd);
}
static void emit_scvtf(toc_jit_code *c, int vd, int vn) { /* SCVTF Vd.4S (int->float) */
    e32(c, 0x4E21D800u | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fcvtns(toc_jit_code *c, int vd, int vn) { /* FCVTNS Vd.4S (round nearest) */
    e32(c, 0x4E21A800u | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_movk_w(toc_jit_code *c, int wd, unsigned imm16, unsigned hw) {
    e32(c, 0x72800000u | (hw << 21) | (imm16 << 5) | (unsigned)wd);
}
static void emit_dup_w(toc_jit_code *c, int vd, int wn) { /* DUP Vd.4S, Wn */
    e32(c, 0x4E040C00u | ((unsigned)wn << 5) | (unsigned)vd);
}
static void emit_ins_lane3(toc_jit_code *c, int vd, int vn) { /* INS Vd.S[3], Vn.S[3] */
    e32(c, 0x6E1C6400u | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fcmgt(toc_jit_code *c, int vd, int vn, int vm) { /* Vd.4S = Vn > Vm */
    e32(c, 0x6EA0E400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_fcmge0(toc_jit_code *c, int vd, int vn) { /* Vd.4S = Vn >= 0.0 */
    e32(c, 0x6EA0C800u | ((unsigned)vn << 5) | (unsigned)vd);
}
/* BSL Vd.16B, Vn.16B, Vm.16B: Vd = (Vn & Vd) | (Vm & ~Vd) -- Vd is the mask in
 * and the result out, so result = mask ? Vn : Vm. */
static void emit_bsl(toc_jit_code *c, int vd, int vn, int vm) {
    e32(c, 0x6E601C00u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_faddp_v(toc_jit_code *c, int vd, int vn, int vm) { /* FADDP Vd.4S */
    e32(c, 0x6E20D400u | ((unsigned)vm << 16) | ((unsigned)vn << 5) | (unsigned)vd);
}
static void emit_faddp_s(toc_jit_code *c, int sd, int vn) { /* FADDP Sd, Vn.2S */
    e32(c, 0x7E30D800u | ((unsigned)vn << 5) | (unsigned)sd);
}
static void emit_ins_s_w(toc_jit_code *c, int vd, int idx, int wn) { /* INS Vd.S[idx], Wn */
    e32(c, 0x4E001C00u | ((((unsigned)idx << 3) | 4u) << 16) | ((unsigned)wn << 5) |
               (unsigned)vd);
}
static void emit_set_lane_f(toc_jit_code *c, int vd, int idx, float v) {
    uint32_t u = toc_f32_bits(v);
    emit_movz_w(c, 10, u & 0xffffu);
    emit_movk_w(c, 10, (u >> 16) & 0xffffu, 1);
    emit_ins_s_w(c, vd, idx, 10);
}
/* broadcast a 32-bit constant to all lanes of Vd via the scratch w10 (so x9,
 * holding the op address, is preserved across the polynomial unlike the x86
 * path which reloads it after clobbering eax). */
static void emit_bcast_bits(toc_jit_code *c, int vd, uint32_t bits) {
    emit_movz_w(c, 10, bits & 0xffffu);
    emit_movk_w(c, 10, (bits >> 16) & 0xffffu, 1);
    emit_dup_w(c, vd, 10);
}
static void emit_bcast_f(toc_jit_code *c, int vd, float v) {
    emit_bcast_bits(c, vd, toc_f32_bits(v));
}

/* The inline-pow polynomial constants are hoisted into v8..v28 ONCE before the
 * per-pixel loop (emit_pow_consts) and referenced from there, so the hot loop
 * does no movz/movk/dup per pixel. v8..v15 are AAPCS64 callee-saved (low 64b),
 * so the compile path that uses pow saves/restores d8..d15. Working scratch for
 * the kernels stays in v0..v5; matrix/range only touch v0..v6, so the constants
 * survive across other ops in the same loop body. */
enum {
    K_ZERO = 8, K_FLTMIN, K_0xFF, K_127I, K_MANT, K_EXP1, K_1F, K_1_9, K_1_7,
    K_1_5, K_1_3, K_2F, K_LOG2E, K_127F, K_N126F, K_LN2, K_1_720, K_1_120,
    K_1_24, K_1_6, K_HALF /* = v28 */
};
static void emit_pow_consts(toc_jit_code *c) {
    emit_bcast_f(c, K_ZERO, 0.0f);
    emit_bcast_f(c, K_FLTMIN, 1.17549435e-38f);
    emit_bcast_bits(c, K_0xFF, 0xffu);
    emit_bcast_bits(c, K_127I, 127u);
    emit_bcast_bits(c, K_MANT, 0x7fffffu);
    emit_bcast_bits(c, K_EXP1, 0x3f800000u);
    emit_bcast_f(c, K_1F, 1.0f);
    emit_bcast_f(c, K_1_9, 1.0f / 9.0f);
    emit_bcast_f(c, K_1_7, 1.0f / 7.0f);
    emit_bcast_f(c, K_1_5, 1.0f / 5.0f);
    emit_bcast_f(c, K_1_3, 1.0f / 3.0f);
    emit_bcast_f(c, K_2F, 2.0f);
    emit_bcast_f(c, K_LOG2E, 1.4426950408889634f);
    emit_bcast_f(c, K_127F, 127.0f);
    emit_bcast_f(c, K_N126F, -126.0f);
    emit_bcast_f(c, K_LN2, 0.6931471805599453f);
    emit_bcast_f(c, K_1_720, 1.0f / 720.0f);
    emit_bcast_f(c, K_1_120, 1.0f / 120.0f);
    emit_bcast_f(c, K_1_24, 1.0f / 24.0f);
    emit_bcast_f(c, K_1_6, 1.0f / 6.0f);
    emit_bcast_f(c, K_HALF, 0.5f);
}

/* 4-wide log2 in place on v1; scratch v2,v3,v4. Mirrors the scalar toc_log2f
 * (atanh series); uses the hoisted constants, so JIT output matches the
 * interpreter to the test's 1e-6 with no per-pixel constant setup. */
static void emit_log2_neon(toc_jit_code *c) {
    emit_mov_v(c, 2, 1);                                 /* v2 = bits copy */
    emit_ushr_i32(c, 2, 2, 23);
    emit_and16(c, 2, 2, K_0xFF);
    emit_sub_i32(c, 2, 2, K_127I);
    emit_scvtf(c, 2, 2);                                 /* v2 = e_f */
    emit_and16(c, 1, 1, K_MANT);
    emit_orr16(c, 1, 1, K_EXP1);                         /* v1 = m in [1,2) */
    emit_mov_v(c, 3, 1); emit_fsub(c, 3, 3, K_1F);       /* m-1 */
    emit_fadd(c, 1, 1, K_1F);                            /* m+1 */
    emit_fdiv(c, 3, 3, 1);                               /* v3 = t */
    emit_mov_v(c, 4, 3); emit_fmul(c, 4, 4, 4);          /* v4 = t2 */
    emit_mov_v(c, 1, K_1_9);
    emit_fmul(c, 1, 1, 4); emit_fadd(c, 1, 1, K_1_7);
    emit_fmul(c, 1, 1, 4); emit_fadd(c, 1, 1, K_1_5);
    emit_fmul(c, 1, 1, 4); emit_fadd(c, 1, 1, K_1_3);
    emit_fmul(c, 1, 1, 4); emit_fadd(c, 1, 1, K_1F);
    emit_fmul(c, 3, 3, K_2F);                            /* 2t */
    emit_fmul(c, 1, 1, 3);                               /* ln = poly*2t */
    emit_fmul(c, 1, 1, K_LOG2E);
    emit_fadd(c, 1, 1, 2);                               /* v1 = log2 */
}

/* 4-wide exp2 in place on v1; scratch v2,v3,v4,v5. Hoisted constants. */
static void emit_exp2_neon(toc_jit_code *c) {
    emit_fmin(c, 1, 1, K_127F);
    emit_fmax(c, 1, 1, K_N126F);
    emit_fcvtns(c, 2, 1);                                /* v2 = k_int (nearest) */
    emit_scvtf(c, 3, 2);                                 /* v3 = k_f */
    emit_mov_v(c, 4, 1); emit_fsub(c, 4, 4, 3);          /* v4 = f */
    emit_fmul(c, 4, 4, K_LN2);                           /* g = f*ln2 */
    emit_mov_v(c, 5, K_1_720);
    emit_fmul(c, 5, 5, 4); emit_fadd(c, 5, 5, K_1_120);
    emit_fmul(c, 5, 5, 4); emit_fadd(c, 5, 5, K_1_24);
    emit_fmul(c, 5, 5, 4); emit_fadd(c, 5, 5, K_1_6);
    emit_fmul(c, 5, 5, 4); emit_fadd(c, 5, 5, K_HALF);
    emit_fmul(c, 5, 5, 4); emit_fadd(c, 5, 5, K_1F);
    emit_fmul(c, 5, 5, 4); emit_fadd(c, 5, 5, K_1F);     /* p */
    emit_add_i32(c, 2, 2, K_127I); emit_shl_i32(c, 2, 2, 23); /* 2^k bits */
    emit_fmul(c, 5, 5, 2);                               /* p * 2^k */
    emit_mov_v(c, 1, 5);                                 /* v1 = exp2 */
}

/* EXPONENT (ch==4): v = pow(max(0,v), e[4]) per lane, inline. x9 := &op; only
 * the per-op exponent vector is loaded from memory per pixel (the polynomial
 * constants are hoisted). */
static void emit_exponent_arm(toc_jit_code *c, const toc_op *op) {
    int E = (int)offsetof(toc_op, u.exponent.e);
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldur_q(c, 0, 19, 0);
    emit_fmax(c, 0, 0, K_ZERO);                          /* max(v,0) */
    emit_fmax(c, 0, 0, K_FLTMIN);                        /* >= FLT_MIN for log2 */
    emit_mov_v(c, 1, 0);
    emit_log2_neon(c);
    emit_ldur_q(c, 2, 9, E); emit_fmul(c, 1, 1, 2);     /* y = e*log2(v) */
    emit_exp2_neon(c);
    emit_mov_v(c, 0, 1);
    emit_stur_q(c, 0, 19, 0);
}

/* LOG (ch==4): log-affine transform on RGB (alpha preserved), inline. Reuses the
 * hoisted log2/exp2. The per-op log2(base) is materialized into v6 per pixel
 * (cheap on this ~40-instr op). The forward clamp a>0?a:FLT_MIN is approximated
 * as fmax(a,FLT_MIN) -- bit-identical for normal inputs, within the test's 1e-6
 * for the rest. v0 keeps the original pixel for the alpha lane restore. */
static void emit_log_arm(toc_jit_code *c, const toc_op *op) {
    int LS = (int)offsetof(toc_op, u.log.lin_slope);
    int LO = (int)offsetof(toc_op, u.log.lin_offset);
    int GS = (int)offsetof(toc_op, u.log.log_slope);
    int GO = (int)offsetof(toc_op, u.log.log_offset);
    float lb = toc_log2f(op->u.log.base);
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldur_q(c, 0, 19, 0);
    if (!op->u.log.inverse) {
        emit_ldur_q(c, 2, 9, LS); emit_fmul(c, 1, 0, 2);  /* a = x*lin_slope */
        emit_ldur_q(c, 2, 9, LO); emit_fadd(c, 1, 1, 2);  /* + lin_offset */
        emit_fmax(c, 1, 1, K_FLTMIN);                     /* ~ a>0?a:FLT_MIN */
        emit_log2_neon(c);                                /* v1 = log2(a) */
        emit_bcast_f(c, 6, lb); emit_fdiv(c, 1, 1, 6);    /* / log2(base) */
        emit_ldur_q(c, 2, 9, GS); emit_fmul(c, 1, 1, 2);  /* * log_slope */
        emit_ldur_q(c, 2, 9, GO); emit_fadd(c, 1, 1, 2);  /* + log_offset */
    } else {
        emit_ldur_q(c, 2, 9, GO); emit_fsub(c, 1, 0, 2);  /* x - log_offset */
        emit_ldur_q(c, 2, 9, GS); emit_fdiv(c, 1, 1, 2);  /* / log_slope = e */
        emit_bcast_f(c, 6, lb); emit_fmul(c, 1, 1, 6);    /* e * log2(base) */
        emit_exp2_neon(c);                                /* p = base^e */
        emit_ldur_q(c, 2, 9, LO); emit_fsub(c, 1, 1, 2);  /* p - lin_offset */
        emit_ldur_q(c, 2, 9, LS); emit_fdiv(c, 1, 1, 2);  /* / lin_slope */
    }
    emit_ins_lane3(c, 1, 0);                              /* restore alpha */
    emit_stur_q(c, 1, 19, 0);
}

/* EXP_LINEAR (MonCurve, ch==4): power above the breakpoint, linear below, on
 * RGB (alpha preserved). The per-lane branch is a compare (fcmgt) + bit-select
 * (bsl); both branches are computed and then selected. v0 keeps the pixel. */
static void emit_explin_arm(toc_jit_code *c, const toc_op *op) {
    int SC = (int)offsetof(toc_op, u.exp_linear.scale);
    int OF = (int)offsetof(toc_op, u.exp_linear.offset);
    int GM = (int)offsetof(toc_op, u.exp_linear.gamma);
    int BK = (int)offsetof(toc_op, u.exp_linear.breakpoint);
    int SL = (int)offsetof(toc_op, u.exp_linear.slope);
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldur_q(c, 0, 19, 0);
    if (!op->u.exp_linear.inverse) {
        emit_ldur_q(c, 2, 9, SC); emit_fmul(c, 1, 0, 2);  /* base = x*scale */
        emit_ldur_q(c, 2, 9, OF); emit_fadd(c, 1, 1, 2);  /* + offset */
        emit_fmax(c, 1, 1, K_FLTMIN);
        emit_log2_neon(c);
        emit_ldur_q(c, 5, 9, GM); emit_fmul(c, 1, 1, 5);  /* gamma*log2 */
        emit_exp2_neon(c);                                /* v1 = pow */
        emit_ldur_q(c, 2, 9, SL); emit_fmul(c, 5, 0, 2);  /* lin = x*slope */
        emit_ldur_q(c, 2, 9, BK); emit_fcmgt(c, 6, 0, 2); /* mask = x>brk */
        emit_bsl(c, 6, 1, 5);                             /* mask ? pow : lin */
    } else {
        emit_mov_v(c, 1, 0); emit_fmax(c, 1, 1, K_FLTMIN);
        emit_log2_neon(c);
        emit_ldur_q(c, 5, 9, GM);
        emit_fdiv(c, 6, K_1F, 5);                         /* 1/gamma */
        emit_fmul(c, 1, 1, 6);
        emit_exp2_neon(c);                                /* v1 = pow(x,1/g) */
        emit_ldur_q(c, 2, 9, OF); emit_fsub(c, 1, 1, 2);  /* pow - offset */
        emit_ldur_q(c, 2, 9, SC); emit_fdiv(c, 1, 1, 2);  /* / scale */
        emit_ldur_q(c, 2, 9, SL); emit_fdiv(c, 5, 0, 2);  /* lin = x/slope */
        emit_ldur_q(c, 2, 9, BK); emit_ldur_q(c, 3, 9, SL);
        emit_fmul(c, 6, 2, 3);                            /* ybrk = brk*slope */
        emit_fcmgt(c, 6, 0, 6);                           /* mask = x>ybrk */
        emit_bsl(c, 6, 1, 5);                             /* mask ? hi : lin */
    }
    emit_ins_lane3(c, 6, 0);
    emit_stur_q(c, 6, 19, 0);
}

/* CDL (ASC, ch==4): (in*slope+offset)^power then saturation around luma, RGB
 * only. pow uses a per-lane x>=0 select; the luma dot product is built with a
 * materialized weight vector (lr,lg,lb,0) and ADDV. v7 keeps the pre-pow x; v0
 * the pixel. */
static void emit_cdl_arm(toc_jit_code *c, const toc_op *op) {
    int SL = (int)offsetof(toc_op, u.cdl.slope);
    int OF = (int)offsetof(toc_op, u.cdl.offset);
    int PW = (int)offsetof(toc_op, u.cdl.power);
    int clamp = op->u.cdl.clamp;
    float lr = op->u.cdl.luma[0], lg = op->u.cdl.luma[1], lb = op->u.cdl.luma[2];
    float sat = op->u.cdl.saturation;
    if (lr == 0.0f && lg == 0.0f && lb == 0.0f) {
        lr = 0.2126f; lg = 0.7152f; lb = 0.0722f;
    }
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldur_q(c, 0, 19, 0);
    emit_ldur_q(c, 2, 9, SL); emit_fmul(c, 1, 0, 2);      /* x = pixel*slope */
    emit_ldur_q(c, 2, 9, OF); emit_fadd(c, 1, 1, 2);      /* + offset */
    if (clamp) { emit_fmax(c, 1, 1, K_ZERO); emit_fmin(c, 1, 1, K_1F); }
    emit_mov_v(c, 7, 1);                                  /* save x */
    emit_fmax(c, 1, 1, K_FLTMIN);
    emit_log2_neon(c);
    emit_ldur_q(c, 6, 9, PW); emit_fmul(c, 1, 1, 6);      /* power*log2 */
    emit_exp2_neon(c);                                    /* v1 = pow(x,power) */
    emit_fcmge0(c, 6, 7);                                 /* mask = x>=0 */
    emit_bsl(c, 6, 1, 7);                                 /* vv = x>=0 ? pow : x */
    /* luma = lr*vv0 + lg*vv1 + lb*vv2  (weight vector in v2) */
    emit_bcast_f(c, 2, lr);
    emit_set_lane_f(c, 2, 1, lg);
    emit_set_lane_f(c, 2, 2, lb);
    emit_set_lane_f(c, 2, 3, 0.0f);
    emit_fmul(c, 3, 6, 2);                                /* prod = vv*weights */
    emit_faddp_v(c, 3, 3, 3); emit_faddp_s(c, 3, 3);      /* luma = sum lanes */
    emit_dup_s(c, 4, 3, 0);                               /* broadcast luma */
    emit_bcast_f(c, 2, sat);
    emit_fsub(c, 5, 6, 4); emit_fmul(c, 5, 5, 2); emit_fadd(c, 5, 4, 5);
    if (clamp) { emit_fmax(c, 5, 5, K_ZERO); emit_fmin(c, 5, 5, K_1F); }
    emit_ins_lane3(c, 5, 0);
    emit_stur_q(c, 5, 19, 0);
}

/* MATRIX (ch==4): v = (c0*r + c1*g) + c2*b + c3*a + off, in NEON, matching the
 * NEON interpreter's association exactly. x9 := &op. */
static void emit_matrix_arm(toc_jit_code *c, const toc_op *op) {
    int M = (int)offsetof(toc_op, u.matrix.m);
    int O = (int)offsetof(toc_op, u.matrix.off);
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldur_q(c, 0, 19, 0);                /* v0 = pixel [r,g,b,a] */
    emit_dup_s(c, 1, 0, 0); emit_dup_s(c, 2, 0, 1);
    emit_dup_s(c, 3, 0, 2); emit_dup_s(c, 4, 0, 3);
    emit_ldur_q(c, 5, 9, M + 0);  emit_fmul(c, 5, 5, 1);
    emit_ldur_q(c, 6, 9, M + 16); emit_fmul(c, 6, 6, 2); emit_fadd(c, 5, 5, 6);
    emit_ldur_q(c, 6, 9, M + 32); emit_fmul(c, 6, 6, 3); emit_fadd(c, 5, 5, 6);
    emit_ldur_q(c, 6, 9, M + 48); emit_fmul(c, 6, 6, 4); emit_fadd(c, 5, 5, 6);
    emit_ldur_q(c, 6, 9, O);      emit_fadd(c, 5, 5, 6);
    emit_stur_q(c, 5, 19, 0);
}

/* RANGE (ch==4): v = clamp(in*scale + offset, min, max) per channel. */
static void emit_range_arm(toc_jit_code *c, const toc_op *op) {
    int S = (int)offsetof(toc_op, u.range.scale);
    int OF = (int)offsetof(toc_op, u.range.offset);
    int MN = (int)offsetof(toc_op, u.range.min);
    int MX = (int)offsetof(toc_op, u.range.max);
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldur_q(c, 0, 19, 0);
    emit_ldur_q(c, 1, 9, S);  emit_fmul(c, 0, 0, 1);
    emit_ldur_q(c, 1, 9, OF); emit_fadd(c, 0, 0, 1);
    if (op->u.range.clamp_lo) { emit_ldur_q(c, 1, 9, MN); emit_fmax(c, 0, 0, 1); }
    if (op->u.range.clamp_hi) { emit_ldur_q(c, 1, 9, MX); emit_fmin(c, 0, 0, 1); }
    emit_stur_q(c, 0, 19, 0);
}

/* call toc_apply_op_pixel(op, px=x19, ch); helper = its address */

/* ---- inline LUT1D (scalar A64/NEON, bit-exact with interpreter) ---------- */
static void emit_ldr_s(toc_jit_code *c, int rt, int xn, unsigned off_bytes) {
    e32(c, 0xBD400000u | ((off_bytes / 4u) << 10) | ((unsigned)xn << 5) | (unsigned)rt);
}
static void emit_str_s(toc_jit_code *c, int rt, int xn, unsigned off_bytes) {
    e32(c, 0xBD000000u | ((off_bytes / 4u) << 10) | ((unsigned)xn << 5) | (unsigned)rt);
}
static void emit_ldr_s_reg(toc_jit_code *c, int rt, int xn, int xm) {
    e32(c, 0xBC607800u | ((unsigned)xm << 16) | ((unsigned)xn << 5) | (unsigned)rt);
}
static void fp3_s(toc_jit_code *c, unsigned op, int sd, int sn, int sm) {
    e32(c, op | ((unsigned)sm << 16) | ((unsigned)sn << 5) | (unsigned)sd);
}
#define fsub_s(c,d,n,m) fp3_s(c, 0x1E203800u, d, n, m)
#define fadd_s(c,d,n,m) fp3_s(c, 0x1E202800u, d, n, m)
#define fmul_s(c,d,n,m) fp3_s(c, 0x1E200800u, d, n, m)
#define fdiv_s(c,d,n,m) fp3_s(c, 0x1E201800u, d, n, m)
/* fmaxnm/fminnm match the interpreter's `!(u>0) -> 0` / `u>1 -> 1` clamp
 * (quiet NaN collapses to 0, like x86 maxss with 0.0 as src2). */
#define fmax_s(c,d,n,m) fp3_s(c, 0x1E206800u, d, n, m)
#define fmin_s(c,d,n,m) fp3_s(c, 0x1E207800u, d, n, m)
/* s<sd> = bits of a 32-bit float constant in w10 */
static void emit_fconst_s(toc_jit_code *c, int sd, uint32_t bits) {
    emit_load_imm64(c, 10, (uint64_t)bits); /* loads low 32 bits via movz/movk */
    e32(c, 0x1E270000u | (10u << 5) | (unsigned)sd); /* fmov s<sd>, w10 */
}
/* B.<cond> rel19 (patched to a word offset in the code buffer) */
static size_t emit_bcond_arm(toc_jit_code *c, unsigned cond) {
    size_t site = c->len;
    e32(c, 0x54000000u | cond);
    return site;
}
static void patch_bcond_arm(toc_jit_code *c, size_t site, size_t target) {
    if (c->oom || !c->buf) return;
    int64_t delta = ((int64_t)target - (int64_t)site) / 4;
    uint32_t w = 0x54000000u |
      (((uint32_t)(delta & 0x7ffff) << 5)) | (c->buf[site] & 0x1fu);
    c->buf[site + 0] = (uint8_t)(w >> 0); c->buf[site + 1] = (uint8_t)(w >> 8);
    c->buf[site + 2] = (uint8_t)(w >> 16); c->buf[site + 3] = (uint8_t)(w >> 24);
}
static size_t emit_b_arm(toc_jit_code *c) {
    size_t site = c->len;
    e32(c, 0x14000000u);
    return site;
}
static void patch_b_arm(toc_jit_code *c, size_t site, size_t target) {
    if (c->oom || !c->buf) return;
    int64_t delta = ((int64_t)target - (int64_t)site) / 4;
    uint32_t w = 0x14000000u | (uint32_t)(delta & 0x3ffffff);
    for (int i = 0; i < 4; ++i) c->buf[site + i] = (uint8_t)(w >> (8 * i));
}

/* One channel of `TOC_OP_LUT1D`: x19=px, x9=op/data, x10=index, s0..s3. */
static void emit_lut1d_channel_arm(toc_jit_code *c, const toc_op *op, unsigned ch) {
    const toc_lut1d *L = &op->lut1d;
    int N = L->length, stride = L->channels == 1 ? 1 : 3;
    float den = L->domain_max - L->domain_min;
    uint32_t D = (uint32_t)offsetof(toc_op, lut1d.data);
    uint32_t dmin = (uint32_t)offsetof(toc_op, lut1d.domain_min);
    size_t jl_site = 0, skip_i = 0, jb_site = 0, jmp_site = 0, jmp2_site = 0;

    emit_ldr_s(c, 0, 19, ch * 4);            /* s0 = px[ch] */
    emit_load_imm64(c, 9, jit_addr(op));
    emit_ldr_s(c, 1, 9, dmin);               /* s1 = domain_min */
    fsub_s(c, 0, 0, 1);
    emit_fconst_s(c, 2, toc_f32_bits(den));
    fdiv_s(c, 0, 0, 2);                      /* s0 = u */
    emit_fconst_s(c, 1, 0u); fmax_s(c, 0, 0, 1);
    emit_fconst_s(c, 1, 0x3f800000u); fmin_s(c, 0, 0, 1);
    emit_fconst_s(c, 1, toc_f32_bits((float)(N - 1)));
    fmul_s(c, 0, 0, 1);                      /* s0 = g */
    e32(c, 0x1E380000u | (0u << 5) | 10u);  /* fcvtzs w10, s0 */
    e32(c, 0x71000000u | (((uint32_t)(N - 1) & 0xfffu) << 10) |
        (10u << 5) | 31u);                   /* cmp w10, #N-1 */
    jl_site = emit_bcond_arm(c, 0xB);        /* b.lt skip_i */
    emit_load_imm64(c, 10, (uint64_t)(uint32_t)(N - 2));
    skip_i = c->len;
    patch_bcond_arm(c, jl_site, skip_i);
    e32(c, 0x1E220000u | (10u << 5) | 1u);  /* scvtf s1, w10 */
    fsub_s(c, 0, 0, 1);                      /* s0 = f */
    emit_load_imm64(c, 9, jit_addr(op) + D);
    e32(c, 0xF9400129u);                  /* ldr x9, [x9]  (lut1d.data pointer) */
    if (stride == 3) e32(c, 0x0B0A054Au); /* add w10, w10, w10, lsl #1 */
    else if (stride == 2) e32(c, 0x53017F4Au); /* lsl w10, w10, #1 */
    if (stride == 3 && ch)
        e32(c, 0x11000000u | (((uint32_t)ch) << 10) | (10u << 5) | 10u); /* add w10,w10,#ch */
    emit_ldr_s_reg(c, 2, 9, 10);             /* s2 = a */
    e32(c, 0x11000000u | (((uint32_t)stride) << 10) | (10u << 5) | 10u); /* add w10,w10,#stride */
    emit_ldr_s_reg(c, 3, 9, 10);             /* s3 = b */
    if (L->interp == TOC_INTERP_NEAREST) {
        emit_fconst_s(c, 1, 0x3f000000u);    /* 0.5 */
        e32(c, 0x1E202010u | (1u << 16) | (0u << 5)); /* fcmpe s0, s1 */
        jb_site = emit_bcond_arm(c, 0x4);    /* b.mi -> pick a (f < 0.5) */
        jmp_site = emit_b_arm(c);            /* b -> store (keep b, skip linear) */
        e32(c, 0x1E204043u);                 /* fmov s3, s2 (a) */
        patch_bcond_arm(c, jb_site, c->len - 4); /* b.mi -> fmov (pick a) */
        jmp2_site = emit_b_arm(c);           /* b -> store (picked a) */
    }
    fsub_s(c, 3, 3, 2); fmul_s(c, 3, 3, 0); fadd_s(c, 3, 3, 2);
    if (L->interp == TOC_INTERP_NEAREST) {
        size_t store = c->len;
        patch_b_arm(c, jmp_site, store);
        patch_b_arm(c, jmp2_site, store);
    }
    emit_str_s(c, 3, 19, ch * 4);
}

static int can_inline_lut1d_arm(const toc_op *op) {
    if (op->kind != TOC_OP_LUT1D || op->lut1d.hue_adjust) return 0;
    if (op->lut1d.length < 2 || op->lut1d.length > 4096 ||
        (op->lut1d.channels != 1 && op->lut1d.channels != 3)) return 0;
    if (op->lut1d.interp != TOC_INTERP_LINEAR && op->lut1d.interp != TOC_INTERP_NEAREST) return 0;
    return 1;
}

static void emit_helper_call_arm(toc_jit_code *c, const toc_op *op, int ch,
                                 uint64_t helper) {
    emit_load_imm64(c, 0, jit_addr(op));  /* x0 = op */
    emit_mov_reg(c, 1, 19);               /* x1 = px */
    emit_movz_w(c, 2, (unsigned)ch);      /* w2 = ch */
    emit_load_imm64(c, 9, helper);
    emit_blr(c, 9);
}

/* Ops compiled to an inline pow. Exponents and MonCurves that treat negative
 * values specially call the kernel instead. */
static int jit_inline_pow(const toc_op *op, int channels) {
    if (channels != 4) return 0;
    switch (op->kind) {
        case TOC_OP_EXPONENT: return !op->u.exponent.mirror;
        case TOC_OP_EXP_LINEAR: return !op->u.exp_linear.mirror;
        case TOC_OP_CDL: return !op->u.cdl.inverse;
        case TOC_OP_LOG: return 1;
        default: return 0;
    }
}

static void emit_op_arm(toc_jit_code *c, const toc_op *op, int channels,
                        uint64_t helper, int has_pow) {
    int pow_op = jit_inline_pow(op, channels);
    if (channels == 4 && op->kind == TOC_OP_MATRIX) emit_matrix_arm(c, op);
    else if (channels == 4 && op->kind == TOC_OP_RANGE) emit_range_arm(c, op);
    else if (pow_op && op->kind == TOC_OP_EXPONENT) emit_exponent_arm(c, op);
    else if (pow_op && op->kind == TOC_OP_LOG) emit_log_arm(c, op);
    else if (pow_op && op->kind == TOC_OP_EXP_LINEAR) emit_explin_arm(c, op);
    else if (pow_op && op->kind == TOC_OP_CDL) emit_cdl_arm(c, op);
    else if (can_inline_lut1d_arm(op)) {
        unsigned ch;
        for (ch = 0; ch < 3; ++ch) emit_lut1d_channel_arm(c, op, ch);
    }
    else if (op->kind != TOC_OP_NOOP) {
        emit_helper_call_arm(c, op, channels, helper);
        /* the callee may clobber v16..v28 and the top half of v8..v15 */
        if (has_pow) emit_pow_consts(c);
    }
}

void toc_jit_emit(const toc_op_list *ops, int channels, int host_avx,
                  uint64_t helper, toc_jit_code *c) {
    size_t k, n = toc_sc_op_count(ops);
    const toc_op *list = toc_sc_ops(ops, n);
    size_t loop_pos, cbz_at;
    int has_pow = 0;
    (void)host_avx;

    /* A pipeline with an inline-pow (exponent) op hoists its polynomial
     * constants into v8..v28 before the loop; v8..v15 are callee-saved (d8..d15)
     * so that path uses a larger frame and saves/restores them. */
    for (k = 0; k < n; ++k) {
        if (jit_inline_pow(&list[k], channels)) has_pow = 1;
    }

    if (has_pow) {
        /* 96B frame: x29/x30, x19/x20, d8..d15 (16-aligned). */
        e32(c, 0xA9BA7BFDu);      /* stp x29, x30, [sp, #-96]! */
        e32(c, 0xA90153F3u);      /* stp x19, x20, [sp, #16] */
        e32(c, 0x6D0227E8u);      /* stp d8,  d9,  [sp, #32] */
        e32(c, 0x6D032FEAu);      /* stp d10, d11, [sp, #48] */
        e32(c, 0x6D0437ECu);      /* stp d12, d13, [sp, #64] */
        e32(c, 0x6D053FEEu);      /* stp d14, d15, [sp, #80] */
        emit_mov_reg(c, 19, 0);
        emit_mov_reg(c, 20, 1);
        emit_pow_consts(c);       /* load v8..v28 once */
    } else {
        /* prologue: fp/lr + callee-saved x19/x20 (32B frame, 16-aligned). */
        e32(c, 0xA9BE7BFDu);      /* stp x29, x30, [sp, #-32]! */
        e32(c, 0xA90153F3u);      /* stp x19, x20, [sp, #16] */
        emit_mov_reg(c, 19, 0);   /* x19 = rgba */
        emit_mov_reg(c, 20, 1);   /* x20 = npix */
    }

    /* per-pixel loop: while (x20) { ops on [x19]; x19+=ch*4; x20--; } */
    loop_pos = c->len;
    cbz_at = c->len;
    e32(c, 0xB4000000u | 20u);    /* cbz x20, done  (imm19 patched below) */
    for (k = 0; k < n; ++k) emit_op_arm(c, &list[k], channels, helper, has_pow);
    emit_add_imm(c, 19, 19, (unsigned)(channels * 4));
    emit_sub_imm(c, 20, 20, 1);
    {
        int32_t off = (int32_t)((int64_t)loop_pos - (int64_t)c->len); /* b -> loop */
        e32(c, 0x14000000u | ((uint32_t)(off >> 2) & 0x03ffffffu));
    }
    {                              /* patch cbz -> done (here); no-op after oom */
        int32_t off = (int32_t)((int64_t)c->len - (int64_t)cbz_at);
        patch_u32(c, cbz_at,
                  0xB4000000u | (((uint32_t)(off >> 2) & 0x7ffffu) << 5) | 20u);
    }

    /* epilogue (matches the prologue frame) */
    if (has_pow) {
        e32(c, 0x6D4227E8u);      /* ldp d8,  d9,  [sp, #32] */
        e32(c, 0x6D432FEAu);      /* ldp d10, d11, [sp, #48] */
        e32(c, 0x6D4437ECu);      /* ldp d12, d13, [sp, #64] */
        e32(c, 0x6D453FEEu);      /* ldp d14, d15, [sp, #80] */
        e32(c, 0xA94153F3u);      /* ldp x19, x20, [sp, #16] */
        e32(c, 0xA8C67BFDu);      /* ldp x29, x30, [sp], #96 */
    } else {
        e32(c, 0xA94153F3u);      /* ldp x19, x20, [sp, #16] */
        e32(c, 0xA8C27BFDu);      /* ldp x29, x30, [sp], #32 */
    }
    e32(c, 0xD65F03C0u);          /* ret */
}

#endif /* AArch64 */
