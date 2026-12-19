/*
 * JPEG XL modular gradient-only/RLE fast-path vectors for the Lean model
 * (lean/Exr/JxlRle.lean, lean/JxlRleCheck.lean).
 * Includes nanojpxl_modular.c/nanojpxl_entropy etc and calls
 * nj_dec_init/nj_dec_is_rle/nj_dec_gradient directly.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_modular.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t d[2048]; size_t nbits; } bw_t;
static void bw_init(bw_t *w) { memset(w, 0, sizeof *w); }
static void bw_put(bw_t *w, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) {
        if ((v >> i) & 1u) w->d[w->nbits / 8] |= (uint8_t)(1u << (w->nbits % 8));
        w->nbits++;
    }
}
static size_t bw_bytes(const bw_t *w) { return (w->nbits + 7) / 8; }
static int bitlen32(uint32_t x) { int n = 0; while (x) { n++; x >>= 1; } return n; }
static uint64_t rng_state = 0x243f6a8885a308d3ULL;
static uint32_t rnd32(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z ^ (z >> 31));
}
static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    if (n == 0) { putchar('-'); return; }
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}
static void put_u32(uint8_t *buf, size_t *p, uint32_t v) {
    buf[(*p)++] = (uint8_t)(v & 255u);
    buf[(*p)++] = (uint8_t)((v >> 8) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 16) & 255u);
    buf[(*p)++] = (uint8_t)((v >> 24) & 255u);
}
static void put_i32(uint8_t *buf, size_t *p, int32_t v) { put_u32(buf, p, (uint32_t)v); }

static void write_int_config(bw_t *w, uint32_t log_alpha,
                             uint32_t split, uint32_t msb, uint32_t lsb) {
    int sb = bitlen32(log_alpha);
    bw_put(w, split, sb);
    if (split != log_alpha) {
        int mb = bitlen32(split);
        bw_put(w, msb, mb);
        int lb = bitlen32(split - msb);
        bw_put(w, lsb, lb);
    }
}
static void write_count(bw_t *w, uint32_t count) {
    if (count == 1) { bw_put(w, 0, 1); return; }
    uint32_t n = 0;
    while ((1u << (n + 1)) <= count - 1u && n < 15) n++;
    uint32_t v = count - 1u - (1u << n);
    bw_put(w, 1, 1);
    bw_put(w, n, 4);
    bw_put(w, v, (int)n);
}
static uint32_t rev2(uint32_t v) {
    return ((v & 1u) << 1) | ((v >> 1) & 1u);
}
static void write_code_index(bw_t *w, uint32_t idx) {
    bw_put(w, rev2(idx & 3u), 2);
}
static void write_simple_pfx4(bw_t *w, uint32_t alphabet,
                              const uint32_t syms[4]) {
    int abits = bitlen32(alphabet - 1);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 3, 2); /* nsym=4 */
    for (int i = 0; i < 4; ++i) bw_put(w, syms[i], abits);
    bw_put(w, 0, 1); /* lens 2,2,2,2 */
}
static void write_simple_pfx1(bw_t *w, uint32_t alphabet, uint32_t sym) {
    int abits = bitlen32(alphabet - 1);
    bw_put(w, 1, 2); /* hskip=1 simple */
    bw_put(w, 0, 2); /* nsym=1 */
    bw_put(w, sym, abits);
}

/* lzKind for lzOn: 0=single symbol1 split32, 1=single symbol0 split32,
   2=4-symbol split32, 3=single symbol1 split1 (split<=1). */
