/*
 * nanojpxl - encoder: gradient predictor, one-leaf MA tree, prefix codes,
 * run-length LZ77 and, when it is smaller, a palette over the sample values.
 * Mirrors lean/NanoJpxl/Encode.lean byte for byte.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"

#define GROUP 256u          /* group_size_shift 1 */
#define LZ_SYMBOL 224u      /* first run-length token */
#define LZ_MIN 3u
#define MIN_RUN 4u          /* shortest run worth a copy */
#define NSYM 272u           /* literal tokens, gap, length tokens */
#define MAX_LEN 15u
#define MAX_COLOURS 16384u

/* ---- bit writer (also counts when out is NULL) ---- */
typedef struct {
    uint8_t *out;
    size_t cap;
    uint64_t bits; /* bits written */
    uint64_t acc;  /* bits not yet stored, fewer than 32 */
    unsigned nacc;
} wr;

static void wr_init(wr *w, uint8_t *out, size_t cap) {
    w->out = out;
    w->cap = cap;
    w->bits = 0;
    w->acc = 0;
    w->nacc = 0;
}

/* Store the low four bytes of the accumulator; the caller checks the total
 * size, so bytes past the capacity are just dropped. */
static void store32(wr *w) {
    const size_t at = (size_t)((w->bits - w->nacc) >> 3);
    if (w->cap >= 4 && at <= w->cap - 4) {
        const uint32_t v = (uint32_t)w->acc;
        w->out[at] = (uint8_t)v;
        w->out[at + 1] = (uint8_t)(v >> 8);
        w->out[at + 2] = (uint8_t)(v >> 16);
        w->out[at + 3] = (uint8_t)(v >> 24);
    } else {
        unsigned i;
        for (i = 0; i < 4 && at + i < w->cap; ++i)
            w->out[at + i] = (uint8_t)(w->acc >> (8 * i));
    }
    w->acc >>= 32;
    w->nacc -= 32;
}

/* n <= 32 bits of v; the bits of v above n must be zero. */
static NJ_INLINE_HINT void put(wr *w, uint32_t v, unsigned n) {
    w->bits += n;
    if (!w->out) return;
    w->acc |= (uint64_t)v << w->nacc;
    w->nacc += n;
    if (w->nacc >= 32) store32(w);
}

static void pad(wr *w) {
    if (w->bits & 7u) put(w, 0, 8u - (unsigned)(w->bits & 7u));
}

/* Store what is left; only at a byte boundary. */
static void flush(wr *w) {
    while (w->out && w->nacc) {
        const size_t at = (size_t)((w->bits - w->nacc) >> 3);
        if (at < w->cap) w->out[at] = (uint8_t)w->acc;
        w->acc >>= 8;
        w->nacc -= 8;
    }
}

static NJ_INLINE_HINT unsigned log2_floor(uint32_t v) {
#if defined(__GNUC__) || defined(__clang__)
    return 31u - (unsigned)__builtin_clz(v | 1u);
#else
    unsigned n = 0;
    while (v >>= 1) ++n;
    return n;
#endif
}

/* ---- tokens ---- */

/* hybrid integer (4, 2, 0): residuals */
static uint32_t literal_token(uint32_t v, unsigned *nbits, uint32_t *extra) {
    unsigned n;
    if (v < 16) {
        *nbits = 0;
        *extra = 0;
        return v;
    }
    n = log2_floor(v);
    *nbits = n - 2;
    *extra = v & ((1u << (n - 2)) - 1u);
    return 16u + (n - 4u) * 4u + ((v >> (n - 2)) & 3u);
}

/* hybrid integer (4, 0, 0): run lengths */
static uint32_t length_token(uint32_t v, unsigned *nbits, uint32_t *extra) {
    unsigned n;
    if (v < 16) {
        *nbits = 0;
        *extra = 0;
        return v;
    }
    n = log2_floor(v);
    *nbits = n;
    *extra = v - (1u << n);
    return 16u + n - 4u;
}

/* ---- Huffman ---- */

/* Code lengths of at most MAX_LEN. Ties go to the older node, so the result
 * depends only on the counts. */
