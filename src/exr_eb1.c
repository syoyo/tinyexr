/*
 * exr_eb1 — portable pure-C11 error-bounded floating-point block codec.
 *
 * Pure C11; no libm; no FMA/fast-math; no UB; deterministic; freestanding;
 * no internal malloc; no globals. See exr_eb1.h for the format.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "exr_eb1.h"

#ifdef EXR_FREESTANDING
#include "freestanding/string.h"
#else
#include <string.h>
#endif

#ifndef EXR_NO_EB1

/* ---------------- portable little-endian byte I/O (no UB) ---------- */

#ifndef EXR_EB1_DECODE_ONLY
static void put_u8(unsigned char **p, unsigned v) { *(*p)++ = (unsigned char)v; }
#endif

#ifndef EXR_EB1_DECODE_ONLY
static void put_u32(unsigned char **p, unsigned v) {
    *(*p)++ = (unsigned char)(v & 0xFFu);
    *(*p)++ = (unsigned char)((v >> 8) & 0xFFu);
    *(*p)++ = (unsigned char)((v >> 16) & 0xFFu);
    *(*p)++ = (unsigned char)((v >> 24) & 0xFFu);
}
#endif

static unsigned rd_u8(const unsigned char **p, const unsigned char *end,
                      int *ok) {
    if (*p >= end) { *ok = 0; return 0; }
    return *(*p)++;
}

static unsigned rd_u32(const unsigned char **p, const unsigned char *end,
                       int *ok) {
    unsigned v;
    if ((size_t)(end - *p) < 4u) { *ok = 0; return 0; }
    v = (unsigned)(*p)[0] | ((unsigned)(*p)[1] << 8) |
        ((unsigned)(*p)[2] << 16) | ((unsigned)(*p)[3] << 24);
    *p += 4;
    return v;
}

/* ---------------- overflow (no UB) -------------------------------- */

static int eb1_mul_ovf(size_t a, size_t b, size_t *out) {
    if (a != 0 && b > ((size_t)-1) / a) return 1;
    *out = a * b;
    return 0;
}

/* ---------------- float <-> bits, finiteness (no libm) ------------ */

static unsigned f32_to_bits(float f) { unsigned u; memcpy(&u, &f, 4); return u; }
static float bits_to_f32(unsigned u) { float f; memcpy(&f, &u, 4); return f; }

/* IEEE-754 binary32: exponent all-ones => Inf/NaN. */
static int f32_is_finite(float f) { return (f32_to_bits(f) & 0x7F800000u) != 0x7F800000u; }

/* ---------------- portable round-to-int32 (no libm) --------------- */

#ifndef EXR_EB1_DECODE_ONLY
static inline int round_i32_safe(double v, int *out) {
    double r;
    long long t;
    if (v != v) { *out = 0; return 0; }            /* NaN */
    if (v >= 2147483647.0) { *out = 2147483647; return 1; }
    if (v <= -2147483648.0) { *out = -2147483647 - 1; return 1; }
    if (v >= 0.0) r = v + 0.5; else r = v - 0.5;   /* half away from zero */
    t = (long long)r;                              /* |r| < 2^31+1 → safe; trunc toward 0 */
    if (t > 2147483647LL) t = 2147483647LL;
    if (t < -2147483647LL - 1LL) t = -2147483647LL - 1LL;
    *out = (int)t;
    return 1;
}
#endif

/* ---------------- zigzag + varint --------------------------------- */

#ifndef EXR_EB1_DECODE_ONLY
static inline unsigned zz(int v) {
    if (v >= 0) return (unsigned)v * 2u;
    return (unsigned)(-(v + 1)) * 2u + 1u;         /* INT_MIN safe */
}
#endif

static int zz_decode(unsigned u, int *out) {
    unsigned half = u >> 1;
    if (half > 2147483647u) return 0;
    *out = (u & 1u) ? (-(int)half - 1) : (int)half;
    return 1;
}