static void write_rle_header(bw_t *w, int lzOn, int lzKind,
                             int mainAlphabet) {
    static const uint32_t S4[4] = {0, 1, 2, 3};
    static const uint32_t S225[4] = {0, 1, 2, 224};
    bw_put(w, lzOn ? 1u : 0u, 1);
    if (lzOn) {
        bw_put(w, 0, 2); /* min_symbol selector0 =>224 */
        bw_put(w, 0, 2); /* min_length selector0 =>3 */
        bw_put(w, 8, 4); /* lz_len_conf split_exponent=8 */
        bw_put(w, 1, 1); /* direct cluster map */
        bw_put(w, 1, 2); /* nbits=1 */
        bw_put(w, 0, 1); bw_put(w, 1, 1); /* clusters 0,1 */
    }
    bw_put(w, 1, 1); /* use_prefix */
    write_int_config(w, 15, 5, 0, 0); /* main cluster split=32 */
    if (lzOn) {
        uint32_t sp = (lzKind == 3) ? 0u : 5u;
        write_int_config(w, 15, sp, 0, 0);
    }
    write_count(w, (uint32_t)mainAlphabet);
    if (lzOn) {
        uint32_t cnt = (lzKind == 2) ? 4u : 2u;
        write_count(w, cnt);
    }
    write_simple_pfx4(w, (uint32_t)mainAlphabet,
                      mainAlphabet == 225 ? S225 : S4);
    if (lzOn) {
        if (lzKind == 0 || lzKind == 3) write_simple_pfx1(w, 2, 1);
        else if (lzKind == 1) write_simple_pfx1(w, 2, 0);
        else write_simple_pfx4(w, 4, S4);
    }
}

static uint32_t xorshift_choice(int lzKind) {
    (void)lzKind;
    uint32_t k = rnd32() % 10u;
    if (k == 0) return INT32_MIN;
    if (k == 1) return INT32_MAX;
    if (k == 2) return 0;
    if (k == 3) return 1;
    return rnd32() % 1001u;
}

static size_t serialize_one_chan(uint8_t *out, const nj_mchan *ch) {
    size_t p = 0;
    put_u32(out, &p, ch->w);
    put_u32(out, &p, ch->h);
    put_u32(out, &p, (uint32_t)ch->stride);
    put_u32(out, &p, (uint32_t)ch->len);
    for (size_t i = 0; i < ch->len; ++i)
        put_i32(out, &p, ch->data[i]);
    return p;
}

static void emit_is_rle(int lzOn, int lzKind, int mainAlphabet,
                        uint32_t distMultiplier) {
    bw_t w;
    bw_init(&w);
    write_rle_header(&w, lzOn, lzKind, mainAlphabet);
    size_t len = bw_bytes(&w);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_dec dec;
    memset(&dec, 0, sizeof dec);
    if (nj_dec_init(&ctx, &dec, &br, 1) != 0) return;
    int exp = nj_dec_is_rle(&dec, distMultiplier);
    printf("I ");
    print_hex(w.d, len);
    printf(" 1 %u %d\n", distMultiplier, exp ? 1 : 0);
}

static void emit_manual_u(int use_prefix, int lz, uint32_t dist) {
    nj_dec dec;
    memset(&dec, 0, sizeof dec);
    dec.use_prefix = use_prefix;
    dec.lz77_enabled = lz;
    int exp = nj_dec_is_rle(&dec, dist);
    printf("U %d %d %u %d\n", use_prefix, lz, dist, exp ? 1 : 0);
}