static void code_lengths(const uint32_t *count, uint32_t n, uint8_t *len) {
    uint64_t weight[2 * NSYM];
    uint16_t parent[2 * NSYM], leaf[NSYM];
    uint8_t done[2 * NSYM];
    uint32_t scale, i, used;
    for (i = 0; i < n; ++i) len[i] = 0;
    for (scale = 0;; ++scale) {
        uint32_t nodes = 0, left, deepest = 0;
        for (i = 0; i < n; ++i) {
            if (!count[i]) continue;
            weight[nodes] = count[i] >> scale ? count[i] >> scale : 1u;
            done[nodes] = 0;
            leaf[nodes] = (uint16_t)i;
            ++nodes;
        }
        used = nodes;
        if (used < 2) return;
        for (left = used; left > 1; --left) {
            uint32_t a = 0, b = 0, k;
            int have_a = 0, have_b = 0;
            for (k = 0; k < nodes; ++k) {
                if (done[k]) continue;
                if (!have_a || weight[k] < weight[a]) {
                    b = a;
                    have_b = have_a;
                    a = k;
                    have_a = 1;
                } else if (!have_b || weight[k] < weight[b]) {
                    b = k;
                    have_b = 1;
                }
            }
            weight[nodes] = weight[a] + weight[b];
            done[nodes] = 0;
            done[a] = done[b] = 1;
            parent[a] = parent[b] = (uint16_t)nodes;
            ++nodes;
        }
        for (i = 0; i < used; ++i) {
            uint32_t k = i, d = 0;
            while (k != nodes - 1) {
                k = parent[k];
                ++d;
            }
            len[leaf[i]] = (uint8_t)d;
            if (d > deepest) deepest = d;
        }
        if (deepest <= MAX_LEN) return;
    }
}

/* Canonical codes, bit-reversed so they can be written low bit first. */
static void canonical(const uint8_t *len, uint32_t n, uint16_t *code) {
    uint32_t count[MAX_LEN + 1], next[MAX_LEN + 1], i, c = 0;
    unsigned l, k;
    for (l = 0; l <= MAX_LEN; ++l) count[l] = 0;
    for (i = 0; i < n; ++i) count[len[i]]++;
    count[0] = 0;
    for (l = 1; l <= MAX_LEN; ++l) {
        c = (c + count[l - 1]) << 1;
        next[l] = c;
    }
    for (i = 0; i < n; ++i) {
        uint32_t v, r = 0;
        code[i] = 0;
        if (!len[i]) continue;
        v = next[len[i]]++;
        for (k = 0; k < len[i]; ++k) r = (r << 1) | ((v >> k) & 1u);
        code[i] = (uint16_t)r;
    }
}

typedef struct {
    uint32_t alphabet, used, only;
    uint8_t len[NSYM];
    uint16_t code[NSYM];
} huff;

static void huff_build(huff *h, const uint32_t *count) {
    uint32_t i;
    h->alphabet = 1;
    h->used = 0;
    h->only = 0;
    for (i = 0; i < NSYM; ++i) {
        if (!count[i]) continue;
        h->alphabet = i + 1;
        h->only = i;
        h->used++;
    }
    code_lengths(count, NSYM, h->len); /* all zero for a single symbol */
    canonical(h->len, NSYM, h->code);
}

static void put_alphabet_size(wr *w, uint32_t n) {
    unsigned b;
    if (n == 1) {
        put(w, 0, 1);
        return;
    }
    b = log2_floor(n - 1);
    put(w, 1, 1);
    put(w, b, 4);
    put(w, n - 1 - (1u << b), b);
}

/* The prefix code itself: a single symbol, or every code length with a flat
 * 4-bit code-length code. */
static void put_prefix_code(wr *w, const huff *h) {
    static const uint8_t order[18] = {1, 2,  3, 4, 0,  5,  17, 6,  16,
                                      7, 8,  9, 10, 11, 12, 13, 14, 15};
    uint32_t space = 0, i;
    if (h->alphabet == 1) return;
    if (h->used <= 1) {
        put(w, 1, 2); /* simple code */
        put(w, 0, 2); /* one symbol */
        put(w, h->only, log2_floor(h->alphabet - 1) + 1);
        return;
    }
    put(w, 0, 2); /* complex code, nothing skipped */
    for (i = 0; i < 18; ++i) put(w, order[i] < 16 ? 1u : 0u, 2);
    for (i = 0; i < h->alphabet && space < (1u << MAX_LEN); ++i) {
        const uint32_t l = h->len[i];
        put(w, ((l & 1u) << 3) | ((l & 2u) << 1) | ((l & 4u) >> 1) |
                   ((l & 8u) >> 3),
            4);
        if (l) space += 1u << (MAX_LEN - l);
    }
}

/* ---- residual stream ---- */

/* The sample values that occur, for ranking them: one bit per value and the
 * number of values below each group of 16. */
typedef struct {
    uint16_t used[4096];
    uint16_t before[4096];
    uint32_t colours;
} palette;