#ifndef EXR_EB1_DECODE_ONLY
static inline unsigned varint_len(unsigned v) { unsigned n = 1; while (v >= 0x80u) { v >>= 7; n++; } return n; }
#endif

#ifndef EXR_EB1_DECODE_ONLY
static inline int put_varint(unsigned char **p, unsigned char *end, unsigned v) {
    while (v >= 0x80u) { if (*p >= end) return 0; *(*p)++ = (unsigned char)(v | 0x80u); v >>= 7; }
    if (*p >= end) return 0;
    *(*p)++ = (unsigned char)v;
    return 1;
}
#endif

static int rd_varint(const unsigned char **p, const unsigned char *end, unsigned *out) {
    unsigned v = 0, shift = 0;
    for (;;) {
        unsigned char b;
        if (*p >= end) return 0;
        b = *(*p)++;
        if (shift > 28u) return 0;
        v |= (unsigned)(b & 0x7Fu) << shift;
        if (!(b & 0x80u)) break;
        shift += 7u;
    }
    *out = v;
    return 1;
}

/* ---------------- stream kinds / header --------------------------- */

#define EB1_MAGIC 0x00423145u /* 'EB1\0' LE */
#define EB1_KIND_QUANT 0u
#define EB1_KIND_RAW 1u        /* store-raw-if-bigger */
#define EB1_KIND_REVERSIBLE 2u

#define EB1_HDR 36u            /* fixed header bytes */

size_t exr_eb1_bound_f32(size_t n) {
    size_t raw, total;
    if (eb1_mul_ovf(n, 4u, &raw)) return (size_t)-1;
    /* quant path worst case: header + n varints(≤5) + n exceptions(8); raw path
       needs header + raw. return safe max. */
    if (eb1_mul_ovf(n, 13u, &total)) return (size_t)-1;
    if (total + EB1_HDR + 8u < total) return (size_t)-1;
    total += EB1_HDR + 8u;
    return total > raw + EB1_HDR ? total : raw + EB1_HDR;
}

size_t exr_eb1_scratch_f32(size_t n) { return n; }

static inline float eb1_fabsf(float x) { return x < 0.0f ? -x : x; }

/* ---------------- reconstructed-data-driven Lorenzo-1 ------------- */

static float predict_lorenzo(const float *rec, size_t nx, size_t x, size_t y,
                             int have_left, int have_up) {
    float l = 0.0f, u = 0.0f, ul = 0.0f, s, v;
    if (have_left) l = rec[y * nx + (x - 1u)];
    if (have_up) u = rec[(y - 1u) * nx + x];
    if (have_left && have_up) ul = rec[(y - 1u) * nx + (x - 1u)];
    s = l + u;            /* no FMA (no multiply) */
    v = s - ul;
    if (!f32_is_finite(v)) {              /* never propagate NaN/Inf */
        if (have_left && f32_is_finite(l)) return l;
        if (have_up && f32_is_finite(u)) return u;
        return 0.0f;
    }
    return v;
}

/* reconstruction in a single deterministic step; NO FMA */
static float reconstruct(float xhat, int q, double delta) {
    float qd = (float)((double)q * delta);   /* cast before float add */
    float s = xhat + qd;                     /* float add; no multiply fused */
    return s;
}

/* ---------------- raw emission ------------------------------------ */

