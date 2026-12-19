/*
 * JPEG XL modular weighted / self-correcting predictor vectors for the Lean
 * model (lean/Exr/JxlWeighted.lean, lean/JxlWeightedCheck.lean).
 * Includes nanojpxl_modular.c to call sc_weight_one/sc_predict/sc_record and
 * the weighted pred_state_reset/props_compute/predict_sample/pred_record loop.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    if (n == 0) { putchar('-'); return; }
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}
static uint64_t rng_state = 0xd1b54a32d192ed03ULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)((v >> 8) & 255u);
    p[2] = (uint8_t)((v >> 16) & 255u);
    p[3] = (uint8_t)((v >> 24) & 255u);
}
static void put_i32(uint8_t *p, int32_t v) { put_u32(p, (uint32_t)v); }
static void put_i64(uint8_t *p, int64_t v) {
    uint64_t u = (uint64_t)v;
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)((u >> (8 * i)) & 255u);
}

static size_t emit_state(uint8_t *out, const nj_sc_pred *sc) {
    uint8_t *p = out;
    uint32_t cap = sc->row_cap;
    put_u32(p, sc->width); p += 4;
    put_u32(p, sc->x); p += 4;
    put_u32(p, sc->y); p += 4;
    put_u32(p, cap); p += 4;
    put_u32(p, sc->wp.p1); p += 4;
    put_u32(p, sc->wp.p2); p += 4;
    put_u32(p, sc->wp.p3a); p += 4;
    put_u32(p, sc->wp.p3b); p += 4;
    put_u32(p, sc->wp.p3c); p += 4;
    put_u32(p, sc->wp.p3d); p += 4;
    put_u32(p, sc->wp.p3e); p += 4;
    put_u32(p, sc->wp.w0); p += 4;
    put_u32(p, sc->wp.w1); p += 4;
    put_u32(p, sc->wp.w2); p += 4;
    put_u32(p, sc->wp.w3); p += 4;
    put_u32(p, sc->default_wp ? 1u : 0u); p += 4;
    put_i32(p, sc->true_err_w); p += 4;
    put_i32(p, sc->true_err_nw); p += 4;
    put_i32(p, sc->true_err_n); p += 4;
    put_i32(p, sc->true_err_ne); p += 4;
    for (int i = 0; i < 4; ++i) { put_u32(p, sc->subpred_err_nw_ww[i]); p += 4; }
    for (int i = 0; i < 4; ++i) { put_u32(p, sc->subpred_err_n_w[i]); p += 4; }
    for (int i = 0; i < 4; ++i) { put_u32(p, sc->subpred_err_ne[i]); p += 4; }
    for (uint32_t i = 0; i < cap; ++i) { put_i32(p, sc->true_err_row[i]); p += 4; }
    for (uint32_t i = 0; i < cap * 4u; ++i) { put_u32(p, sc->subpred_err_row[i]); p += 4; }
    return (size_t)(p - out);
}

static size_t emit_result(uint8_t *out, const nj_sc_result *r) {
    uint8_t *p = out;
    put_i64(p, r->prediction); p += 8;
    put_i32(p, r->max_error); p += 4;
    memset(p, 0, 4); p += 4;
    for (int i = 0; i < 4; ++i) { put_i64(p, r->subpred[i]); p += 8; }
    return (size_t)(p - out);
}

static nj_wp_header random_wp(int force_default) {
    nj_wp_header wp;
    if (force_default) {
        wp.p1 = 16; wp.p2 = 10; wp.p3a = 7; wp.p3b = 7; wp.p3c = 7;
        wp.p3d = 0; wp.p3e = 0;
        wp.w0 = 13; wp.w1 = 12; wp.w2 = 12; wp.w3 = 12;
    } else {
        wp.p1 = rnd32() % 32u;
        wp.p2 = rnd32() % 32u;
        wp.p3a = rnd32() % 32u;
        wp.p3b = rnd32() % 32u;
        wp.p3c = rnd32() % 32u;
        wp.p3d = rnd32() % 32u;
        wp.p3e = rnd32() % 32u;
        wp.w0 = rnd32() % 16u;
        wp.w1 = rnd32() % 16u;
        wp.w2 = rnd32() % 16u;
        wp.w3 = rnd32() % 16u;
    }
    return wp;
}

static int32_t rand_i32(void) {
    uint32_t k = rnd32() % 10u;
    if (k == 0) return (int32_t)rnd32();
    if (k == 1) return 0;
    int32_t r = (int32_t)(rnd32() % 2001u) - 1000;
    if ((rnd32() & 7u) == 0) r *= 10;
    return r;
}
static uint32_t rand_u32_err(void) {
    uint32_t k = rnd32() % 10u;
    if (k == 0) return rnd32();
    if (k == 1) return 0;
    return rnd32() % 5000u;
}

static void fill_state(nj_sc_pred *sc, int32_t *true_row, uint32_t *sub_row,
                       int force_default, int zero_fast) {
    uint32_t width = 1u + (rnd32() % 8u);
    memset(sc, 0, sizeof *sc);
    sc->width = width;
    sc->row_cap = width;
    sc->x = rnd32() % width;
    sc->y = rnd32() % 5u;
    sc->wp = random_wp(force_default);
    sc->default_wp =
        sc->wp.p1 == 16 && sc->wp.p2 == 10 &&
        sc->wp.p3a == 7 && sc->wp.p3b == 7 && sc->wp.p3c == 7 &&
        sc->wp.p3d == 0 && sc->wp.p3e == 0 &&
        sc->wp.w0 == 13 && sc->wp.w1 == 12 &&
        sc->wp.w2 == 12 && sc->wp.w3 == 12;
    if (zero_fast) {
        sc->true_err_w = sc->true_err_nw = sc->true_err_n = sc->true_err_ne = 0;
    } else {
        sc->true_err_w = rand_i32();
        sc->true_err_nw = rand_i32();
        sc->true_err_n = rand_i32();
        sc->true_err_ne = rand_i32();
        if ((rnd32() & 7u) == 0) {
            int32_t v = rand_i32();
            sc->true_err_w = v; sc->true_err_nw = v;
            sc->true_err_n = v; sc->true_err_ne = v;
        }
    }
    for (int i = 0; i < 4; ++i) {
        sc->subpred_err_nw_ww[i] = rand_u32_err();
        sc->subpred_err_n_w[i] = rand_u32_err();
        sc->subpred_err_ne[i] = rand_u32_err();
        if (zero_fast) {
            sc->subpred_err_nw_ww[i] = sc->subpred_err_n_w[i] =
                sc->subpred_err_ne[i] = 0;
        }
    }
    for (uint32_t i = 0; i < width; ++i) true_row[i] = rand_i32();
    for (uint32_t i = 0; i < width * 4u; ++i) sub_row[i] = rand_u32_err();
    sc->true_err_row = true_row;
    sc->subpred_err_row = sub_row;
}

int main(void) {
    uint8_t stateBuf[4096], outBuf[4096], resBuf[256];
    /* W: sc_weight_one direct vectors. */
    for (int it = 0; it < 120; ++it) {
        uint32_t err_sum;
        if (it == 0) err_sum = 0;
        else if (it == 1) err_sum = 62;
        else if (it == 2) err_sum = 63;
        else if (it == 3) err_sum = 0xffffffffu;
        else if (it == 4) err_sum = 0xffffffc0u;
        else if (it < 20) err_sum = (uint32_t)it * 97u;
        else err_sum = rnd32();
        uint32_t wn = (it % 23 == 0) ? 0u : (rnd32() % 32u);
        uint32_t out = sc_weight_one(err_sum, wn, nj_div_lookup);
        printf("W %u %u %u\n", (unsigned)err_sum, (unsigned)wn, (unsigned)out);
    }
    /* Q: sc_predict direct vectors. */
    for (int it = 0; it < 140; ++it) {
        nj_sc_pred sc;
        int32_t true_row[32];
        uint32_t sub_row[128];
        int force_default = (it % 4 == 0);
        int zero_fast = (it % 9 == 0);
        fill_state(&sc, true_row, sub_row, force_default, zero_fast);
        int32_t w, nw, n, nn, ne;
        if (zero_fast) {
            int32_t v = rand_i32();
            w = v; nw = v; n = v; ne = v;
            nn = force_default ? (int32_t)rnd32() : v;
        } else {
            w = rand_i32(); nw = rand_i32(); n = rand_i32();
            ne = rand_i32(); nn = rand_i32();
            if ((rnd32() & 7u) == 0) {
                int32_t v = rand_i32();
                w = v; nw = v; n = v; ne = v;
            }
        }
        nj_sc_result res;
        memset(&res, 0, sizeof res);
        sc_predict(&sc, n, nw, ne, w, nn, &res);
        size_t sl = emit_state(stateBuf, &sc);
        size_t rl = emit_result(resBuf, &res);
        (void)sl; (void)rl;
        printf("Q ");
        print_hex(stateBuf, emit_state(stateBuf, &sc));
        printf(" %d %d %d %d %d ", n, nw, ne, w, nn);
        print_hex(resBuf, emit_result(resBuf, &res));
        putchar('\n');
    }
    /* S: sc_record direct vectors. */
    for (int it = 0; it < 180; ++it) {
        nj_sc_pred sc;
        int32_t true_row[32];
        uint32_t sub_row[128];
        int force_default = (it % 5 == 0);
        fill_state(&sc, true_row, sub_row, force_default, 0);
        if (it % 17 == 0) { sc.width = 1; sc.row_cap = 1; sc.x = 0; }
        if (it % 19 == 0) { sc.x = sc.width - 1; }
        if (it % 23 == 0) { sc.y = 0; }
        nj_sc_result res;
        res.prediction = (int64_t)rand_i32() * 8;
        if ((rnd32() & 3u) == 0)
            res.prediction = ((int64_t)(int32_t)rnd32() << 8) + (int32_t)rnd32();
        int32_t max_err = rand_i32();
        res.max_error = max_err;
        for (int i = 0; i < 4; ++i) {
            int64_t sp = (int64_t)rand_i32() * 8;
            if ((rnd32() & 3u) == 0)
                sp = ((int64_t)(int32_t)rnd32() << 6) + (int32_t)rnd32();
            res.subpred[i] = sp;
        }
        int32_t sample = rand_i32();
        emit_state(stateBuf, &sc);
        (void)emit_state;
        uint8_t stateIn[4096];
        size_t sin = emit_state(stateIn, &sc);
        sc_record(&sc, &res, sample);
        size_t sout = emit_state(outBuf, &sc);
        printf("S ");
        print_hex(stateIn, sin);
        printf(" %d ", sample);
        print_hex(resBuf, emit_result(resBuf, &res));
        putchar(' ');
        print_hex(outBuf, sout);
        putchar('\n');
    }
    /* R: full weighted-mode predictor loop. */
    for (int it = 0; it < 90; ++it) {
        static uint8_t ws[1 << 20];
        nj_ctx ctx = {ws, sizeof ws, 0, 0};
        uint32_t width = 1u + (rnd32() % 8u);
        uint32_t height = 1u + (rnd32() % 5u);
        uint32_t predictor = (it % 3 == 0) ? 6u : (rnd32() % 14u);
        if (it % 11 == 0) predictor = 6;
        nj_wp_header wp = random_wp(it % 5 == 0 || it % 11 == 0);
        nj_pred_state ps;
        nj_pred_state_zero(&ps);
        if (pred_state_reset(&ctx, &ps, width, &wp, NULL, 0, NULL, 0) != 0) return 1;
        size_t npx = (size_t)width * height;
        int32_t samples[1024];
        uint8_t sbuf[4 * 1024], pbuf[4 * 1024];
        for (size_t i = 0; i < npx; ++i) {
            int32_t r = (int32_t)(rnd32() % 2001u) - 1000;
            if ((rnd32() & 15u) == 0) r *= 20;
            samples[i] = r;
            nj_props pr;
            memset(&pr, 0, sizeof pr);
            props_compute(&ps, &pr, 0, 0);
            int32_t pred = predict_sample(&ps, &pr, (uint8_t)predictor);
            put_i32(pbuf + 4 * i, pred);
            put_i32(sbuf + 4 * i, samples[i]);
            pred_record(&ps, &pr, samples[i]);
        }
        printf("R %u %u %u %u %u %u %u %u %u %u %u %u %u ",
               width, height,
               wp.p1, wp.p2, wp.p3a, wp.p3b, wp.p3c, wp.p3d, wp.p3e,
               wp.w0, wp.w1, wp.w2, wp.w3);
        printf("%u ", predictor);
        print_hex(sbuf, 4 * npx);
        putchar(' ');
        print_hex(pbuf, 4 * npx);
        putchar('\n');
    }
    return 0;
}