#define ONES2(n) (n), (n) + 1, (n) + 1, (n) + 2
#define ONES4(n) ONES2(n), ONES2((n) + 1), ONES2((n) + 1), ONES2((n) + 2)
#define ONES6(n) ONES4(n), ONES4((n) + 1), ONES4((n) + 1), ONES4((n) + 2)
static const uint8_t ones8[256] = {ONES6(0), ONES6(1), ONES6(1), ONES6(2)};

static NJ_INLINE_HINT uint32_t ones16(uint32_t v) {
    return (uint32_t)ones8[v & 255u] + ones8[v >> 8];
}

static void palette_build(palette *p, const uint16_t *src, size_t stride,
                          uint32_t width, uint32_t height) {
    uint32_t x, y, i, n = 0;
    for (i = 0; i < 4096; ++i) p->used[i] = 0;
    for (y = 0; y < height; ++y)
        for (x = 0; x < width; ++x) {
            const uint16_t v = src[(size_t)y * stride + x];
            p->used[v >> 4] |= (uint16_t)(1u << (v & 15u));
        }
    for (i = 0; i < 4096; ++i) {
        p->before[i] = (uint16_t)n; /* at most 65520 */
        n += ones16(p->used[i]);
    }
    p->colours = n;
}

typedef struct {
    const uint16_t *src; /* 16-bit samples, or NULL */
    const float *wide;   /* 32-bit float samples, or NULL */
    size_t stride;
    uint32_t w, h;      /* of the tile */
    const palette *pal; /* code ranks instead of values when set */
    unsigned shift;     /* log2 of the leaf multiplier */
} tile;

static NJ_INLINE_HINT uint32_t pack_signed(int32_t d) {
    return ((uint32_t)d << 1) ^ (0u - (uint32_t)(d < 0));
}

/* The values of one row of a tile: the samples, or their ranks. */
static const uint16_t *load_row(const tile *t, uint32_t y, uint16_t *buf) {
    const uint16_t *src = t->src + (size_t)y * t->stride;
    const palette *p = t->pal;
    uint32_t x;
    if (!p) return src;
    for (x = 0; x < t->w; ++x) {
        const uint16_t v = src[x];
        buf[x] = (uint16_t)(p->before[v >> 4] +
                            ones16(p->used[v >> 4] &
                                   ((1u << (v & 15u)) - 1u)));
    }
    return buf;
}

/* Packed gradient residuals of a row; `up` is NULL for the first. */
static NJ_INLINE_HINT void row_residuals(const uint16_t *cur,
                                         const uint16_t *up, uint32_t w,
                                         uint32_t *res) {
    uint32_t x;
    if (!up) {
        res[0] = pack_signed(cur[0]);
        for (x = 1; x < w; ++x)
            res[x] = pack_signed((int32_t)cur[x] - cur[x - 1]);
        return;
    }
    res[0] = pack_signed((int32_t)cur[0] - up[0]);
    for (x = 1; x < w; ++x) {
        const int32_t W = cur[x - 1], N = up[x], NW = up[x - 1];
        const int32_t lo = N < W ? N : W, hi = N < W ? W : N;
        int32_t p = N + W - NW;
        p = p < lo ? lo : p;
        p = p > hi ? hi : p;
        res[x] = pack_signed((int32_t)cur[x] - p);
    }
}

/* Count symbols when `count` is given, else emit one literal. */
static NJ_INLINE_HINT void code_literal(uint32_t v, uint32_t *count, wr *w,
                                        const huff *h) {
    unsigned nbits;
    uint32_t extra;
    const uint32_t token = literal_token(v, &nbits, &extra);
    if (count) {
        count[token]++;
    } else {
        /* a one-symbol code has length zero */
        if (h->len[token] + nbits <= 32u) {
            put(w, h->code[token] | (extra << h->len[token]),
                h->len[token] + nbits);
        } else { /* only 32-bit samples get here */
            put(w, h->code[token], h->len[token]);
            put(w, extra, nbits);
        }
    }
}

/* The palette table is a one-row channel: the gradient predictor gives the
 * previous value, and the values only go up. */
static void code_table(const palette *p, uint32_t *count, wr *w,
                       const huff *h) {
    uint32_t v, prev = 0;
    for (v = 0; v < 65536u; ++v) {
        if (!(p->used[v >> 4] >> (v & 15u) & 1u)) continue;
        code_literal(pack_signed((int32_t)(v - prev)), count, w, h);
        prev = v;
    }
}