#ifndef EXR_EB1_DECODE_ONLY
static inline exr_eb1_result emit_raw(const float *in, size_t n, unsigned kind,
                               unsigned mode_flag, unsigned char *out,
                               size_t out_cap, size_t *out_len, size_t nx,
                               size_t ny, unsigned eps_bits) {
    size_t raw, need, i;
    unsigned char *p = out;
    if (eb1_mul_ovf(n, 4u, &raw)) return EXR_EB1_ERR_OVERFLOW;
    need = raw + EB1_HDR;
    if (need < raw) return EXR_EB1_ERR_OVERFLOW;
    if (out_cap < need) return EXR_EB1_ERR_CAPACITY;
    put_u32(&p, EB1_MAGIC);
    put_u8(&p, EXR_EB1_VERSION); put_u8(&p, kind); put_u8(&p, mode_flag); put_u8(&p, 0);
    put_u32(&p, (unsigned)nx); put_u32(&p, (unsigned)ny);
    put_u32(&p, eps_bits);
    put_u32(&p, (unsigned)n);      /* total */
    put_u32(&p, 0);                /* n_exceptions */
    put_u32(&p, 0);                /* n_codes */
    put_u32(&p, 0);                /* reserved */
    for (i = 0; i < n; ++i) put_u32(&p, f32_to_bits(in[i]));
    *out_len = (size_t)(p - out);
    return EXR_EB1_OK;
}
#endif

/* ---------------- classify + quantize one sample ------------------ */

/* returns 1 if quantized (q set, rec set to reconstruction), 0 if exception */
#ifndef EXR_EB1_DECODE_ONLY
static inline int classify(float xv, float xhat, double delta, float eps_abs,
                    int *q_out, float *rec_out, double *err_out, int rel) {
    double e, scaled, err, bound, d;
    int q;
    float xrec;
    if (!f32_is_finite(xv)) return 0;            /* NaN/Inf → exception */
    if (!f32_is_finite(xhat)) return 0;          /* can't predict → exception */
    e = (double)xv - (double)xhat;
    if (!(e == e)) return 0;                     /* NaN residual */
    if (rel) {
        double ax = (double)eb1_fabsf(xv), ah = (double)eb1_fabsf(xhat);
        bound = (double)eps_abs * ax;
        if (!(bound >= 0.0)) return 0;
        d = 2.0 * (double)eps_abs * ah;          /* step from |x̂|, known both sides */
        if (!(d > 0.0)) return 0;                /* x̂==0 → exception */
        if (xv == 0.0f) { /* bound=0; need exact -> only succeed if reconstruction==x */ }
    } else {
        bound = (double)eps_abs;
        d = delta;
    }
    scaled = e / d;
    if (!round_i32_safe(scaled, &q)) return 0;
    xrec = reconstruct(xhat, q, d);
    if (!f32_is_finite(xrec)) return 0;          /* reconstruction overflow */
    err = (double)xv - (double)xrec;
    if (err < 0.0) err = -err;
    if (!(err <= bound)) return 0;               /* verify bound (LC-style) */
    if (err_out) *err_out = err;
    *q_out = q;
    *rec_out = xrec;
    return 1;
}
#endif

/* ---------------- compress ---------------------------------------- */


/* Convenience wrapper without maxerr output. */
exr_eb1_result exr_eb1_compress_f32(const float *in, size_t nx, size_t ny,
                                    exr_eb1_mode mode, float eps_abs,
                                    unsigned char *out, size_t out_cap,
                                    size_t *out_len, float *scratch) {
    return exr_eb1_compress_f32_ex(in, nx, ny, mode, eps_abs, out, out_cap,
                                   out_len, scratch, NULL);
}