static void emit_gradient(int it, int lzOn, int lzKind, int invalidKind) {
    bw_t w;
    bw_init(&w);
    int mainAlphabet = lzOn ? 225 : 4;
    write_rle_header(&w, lzOn, lzKind, mainAlphabet);
    size_t headerBits = w.nbits;
    uint32_t width = 1u + (rnd32() % 5u);
    uint32_t height = 1u + (rnd32() % 4u);
    if (invalidKind == 3) { width = 3; height = 2; }
    uint32_t stride = width + (rnd32() % 3u);
    if ((size_t)stride * height > 64u) return;
    uint32_t cluster = 0;
    if (invalidKind == 2) cluster = 1u;
    uint32_t multiplier = (it % 10 == 0) ? (uint32_t)rnd32()
                        : (it % 7 == 0 ? 0u : (uint32_t)(rnd32() % 23u) + 1u);
    uint32_t initLast = xorshift_choice(lzKind);
    uint32_t initCopy = (invalidKind == 1) ? 0u : (rnd32() % 3u == 0 ? 1u : 0u);
    uint32_t initDecoded = (invalidKind == 1) ? 0u
                          : (rnd32() % 4u == 0 ? 1u + rnd32() % 5u : 0u);
    if (lzOn && initCopy > 0 && initDecoded == 0) initDecoded = 1;
    uint32_t totalPx = width * height;
    uint32_t simCopy = initCopy;
    uint32_t simDecoded = initDecoded;
    uint32_t px = 0;
    while (px < totalPx) {
        if (simCopy > 0) {
            simCopy--;
            simDecoded++;
            px++;
            continue;
        }
        uint32_t tokIdx;
        if (invalidKind == 1 && px == 0) {
            tokIdx = 3; /* token224 copy before any decoded value */
            simCopy = 2;
        } else if (lzOn && simDecoded > 0 && (rnd32() % 5u == 0)) {
            tokIdx = 3; /* token224 => copy len 3 */
            simCopy = 2;
        } else {
            tokIdx = lzOn ? (rnd32() % 3u) : (rnd32() % 4u);
        }
        write_code_index(&w, tokIdx);
        simDecoded++;
        px++;
    }
    if (invalidKind == 3) {
        w.nbits = headerBits; /* header only, payload truncated */
    }
    size_t len = bw_bytes(&w);
    static uint8_t ws[1 << 20];
    nj_ctx ctx = {ws, sizeof ws, 0, 0};
    nj_br br = NJ_BR_INIT(w.d, len);
    nj_dec dec;
    memset(&dec, 0, sizeof dec);
    if (nj_dec_init(&ctx, &dec, &br, 1) != 0) return;

    static int32_t data[128];
    memset(data, 0, sizeof data);
    size_t chlen = (size_t)stride * height;
    for (size_t i = 0; i < chlen; ++i)
        data[i] = (int32_t)(rnd32() % 201u) - 100;
    nj_mchan ch;
    memset(&ch, 0, sizeof ch);
    ch.data = data;
    ch.len = chlen;
    ch.stride = stride;
    ch.w = width;
    ch.h = height;
    uint8_t inbuf[1024], outbuf[1024];
    size_t inlen = serialize_one_chan(inbuf, &ch);

    nj_rle st;
    st.last = initLast;
    st.copy = initCopy;
    st.decoded = initDecoded;
    int rc = nj_dec_gradient(&dec, &br, cluster, multiplier, &st, &ch);
    int ok = (rc == 0);
    size_t outlen = 0;
    uint32_t finalBits = (uint32_t)nj_br_bits_read(&br);
    if (ok) outlen = serialize_one_chan(outbuf, &ch);
    printf("G ");
    print_hex(w.d, len);
    printf(" 1 %u %u %u %u %u ", cluster, multiplier, initLast, initCopy,
           initDecoded);
    print_hex(inbuf, inlen);
    printf(" %d ", ok ? 0 : 1);
    if (ok) {
        printf("%u %u %u %u ", st.last, st.copy, st.decoded, finalBits);
        print_hex(outbuf, outlen);
    } else {
        printf("- - - - -");
    }
    putchar('\n');
}

int main(void) {
    /* is_rle vectors. */
    for (int it = 0; it < 30; ++it) {
        uint32_t dm = (it % 4 == 0) ? 0u : (uint32_t)(rnd32() % 13u + 1u);
        emit_is_rle(0, 0, 4, dm);
    }
    for (int kind = 0; kind < 4; ++kind) {
        for (int it = 0; it < 10; ++it) {
            uint32_t dm = (it % 3 == 0) ? 0u : (uint32_t)(rnd32() % 13u + 1u);
            emit_is_rle(1, kind, 225, dm);
        }
    }
    emit_manual_u(0, 0, 7);
    emit_manual_u(0, 1, 0);
    emit_manual_u(1, 0, 0);
    emit_manual_u(1, 0, 9);

    /* gradient vectors. */
    for (int it = 0; it < 50; ++it)
        emit_gradient(it, 0, 0, 0);
    for (int it = 0; it < 70; ++it)
        emit_gradient(50 + it, 1, 0, 0);
    for (int it = 0; it < 10; ++it)
        emit_gradient(120 + it, 1, 0, 1); /* copy before any symbol */
    for (int it = 0; it < 10; ++it)
        emit_gradient(130 + it, 0, 0, 2); /* cluster out of range */
    for (int it = 0; it < 16; ++it)
        emit_gradient(140 + it, it & 1, 0, 3); /* truncated payload */
    return 0;
}