/* A finished run of `run` repeats of v: one copy, or literals when short. */
static void code_run(uint32_t v, uint32_t run, uint32_t *count, wr *w,
                     const huff *h) {
    if (run >= MIN_RUN) {
        unsigned nbits;
        uint32_t extra;
        const uint32_t token =
            LZ_SYMBOL + length_token(run - LZ_MIN, &nbits, &extra);
        if (count) {
            count[token]++;
        } else {
            put(w, h->code[token] | (extra << h->len[token]),
                h->len[token] + nbits);
            /* a copy is followed by its distance, a zero-bit symbol */
        }
    } else {
        while (run--) code_literal(v, count, w, h);
    }
}

/* The same for rows of 32-bit patterns, with the decoder's wraparound. */
static void row_residuals32(const uint32_t *cur, const uint32_t *up,
                            uint32_t w, uint32_t *res) {
    uint32_t x;
    if (!up) {
        res[0] = pack_signed((int32_t)cur[0]);
        for (x = 1; x < w; ++x)
            res[x] = pack_signed((int32_t)(cur[x] - cur[x - 1]));
        return;
    }
    res[0] = pack_signed((int32_t)(cur[0] - up[0]));
    for (x = 1; x < w; ++x) {
        const int32_t p = nj_gradient((int32_t)up[x], (int32_t)cur[x - 1],
                                      (int32_t)up[x - 1]);
        res[x] = pack_signed((int32_t)(cur[x] - (uint32_t)p));
    }
}

/* The packed residuals of a row, one row at a time. */
typedef struct {
    union {
        uint16_t u16[2][GROUP];
        uint32_t u32[2][GROUP];
    } buf;
    const uint16_t *up; /* the previous 16-bit row */
} rows;

/* Every difference d is a multiple of 1 << shift, and then the packed form of
 * d / (1 << shift) is the packed form of d shifted down: 2d >> s for d >= 0,
 * (-2d - 1) >> s for d < 0. */
static void divide_residuals(uint32_t *res, uint32_t w, unsigned shift) {
    uint32_t x;
    for (x = 0; x < w; ++x) res[x] >>= shift;
}

static void next_residuals(const tile *t, uint32_t y, rows *r, uint32_t *res) {
    if (t->wide) {
        uint32_t *cur = r->buf.u32[y & 1u];
        nj_memcpy(cur, t->wide + (size_t)y * t->stride, (size_t)t->w * 4);
        row_residuals32(cur, y ? r->buf.u32[(y - 1u) & 1u] : NULL, t->w, res);
    } else {
        const uint16_t *cur = load_row(t, y, r->buf.u16[y & 1u]);
        row_residuals(cur, y ? r->up : NULL, t->w, res);
        r->up = cur;
    }
    if (t->shift) divide_residuals(res, t->w, t->shift);
}

/* Walk one tile's residuals with run-length copies. */
static void code_tile(const tile *t, uint32_t *count, wr *w, const huff *h) {
    rows r;
    uint32_t res[GROUP];
    uint32_t x, y, run = 0;
    uint64_t prev = UINT64_MAX; /* any 32-bit value can be a residual */
    r.up = NULL;
    for (y = 0; y < t->h; ++y) {
        next_residuals(t, y, &r, res);
        for (x = 0; x < t->w; ++x) {
            const uint32_t v = res[x];
            if (v == prev) {
                ++run;
                continue;
            }
            if (run) {
                code_run((uint32_t)prev, run, count, w, h);
                run = 0;
            }
            code_literal(v, count, w, h);
            prev = v;
        }
    }
    if (run) code_run((uint32_t)prev, run, count, w, h);
}

/* ---- headers ---- */

static void put_u32_size(wr *w, uint32_t v) { /* U32 of a SizeHeader */
    const uint32_t x = v - 1;
    if (x < (1u << 9)) {
        put(w, 0, 2);
        put(w, x, 9);
    } else if (x < (1u << 13)) {
        put(w, 1, 2);
        put(w, x, 13);
    } else {
        put(w, 2, 2);
        put(w, x, 18);
    }
}