exr_eb1_result exr_eb1_compress_f32_ex(const float *in, size_t nx, size_t ny,
                                    exr_eb1_mode mode, float eps_abs,
                                    unsigned char *out, size_t out_cap,
                                    size_t *out_len, float *scratch,
                                    float *maxerr_achieved_out) {
#ifdef EXR_EB1_DECODE_ONLY
    (void)in; (void)nx; (void)ny; (void)mode; (void)eps_abs; (void)out; (void)out_cap; (void)scratch; (void)maxerr_achieved_out;
    if (out_len) *out_len = 0;
    return EXR_EB1_ERR_ARG; /* encode-only build disabled; mirror EXR_ZSTD_DECODE_ONLY */
#else
    double maxerr = 0.0;
    size_t n, raw, x, y, i;
    double delta;
    float *rec;
    unsigned char *p, *end;
    int rel = 0;
    size_t n_exceptions = 0, n_codes = 0, codes_len = 0;
    unsigned char *exc_dst;
    size_t exc_off;

    if (out_len) *out_len = 0;
    if (!in || !out || !scratch || !out_len) return EXR_EB1_ERR_ARG;
    if (nx == 0 || ny == 0) return EXR_EB1_ERR_ARG;
    if (nx > 0xFFFFFFFFu || ny > 0xFFFFFFFFu) return EXR_EB1_ERR_OVERFLOW;
    if (eb1_mul_ovf(nx, ny, &n)) return EXR_EB1_ERR_OVERFLOW;
    if (eb1_mul_ovf(n, 4u, &raw)) return EXR_EB1_ERR_OVERFLOW;
    if (n > 0xFFFFFFFFu) return EXR_EB1_ERR_OVERFLOW;
    rec = scratch;

    if (mode == EXR_EB1_REVERSIBLE)
        return emit_raw(in, n, EB1_KIND_REVERSIBLE, EXR_EB1_REVERSIBLE, out,
                        out_cap, out_len, nx, ny, 0u);

    if (mode != EXR_EB1_ABS && mode != EXR_EB1_REL) return EXR_EB1_ERR_ARG;
    if (!f32_is_finite(eps_abs) || eps_abs < 0.0f) return EXR_EB1_ERR_ARG;
    rel = (mode == EXR_EB1_REL);
    delta = 2.0 * (double)eps_abs;
    if (!(delta > 0.0)) {
        if (maxerr_achieved_out) *maxerr_achieved_out = 0.0f;
        return emit_raw(in, n, EB1_KIND_REVERSIBLE, (unsigned)mode, out, out_cap,
                        out_len, nx, ny, f32_to_bits(eps_abs));
    }

    /* require at least raw+hdr so store-raw fallback always fits */
    if (out_cap < raw + EB1_HDR) return EXR_EB1_ERR_CAPACITY;

    /* ---- pass 1: build rec + count + codes length ----
       rec MUST start zeroed: the first row/col predictor reads zeros. */
    for (i = 0; i < n; ++i) rec[i] = 0.0f;
    for (y = 0; y < ny; ++y) {
        for (x = 0; x < nx; ++x) {
            size_t idx = y * nx + x;
            float xv = in[idx];
            float xhat = predict_lorenzo(rec, nx, x, y, (x > 0), (y > 0));
            int q; float xrec; double err;
            if (classify(xv, xhat, delta, eps_abs, &q, &xrec, &err, rel)) {
                rec[idx] = xrec;
                n_codes++;
                codes_len += varint_len(zz(q));
                if (err > maxerr) maxerr = err;
            } else {
                rec[idx] = 0.0f;
                n_exceptions++;
            }
        }
    }

    /* total = EB1_HDR + codes_len + n_exceptions*8 */
    exc_off = EB1_HDR + codes_len;
    {
        size_t need = exc_off + n_exceptions * 8u;
        if (need < exc_off) return EXR_EB1_ERR_OVERFLOW;
        /* store-raw-if-bigger shortcut */
        if (need >= raw + EB1_HDR) {
            if (maxerr_achieved_out) *maxerr_achieved_out = 0.0f;
            return emit_raw(in, n, EB1_KIND_RAW, EXR_EB1_ABS, out, out_cap,
                            out_len, nx, ny, f32_to_bits(eps_abs));
        }
        if (out_cap < need) return EXR_EB1_ERR_CAPACITY;
    }

    /* ---- reset rec; rebuilt identically inline while emitting (pass 2) ---- */
    for (i = 0; i < n; ++i) rec[i] = 0.0f;

    /* ---- header ---- */
    p = out; end = out + out_cap;
    put_u32(&p, EB1_MAGIC);
    put_u8(&p, EXR_EB1_VERSION); put_u8(&p, EB1_KIND_QUANT); put_u8(&p, (unsigned)(rel ? EXR_EB1_REL : EXR_EB1_ABS)); put_u8(&p, 0);
    put_u32(&p, (unsigned)nx); put_u32(&p, (unsigned)ny);
    put_u32(&p, f32_to_bits(eps_abs));
    put_u32(&p, (unsigned)n);          /* total */
    put_u32(&p, (unsigned)n_exceptions);
    put_u32(&p, (unsigned)n_codes);
    put_u32(&p, 0);                    /* reserved */

    exc_dst = out + exc_off;           /* exceptions appended here */
    /* codes emitted between p and exc_dst */

    /* ---- pass 2: emit codes + exceptions, rebuild rec ---- */
    for (y = 0; y < ny; ++y) {
        for (x = 0; x < nx; ++x) {
            size_t idx = y * nx + x;
            float xv = in[idx];
            float xhat = predict_lorenzo(rec, nx, x, y, (x > 0), (y > 0));
            int q; float xrec; double err;
            if (classify(xv, xhat, delta, eps_abs, &q, &xrec, &err, rel)) {
                if (!put_varint(&p, exc_dst, zz(q))) return EXR_EB1_ERR_CAPACITY;
                rec[idx] = xrec;
            } else {
                /* exception record: index + original bits (ascending idx) */
                unsigned ob = f32_to_bits(xv);
                exc_dst[0] = (unsigned char)(idx & 0xFF);
                exc_dst[1] = (unsigned char)((idx >> 8) & 0xFF);
                exc_dst[2] = (unsigned char)((idx >> 16) & 0xFF);
                exc_dst[3] = (unsigned char)((idx >> 24) & 0xFF);
                exc_dst[4] = (unsigned char)(ob & 0xFF);
                exc_dst[5] = (unsigned char)((ob >> 8) & 0xFF);
                exc_dst[6] = (unsigned char)((ob >> 16) & 0xFF);
                exc_dst[7] = (unsigned char)((ob >> 24) & 0xFF);
                exc_dst += 8;
                rec[idx] = 0.0f;
            }
        }
    }

    (void)end;
    if (maxerr_achieved_out) *maxerr_achieved_out = (float)maxerr;
    *out_len = exc_off + n_exceptions * 8u;
    return EXR_EB1_OK;
#endif
}