static void put_headers(wr *w, uint32_t width, uint32_t height,
                        nanojpxl_sample_type type) {
    put(w, 0x0aff, 16);
    put(w, 0, 1); /* div8 */
    put_u32_size(w, height);
    put(w, 0, 3); /* ratio: width follows */
    put_u32_size(w, width);
    put(w, 0, 1);  /* metadata not default */
    put(w, 0, 1);  /* no extra fields */
    if (type == NANOJPXL_UINT16) {
        put(w, 0, 1);  /* integer samples */
        put(w, 3, 2);  /* bits per sample: 1 + u(6) */
        put(w, 15, 6);
    } else {
        put(w, 1, 1);  /* float samples */
        put(w, type == NANOJPXL_FLOAT16 ? 1u : 0u, 2); /* 16 or 32 bits */
        put(w, type == NANOJPXL_FLOAT16 ? 4u : 7u, 4); /* exponent bits - 1 */
    }
    put(w, 0, 1);  /* 32-bit buffers */
    put(w, 0, 2);  /* no extra channels */
    put(w, 0, 1);  /* not XYB */
    put(w, 0, 1);  /* colour encoding not default */
    put(w, 0, 1);  /* no ICC */
    put(w, 1, 2);  /* gray */
    put(w, 1, 2);  /* D65 */
    put(w, 0, 1);  /* no gamma */
    put(w, 2, 2);  /* transfer: linear (8) */
    put(w, 6, 4);
    put(w, 1, 2);  /* relative intent */
    put(w, 0, 2);  /* no extensions */
    put(w, 1, 1);  /* default upsampling weights */
    pad(w);
    /* frame header */
    put(w, 0, 1);  /* not default */
    put(w, 0, 2);  /* regular */
    put(w, 1, 1);  /* Modular */
    put(w, 0, 2);  /* no flags */
    put(w, 0, 1);  /* no YCbCr */
    put(w, 0, 2);  /* upsampling 1 */
    put(w, 1, 2);  /* groups of 256 */
    put(w, 0, 2);  /* one pass */
    put(w, 0, 1);  /* no crop */
    put(w, 0, 2);  /* replace */
    put(w, 1, 1);  /* last frame */
    put(w, 0, 2);  /* no name */
    put(w, 0, 1);  /* filters not default */
    put(w, 0, 1);  /* no gaborish */
    put(w, 0, 2);  /* no edge-preserving filter */
    put(w, 0, 2);  /* no extensions */
    put(w, 0, 2);  /* no extensions */
}

/* Stream header: global tree, default weighted predictor, and the palette
 * transform when `pal` is set. */
static void put_stream_header(wr *w, const palette *pal) {
    put(w, 1, 1);
    put(w, 1, 1);
    if (!pal) {
        put(w, 0, 2); /* no transforms */
        return;
    }
    put(w, 1, 2); /* one transform */
    put(w, 1, 2); /* palette */
    put(w, 0, 2); /* first channel: 0 */
    put(w, 0, 3);
    put(w, 0, 2); /* one channel */
    if (pal->colours < 256) {
        put(w, 0, 2);
        put(w, pal->colours, 8);
    } else if (pal->colours < 1280) {
        put(w, 1, 2);
        put(w, pal->colours - 256, 10);
    } else if (pal->colours < 5376) {
        put(w, 2, 2);
        put(w, pal->colours - 1280, 12);
    } else {
        put(w, 3, 2);
        put(w, pal->colours - 5376, 16);
    }
    put(w, 0, 2); /* no delta entries */
    put(w, 0, 4); /* predictor: zero */
}

/* The global section up to the pixels of a single-group image. */
/* The tree and its code: one leaf with the gradient predictor, offset 0 and
 * multiplier 1 << shift. */
static void put_tree(wr *w, unsigned shift) {
    const unsigned top = shift > 5 ? shift : 5;
    const unsigned width = log2_floor(top) + 1; /* bits per listed symbol */
    const int extra = shift != 0 && shift != 5; /* a third symbol */
    put(w, 0, 1);  /* no LZ77 */
    put(w, 1, 1);  /* simple context map */
    put(w, 0, 2);  /* all cluster 0 */
    put(w, 1, 1);  /* prefix codes */
    put(w, 4, 4);  /* split exponent */
    put(w, 0, 3);  /* msb */
    put(w, 0, 3);  /* lsb */
    put_alphabet_size(w, top + 1);
    put(w, 1, 2);  /* simple code */
    put(w, extra ? 2u : 1u, 2); /* number of symbols - 1 */
    put(w, 0, width);
    put(w, 5, width);
    if (extra) put(w, shift, width);
    /* property 0 (a leaf), then predictor 5, offset 0, log2 multiplier and
     * multiplier bits 0. With three symbols, 0 has the one-bit code and the
     * other two are 10 and 11 in ascending order. */
    put(w, 0, 1);
    if (!extra) {
        put(w, 1, 1); /* 5 */
        put(w, 0, 1); /* offset */
        put(w, shift == 5 ? 1u : 0u, 1);
    } else {
        put(w, shift < 5 ? 3u : 1u, 2); /* 5 */
        put(w, 0, 1);                   /* offset */
        put(w, shift < 5 ? 1u : 3u, 2); /* the shift */
    }
    put(w, 0, 1); /* multiplier bits */
}