/* ---------------- decompress -------------------------------------- */

exr_eb1_result exr_eb1_decompress_f32(const unsigned char *in, size_t in_len,
                                      float *out, size_t out_cap_floats,
                                      size_t *nx_out, size_t *ny_out,
                                      float *scratch) {
    const unsigned char *p = in, *end = in + in_len;
    int ok = 1;
    unsigned magic, version, kind, mode, nx32, ny32, total, n_exceptions, n_codes;
    unsigned eps_bits;
    size_t n, i, x, y, idx;
    double delta;
    float eps_abs;
    float *rec;

    if (!in || !out || !scratch) return EXR_EB1_ERR_ARG;
    if (in_len < EB1_HDR) return EXR_EB1_ERR_CORRUPT;

    magic = rd_u32(&p, end, &ok);
    version = rd_u8(&p, end, &ok);
    kind = rd_u8(&p, end, &ok);
    mode = rd_u8(&p, end, &ok);
    (void)rd_u8(&p, end, &ok);
    nx32 = rd_u32(&p, end, &ok);
    ny32 = rd_u32(&p, end, &ok);
    eps_bits = rd_u32(&p, end, &ok);
    total = rd_u32(&p, end, &ok);
    n_exceptions = rd_u32(&p, end, &ok);
    n_codes = rd_u32(&p, end, &ok);
    (void)rd_u32(&p, end, &ok);
    if (!ok || magic != EB1_MAGIC || version != EXR_EB1_VERSION) return EXR_EB1_ERR_CORRUPT;
    if (nx32 == 0 || ny32 == 0) return EXR_EB1_ERR_CORRUPT;
    if (eb1_mul_ovf((size_t)nx32, (size_t)ny32, &n)) return EXR_EB1_ERR_CORRUPT;
    if (n != (size_t)total) return EXR_EB1_ERR_CORRUPT;
    if (n > out_cap_floats) return EXR_EB1_ERR_CAPACITY;
    if (nx_out) *nx_out = nx32;
    if (ny_out) *ny_out = ny32;
    rec = scratch;
    eps_abs = bits_to_f32(eps_bits);

    if (kind == EB1_KIND_RAW || kind == EB1_KIND_REVERSIBLE) {
        if ((size_t)(end - p) < n * 4u) return EXR_EB1_ERR_CORRUPT;
        for (i = 0; i < n; ++i) { unsigned w = rd_u32(&p, end, &ok); out[i] = bits_to_f32(w); }
        if (!ok) return EXR_EB1_ERR_CORRUPT;
        return EXR_EB1_OK;
    }
    if (kind != EB1_KIND_QUANT) return EXR_EB1_ERR_CORRUPT;

    if (!f32_is_finite(eps_abs) || eps_abs < 0.0f) return EXR_EB1_ERR_CORRUPT;
    if (mode != EXR_EB1_ABS && mode != EXR_EB1_REL) return EXR_EB1_ERR_CORRUPT;
    delta = 2.0 * (double)eps_abs;
    if (!(delta > 0.0)) return EXR_EB1_ERR_CORRUPT;
    if ((size_t)n_codes + (size_t)n_exceptions != n) return EXR_EB1_ERR_CORRUPT;

    /* locate exception table: after n_codes varints */
    {
        const unsigned char *cp = p;       /* codes */
        const unsigned char *exc;          /* exceptions (ascending idx) */
        size_t exc_seen = 0, c;
        for (c = 0; c < n_codes; ++c) { unsigned tmp; if (!rd_varint(&cp, end, &tmp)) return EXR_EB1_ERR_CORRUPT; }
        exc = cp;
        if ((size_t)(end - exc) < (size_t)n_exceptions * 8u) return EXR_EB1_ERR_CORRUPT;

        for (i = 0; i < n; ++i) rec[i] = 0.0f;
        cp = p; /* restart codes */

        for (y = 0; y < ny32; ++y) {
            for (x = 0; x < nx32; ++x) {
                idx = y * (size_t)nx32 + x;
                {
                    float xhat = predict_lorenzo(rec, nx32, x, y, (x > 0), (y > 0));
                    int is_exc = 0;
                    if (exc_seen < n_exceptions) {
                        unsigned ei = (unsigned)exc[0] | ((unsigned)exc[1] << 8) |
                                      ((unsigned)exc[2] << 16) | ((unsigned)exc[3] << 24);
                        if ((size_t)ei == idx) is_exc = 1;
                    }
                    if (is_exc) {
                        unsigned w = (unsigned)exc[4] | ((unsigned)exc[5] << 8) |
                                     ((unsigned)exc[6] << 16) | ((unsigned)exc[7] << 24);
                        out[idx] = bits_to_f32(w);
                        rec[idx] = 0.0f;
                        exc += 8; exc_seen++;
                    } else {
                        unsigned z; int q; float xrec;
                        if (!rd_varint(&cp, end, &z)) return EXR_EB1_ERR_CORRUPT;
                        if (!zz_decode(z, &q)) return EXR_EB1_ERR_CORRUPT;
                        {
                            double d = delta;
                            if (mode == EXR_EB1_REL) {
                                double ah = (double)(xhat < 0.0f ? -xhat : xhat);
                                d = 2.0 * (double)eps_abs * ah;
                                if (!(d > 0.0)) return EXR_EB1_ERR_CORRUPT;
                            }
                            xrec = reconstruct(xhat, q, d);
                        }
                        if (!f32_is_finite(xrec)) return EXR_EB1_ERR_CORRUPT;
                        out[idx] = xrec;
                        rec[idx] = xrec;
                    }
                }
            }
        }
        if (exc_seen != n_exceptions) return EXR_EB1_ERR_CORRUPT;
    }

    return EXR_EB1_OK;
}

#endif /* EXR_NO_EB1 */