static void put_global(wr *w, const palette *pal, unsigned shift,
                       const huff *h) {
    put(w, 1, 1); /* default LF dequantisation */
    put(w, 1, 1); /* global tree */
    put_tree(w, pal ? 0 : shift);
    /* code for the residuals */
    put(w, 1, 1);  /* LZ77 */
    put(w, 0, 2);  /* first run token: 224 */
    put(w, 0, 2);  /* shortest copy: 3 */
    put(w, 4, 4);  /* length config (4, 0, 0) */
    put(w, 0, 3);
    put(w, 0, 3);
    put(w, 1, 1);  /* simple context map: clusters 0 (values), 1 (distances) */
    put(w, 1, 2);
    put(w, 0, 1);
    put(w, 1, 1);
    put(w, 1, 1);  /* prefix codes */
    put(w, 4, 4);  /* values (4, 2, 0) */
    put(w, 2, 3);
    put(w, 0, 2);
    put(w, 4, 4);  /* distances (4, 0, 0) */
    put(w, 0, 3);
    put(w, 0, 3);
    put_alphabet_size(w, h->alphabet);
    put_alphabet_size(w, 2);
    put_prefix_code(w, h);
    put(w, 1, 2);  /* distances: simple code */
    put(w, 0, 2);  /* one symbol */
    put(w, 1, 1);  /* symbol 1: the previous value */
    put_stream_header(w, pal);
}

static void put_toc_size(wr *w, uint32_t v) {
    if (v < 1024) {
        put(w, 0, 2);
        put(w, v, 10);
    } else if (v < 17408) {
        put(w, 1, 2);
        put(w, v - 1024, 14);
    } else if (v < 4211712) {
        put(w, 2, 2);
        put(w, v - 17408, 22);
    } else {
        put(w, 3, 2);
        put(w, v - 4211712, 30);
    }
}

/* ---- frame ---- */

typedef struct {
    const uint16_t *src; /* as in tile */
    const float *wide;
    nanojpxl_sample_type type;
    size_t stride;
    uint32_t width, height, nx, ny, lf_groups;
    unsigned shift; /* of all samples; not used with a palette */
} frame;

static tile group_tile(const frame *f, uint32_t g, const palette *pal) {
    const uint32_t x0 = (g % f->nx) * GROUP, y0 = (g / f->nx) * GROUP;
    tile t;
    t.src = f->src ? f->src + (size_t)y0 * f->stride + x0 : NULL;
    t.wide = f->wide ? f->wide + (size_t)y0 * f->stride + x0 : NULL;
    t.stride = f->stride;
    t.w = f->width - x0 < GROUP ? f->width - x0 : GROUP;
    t.h = f->height - y0 < GROUP ? f->height - y0 : GROUP;
    t.pal = pal;
    t.shift = pal ? 0 : f->shift;
    return t;
}

/* Section of group g in a multi-group frame. */
static void put_group(wr *w, const frame *f, uint32_t g, const palette *pal,
                      const huff *h) {
    const tile t = group_tile(f, g, pal);
    put_stream_header(w, NULL);
    code_tile(&t, NULL, w, h);
    pad(w);
}

static void put_global_section(wr *w, const frame *f, const palette *pal,
                               const huff *h) {
    put_global(w, pal, f->shift, h);
    if (pal) code_table(pal, NULL, w, h);
    if (f->nx * f->ny == 1) {
        const tile t = group_tile(f, 0, pal);
        code_tile(&t, NULL, w, h);
    }
    pad(w);
}

/* Raw bits that follow a token. */
static uint32_t extra_bits(uint32_t token) {
    if (token < 16) return 0;
    if (token < LZ_SYMBOL) return (token - 16) / 4 + 2;
    return token - LZ_SYMBOL < 16 ? 0 : token - LZ_SYMBOL - 12;
}

/* The code of the image: count every symbol once. */
static void build_code(const frame *f, const palette *pal, uint32_t *count,
                       huff *h) {
    const uint32_t groups = f->nx * f->ny;
    uint32_t g, i;
    for (i = 0; i < NSYM; ++i) count[i] = 0;
    if (pal) code_table(pal, count, NULL, NULL);
    for (g = 0; g < groups; ++g) {
        const tile t = group_tile(f, g, pal);
        code_tile(&t, count, NULL, NULL);
    }
    huff_build(h, count);
}

/* Size in bits of the codestream, without writing it. */
static uint64_t codestream_bits(const frame *f, const palette *pal,
                                const uint32_t *count, const huff *h) {
    const uint32_t groups = f->nx * f->ny;
    uint64_t sections = 0;
    uint32_t global, g, i;
    wr w, size;

    wr_init(&w, NULL, 0);
    put_headers(&w, f->width, f->height, f->type);
    put(&w, 0, 1);
    pad(&w);
    wr_init(&size, NULL, 0);
    put_global(&size, pal, f->shift, h);
    if (groups == 1) { /* the one section holds every symbol */
        for (i = 0; i < NSYM; ++i)
            size.bits += (uint64_t)count[i] * (h->len[i] + extra_bits(i));
    } else if (pal) {
        code_table(pal, NULL, &size, h);
    }
    pad(&size);
    global = (uint32_t)(size.bits / 8);
    put_toc_size(&w, global);
    if (groups > 1) {
        for (i = 0; i < f->lf_groups + 1; ++i) put_toc_size(&w, 0);
        for (g = 0; g < groups; ++g) {
            wr section;
            wr_init(&section, NULL, 0);
            put_group(&section, f, g, pal, h);
            put_toc_size(&w, (uint32_t)(section.bits / 8));
            sections += section.bits;
        }
    }
    pad(&w);
    return w.bits + (uint64_t)global * 8u + sections;
}

/* Section g of the frame: the global one, or group g - 1. */
static void put_section(wr *w, const frame *f, uint32_t g, const palette *pal,
                        const huff *h) {
    if (g == 0)
        put_global_section(w, f, pal, h);
    else
        put_group(w, f, g - 1, pal, h);
}

/* Write the codestream into out[0, cap) and return its size, or 0 when it does
 * not fit.
 *
 * The table of contents comes first but holds the section sizes. The sections
 * are written once, behind the room the largest table could take, and then
 * moved down. When that room is not there, they are measured first. */
static uint64_t put_codestream(uint8_t *out, size_t cap, const frame *f,
                               const palette *pal, const huff *h) {
    const uint32_t groups = f->nx * f->ny;
    const uint32_t sections = groups > 1 ? groups + 1 : 1;
    const uint32_t entries = groups > 1 ? sections + f->lf_groups + 1 : 1;
    uint32_t g, i;
    size_t room, start, total = 0;
    int direct;
    wr w;

    wr_init(&w, out, cap);
    put_headers(&w, f->width, f->height, f->type);
    put(&w, 0, 1); /* TOC not permuted */
    pad(&w);
    room = (size_t)(w.bits / 8) + (size_t)entries * 4u;
    direct = room <= cap;

    for (g = 0; g < sections; ++g) {
        size_t bytes;
        wr section;
        if (direct) {
            wr_init(&section, out + room + total, cap - room - total);
            put_section(&section, f, g, pal, h);
            flush(&section);
            bytes = (size_t)(section.bits / 8);
            if (bytes > section.cap) direct = 0;
        }
        if (!direct) {
            wr_init(&section, NULL, 0);
            put_section(&section, f, g, pal, h);
            bytes = (size_t)(section.bits / 8);
        }
        total += bytes;
        put_toc_size(&w, (uint32_t)bytes);
        if (g == 0 && groups > 1)
            for (i = 0; i < f->lf_groups + 1; ++i) put_toc_size(&w, 0);
    }
    pad(&w);
    flush(&w);
    start = (size_t)(w.bits / 8); /* where the sections belong, <= room */
    if (start > cap || total > cap - start) return 0;
    if (direct) {
        nj_memmove(out + start, out + room, total);
    } else {
        size_t at = start;
        for (g = 0; g < sections; ++g) {
            wr section;
            wr_init(&section, out + at, cap - at);
            put_section(&section, f, g, pal, h);
            flush(&section);
            at += (size_t)(section.bits / 8);
        }
    }
    return (uint64_t)start + total;
}

static const uint8_t file_head[41] = {
    0,    0,    0,    0x0c, 'J',  'X',  'L',  ' ',  0x0d, 0x0a, 0x87, 0x0a,
    0,    0,    0,    0x14, 'f',  't',  'y',  'p',  'j',  'x',  'l',  ' ',
    0,    0,    0,    0,    'j',  'x',  'l',  ' ',
    0,    0,    0,    0x09, 'j',  'x',  'l',  'l',  10};

size_t nanojpxl_encode_bound(uint32_t width, uint32_t height) {
    size_t n;
    if (!nj_size_mul(width, height, &n) || n > (SIZE_MAX - 65536) / 8) return 0;
    /* a value costs at most 15 + 15 bits; the rest is headers and TOC */
    return 4096 + n * 4;
}

size_t nanojpxl_encode_bound_float32(uint32_t width, uint32_t height) {
    size_t n;
    if (!nj_size_mul(width, height, &n) || n > (SIZE_MAX - 65536) / 8) return 0;
    /* a value costs at most 15 + 29 bits */
    return 4096 + n * 6;
}

/* The number of low zero bits all samples share, at most 15: the largest a
 * three-symbol tree code writes directly. */
static unsigned common_shift(const uint16_t *src, const float *wide,
                             size_t stride, uint32_t width, uint32_t height) {
    uint32_t x, y, all = 0;
    unsigned shift = 0;
    for (y = 0; y < height; ++y) {
        if (wide) {
            for (x = 0; x < width; ++x) {
                uint32_t v;
                nj_memcpy(&v, wide + (size_t)y * stride + x, 4);
                all |= v;
            }
        } else {
            for (x = 0; x < width; ++x) all |= src[(size_t)y * stride + x];
        }
        if (all & 1u) return 0;
    }
    if (!all) return 0;
    while (shift < 15 && !(all >> shift & 1u)) ++shift;
    return shift;
}

/* One of src and wide is NULL. */
static nanojpxl_result encode(void *dst, size_t dst_capacity, size_t *dst_size,
                              const uint16_t *src, const float *wide,
                              nanojpxl_sample_type type, uint32_t width,
                              uint32_t height, size_t stride) {
    palette pal;
    const palette *use = NULL;
    frame f;
    uint32_t count[NSYM];
    huff h;
    uint32_t i;
    size_t head, total;

    if (!dst || !dst_size || (!src && !wide) || !width || !height || stride < width ||
        width > (1u << 18) || height > (1u << 18) ||
        (uint64_t)width * height > (1u << 28))
        return NANOJPXL_ERROR_INVALID_ARGUMENT;
    f.src = src;
    f.wide = wide;
    f.type = type;
    f.stride = stride;
    f.shift = common_shift(src, wide, stride, width, height);
    f.width = width;
    f.height = height;
    f.nx = (width + GROUP - 1) / GROUP;
    f.ny = (height + GROUP - 1) / GROUP;
    f.lf_groups = ((width + 7) / 8 + GROUP - 1) / GROUP *
                  (((height + 7) / 8 + GROUP - 1) / GROUP);
    if (f.nx * f.ny > 65536u - 2u - f.lf_groups)
        return NANOJPXL_ERROR_UNSUPPORTED;

    head = sizeof(file_head) + 8;
    if (dst_capacity < head) return NANOJPXL_ERROR_DST_TOO_SMALL;

    /* Try the palette when the table is small against the image. */
    build_code(&f, NULL, count, &h);
    if (src) palette_build(&pal, src, stride, width, height);
    if (src && pal.colours <= MAX_COLOURS &&
        (uint64_t)pal.colours * 4 <= (uint64_t)width * height) {
        const uint64_t plain = codestream_bits(&f, NULL, count, &h);
        uint32_t ranked_count[NSYM];
        huff ranked;
        build_code(&f, &pal, ranked_count, &ranked);
        if (codestream_bits(&f, &pal, ranked_count, &ranked) < plain) {
            use = &pal;
            h = ranked;
        }
    }

    total = (size_t)put_codestream((uint8_t *)dst + head, dst_capacity - head,
                                   &f, use, &h);
    if (!total || total > 0xfffffff0u) return NANOJPXL_ERROR_DST_TOO_SMALL;
    nj_memcpy(dst, file_head, sizeof(file_head));
    for (i = 0; i < 4; ++i)
        ((uint8_t *)dst)[sizeof(file_head) + i] =
            (uint8_t)((total + 8) >> (24 - 8 * i));
    nj_memcpy((uint8_t *)dst + sizeof(file_head) + 4, "jxlc", 4);
    *dst_size = head + total;
    return NANOJPXL_OK;
}

nanojpxl_result nanojpxl_encode_gray16(void *dst, size_t dst_capacity,
                                        size_t *dst_size, const uint16_t *src,
                                        uint32_t width, uint32_t height,
                                        size_t stride) {
    return encode(dst, dst_capacity, dst_size, src, NULL, NANOJPXL_UINT16,
                  width, height, stride);
}

nanojpxl_result nanojpxl_encode_float16(void *dst, size_t dst_capacity,
                                        size_t *dst_size, const uint16_t *src,
                                        uint32_t width, uint32_t height,
                                        size_t stride) {
    return encode(dst, dst_capacity, dst_size, src, NULL, NANOJPXL_FLOAT16,
                  width, height, stride);
}

nanojpxl_result nanojpxl_encode_float32(void *dst, size_t dst_capacity,
                                        size_t *dst_size, const float *src,
                                        uint32_t width, uint32_t height,
                                        size_t stride) {
    return encode(dst, dst_capacity, dst_size, NULL, src, NANOJPXL_FLOAT32,
                  width, height, stride);
}
