/*
 * TinyEXR - PIZ codec (wavelet + Huffman + range LUT).
 *
 * Pure-C11 port of OpenEXR's PIZ decoder (wav2 inverse lifting, canonical
 * Huffman with RLE, and the bitmap range LUT). Large tables are heap-allocated
 * to keep stack usage small and thread-safe.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_internal.h"
#include "exr_safec_helpers.h"
#include <limits.h>

#define PIZ_BITMAP_SIZE 8192
#define PIZ_USHORT_RANGE 65536
#define PIZ_HUF_ENCSIZE (PIZ_USHORT_RANGE + 1) /* 65537 */

#define HUF_DECBITS 14
#define HUF_DECSIZE (1 << HUF_DECBITS)
#define HUF_DECMASK (HUF_DECSIZE - 1)
#if defined(__GNUC__) && !defined(__clang__)
#define PIZ_OPT_O3 __attribute__((optimize("O3")))
#else
#define PIZ_OPT_O3
#endif
#define SHORT_ZEROCODE_RUN 59
#define LONG_ZEROCODE_RUN 63
#define SHORTEST_LONG_RUN (2 + LONG_ZEROCODE_RUN - SHORT_ZEROCODE_RUN)

typedef struct {
    uint32_t offset, count; /* range in long_storage */
} HufDec;

typedef struct {
    size_t offset, width, height, lanes, row_samples, samples, emitted;
    int sampling;
} PizChan;

typedef struct {
    int64_t *_Owned _Nullable __bidi_indexable hcode;
    uint8_t *_Owned _Nullable __bidi_indexable lengths;
    uint32_t *_Owned _Nullable __bidi_indexable symbols;
    size_t symbols_capacity;
    uint32_t *_Owned _Nullable __bidi_indexable fast;
    HufDec *_Owned _Nullable __bidi_indexable longdec;
    uint32_t *_Owned _Nullable __bidi_indexable counts;
    uint32_t *_Owned _Nullable __bidi_indexable long_storage;
    size_t long_capacity;
    uint32_t *_Owned _Nullable __bidi_indexable ids;
    size_t ids_capacity;
} PizHuffman;

typedef struct exr_piz_workspace {
    PizHuffman huffman;
    uint16_t *_Owned _Nullable __bidi_indexable rev_lut;
    uint16_t *_Owned _Nullable __bidi_indexable tmp;
    size_t tmp_capacity;
    PizChan *_Owned _Nullable __bidi_indexable channels;
    size_t channels_capacity;
    uint8_t *_Owned _Nullable __bidi_indexable bitmap;
    uint16_t bitmap_max;
    int bitmap_valid;
} PizHufWorkspace;

/* The allocator promises suitably aligned storage. Keep byte-to-element
 * conversions here and expose the checked element count to the caller. */
#define PIZ_ALLOCATOR(type, name) \
    __unsafe static type *_Owned _Nullable __counted_by(n) \
    piz_alloc_##name(const exr_allocator *a, size_t n, int clear) { \
        size_t bytes; \
        if (exr_mul_ovf(n, sizeof(type), &bytes)) return NULL; \
        type *p = (type *)(clear ? exr_calloc(a, n, sizeof(type)) : exr_malloc(a, bytes)); \
        __unsafe { return __unsafe_forge_bidi_indexable(type *, p, bytes); } \
    }
PIZ_ALLOCATOR(uint16_t, u16)
PIZ_ALLOCATOR(uint32_t, u32)
PIZ_ALLOCATOR(int64_t, i64)
PIZ_ALLOCATOR(int, int)
PIZ_ALLOCATOR(HufDec, dec)
PIZ_ALLOCATOR(PizChan, chan)
#undef PIZ_ALLOCATOR

/* Safe C does not infer the empty aggregate after the individual field moves. */
__unsafe static void piz_huffman_release(const exr_allocator *a, PizHuffman *_Empties h) {
    exr_safec_free(a, _Take(h->long_storage));
    exr_safec_free(a, _Take(h->ids));
    exr_safec_free(a, _Take(h->counts));
    exr_safec_free(a, _Take(h->longdec));
    exr_safec_free(a, _Take(h->fast));
    exr_safec_free(a, _Take(h->hcode));
    exr_safec_free(a, _Take(h->lengths));
    exr_safec_free(a, _Take(h->symbols));
}

__unsafe static void piz_workspace_release(const exr_allocator *a, PizHufWorkspace *_Empties w) {
    piz_huffman_release(a, &w->huffman);
    exr_safec_free(a, _Take(w->channels));
    exr_safec_free(a, _Take(w->tmp));
    exr_safec_free(a, _Take(w->rev_lut));
    exr_safec_free(a, _Take(w->bitmap));
}

__unsafe void exr_piz_context_free(exr_context *ctx) {
    if (!ctx || !ctx->piz_state) return;
    PizHufWorkspace *_Owned w = ctx->piz_state;
    const exr_allocator *a = exr_context_allocator(ctx);
    ctx->piz_state = NULL;
    piz_workspace_release(a, w);
    exr_safec_free(a, w);
}

/* A serial reader can reuse its scratch. Reader workers use private scratch
 * since they share the public context. */
static int piz_use_cached_workspace(exr_context *_Nullable ctx) {
    return ctx != NULL && exr_get_num_threads() <= 1;
}

__unsafe static PizHufWorkspace *_Nullable piz_cached_workspace(exr_context *ctx) {
    if (!ctx->piz_state) {
        const exr_allocator *a = exr_context_allocator(ctx);
        PizHufWorkspace *w = (PizHufWorkspace *)exr_malloc(a, sizeof(*w));
        if (!w) return NULL;
        *w = (PizHufWorkspace){0};
        ctx->piz_state = w;
    }
    return ctx->piz_state;
}

/* ---- range LUT ------------------------------------------------------------ */

static PIZ_OPT_O3 uint16_t reverse_lut_from_bitmap(const uint8_t *__counted_by(PIZ_BITMAP_SIZE) bitmap,
    uint16_t *__counted_by(PIZ_USHORT_RANGE) lut) {
    int k = 1, i;
    lut[0] = 0;
    for (i = 0; i < PIZ_BITMAP_SIZE; ++i) {
        unsigned bits = bitmap[i];
        if (i == 0) bits &= ~1u; /* value zero is always emitted above */
        while (bits != 0) {
#if defined(__GNUC__) || defined(__clang__)
            unsigned bit = (unsigned)__builtin_ctz(bits);
#else
            unsigned bit = 0;
            while (((bits >> bit) & 1u) == 0) ++bit;
#endif
            lut[k++] = (uint16_t)((i << 3) + (int)bit);
            bits &= bits - 1u;
        }
    }
    {
        uint16_t n = (uint16_t)(k - 1);
        while (k < PIZ_USHORT_RANGE) lut[k++] = 0;
        return n;
    }
}

static PIZ_OPT_O3 void apply_lut(
    const uint16_t *__counted_by(PIZ_USHORT_RANGE) lut,
    uint16_t *__counted_by(n) data, size_t n) {
    for (size_t i = 0; i < n; ++i) data[i] = lut[data[i]];
}

/* ---- inverse wavelet (faithful port of OpenEXR wdec14/wdec16/wav2Decode) -- */

#define WAV_NBITS 16
#define WAV_A_OFFSET (1 << (WAV_NBITS - 1))
#define WAV_MOD_MASK ((1 << WAV_NBITS) - 1)

static void wdec14(uint16_t l, uint16_t h, uint16_t *a, uint16_t *b) {
    int hi = (int16_t)h;
    int ai = (int16_t)l + (hi & 1) + (hi >> 1);
    *a = (uint16_t)ai;
    *b = (uint16_t)(ai - hi);
}

static void wdec16(uint16_t l, uint16_t h, uint16_t *a, uint16_t *b) {
    int m = l, d = h;
    int bb = (m - (d >> 1)) & WAV_MOD_MASK;
    int aa = (d + bb - WAV_A_OFFSET) & WAV_MOD_MASK;
    *b = (uint16_t)bb;
    *a = (uint16_t)aa;
}

static void wdec16_4(uint16_t *px, uint16_t *p01, uint16_t *p10,
                     uint16_t *p11) {
    int a0, b0, a1, b1;
    int x0 = (int)*px;
    int x1 = (int)*p01;
    int y0 = (int)*p10;
    int y1 = (int)*p11;

    b0 = (x0 - (y0 >> 1)) & WAV_MOD_MASK;
    a0 = (y0 + b0 - WAV_A_OFFSET) & WAV_MOD_MASK;
    b1 = (x1 - (y1 >> 1)) & WAV_MOD_MASK;
    a1 = (y1 + b1 - WAV_A_OFFSET) & WAV_MOD_MASK;
    x0 = (a0 - (a1 >> 1)) & WAV_MOD_MASK;
    x1 = (a1 + x0 - WAV_A_OFFSET) & WAV_MOD_MASK;
    y0 = (b0 - (b1 >> 1)) & WAV_MOD_MASK;
    y1 = (b1 + y0 - WAV_A_OFFSET) & WAV_MOD_MASK;

    *px = (uint16_t)x1;
    *p01 = (uint16_t)x0;
    *p10 = (uint16_t)y1;
    *p11 = (uint16_t)y0;
}

static void wdec14_4(uint16_t *px, uint16_t *p01, uint16_t *p10,
                     uint16_t *p11) {
    int ai = (int)(int16_t)*px;
    int bi = (int)(int16_t)*p10;
    int ci = (int)(int16_t)*p01;
    int di = (int)(int16_t)*p11;
    int i00 = ai + (bi & 1) + (bi >> 1);
    int i10 = i00 - bi;
    int i01 = ci + (di & 1) + (di >> 1);
    int i11 = i01 - di;

    ai = i00 + (i01 & 1) + (i01 >> 1);
    bi = ai - i01;
    ci = i10 + (i11 & 1) + (i11 >> 1);
    di = ci - i11;
    *px = (uint16_t)ai;
    *p01 = (uint16_t)bi;
    *p10 = (uint16_t)ci;
    *p11 = (uint16_t)di;
}

static PIZ_OPT_O3 void wav2_decode(uint16_t *__counted_by(count) in, size_t count,
    size_t nx, size_t ox, size_t ny, size_t oy, uint16_t mx) {
    (void)count;
    int w14 = (mx < (1 << 14));
    size_t n = (nx > ny) ? ny : nx;
    size_t p = 1, p2;
    uint16_t i00;

    while (p <= n / 2) p <<= 1;
    p2 = p;
    p >>= 1;

    while (p >= 1) {
        size_t y, x;
        size_t oy1 = oy * p, ox1 = ox * p;
        for (y = 0; y <= ny - p2; y += p2) {
            for (x = 0; x <= nx - p2; x += p2) {
                uint16_t *px = in + y * oy + x * ox;
                uint16_t *p01 = px + ox1, *p10 = px + oy1, *p11 = p10 + ox1;
                if (w14) {
                    wdec14_4(px, p01, p10, p11);
                } else {
                    wdec16_4(px, p01, p10, p11);
                }
            }
            if (nx & p) {
                uint16_t *px = in + y * oy + x * ox;
                uint16_t *p10 = px + oy1;
                if (w14)
                    wdec14(*px, *p10, &i00, p10);
                else
                    wdec16(*px, *p10, &i00, p10);
                *px = i00;
            }
        }
        if (ny & p) {
            for (x = 0; x <= nx - p2; x += p2) {
                uint16_t *px = in + y * oy + x * ox;
                uint16_t *p01 = px + ox1;
                if (w14)
                    wdec14(*px, *p01, &i00, p01);
                else
                    wdec16(*px, *p01, &i00, p01);
                *px = i00;
            }
        }
        p2 = p;
        p >>= 1;
    }
}

/* ---- Huffman -------------------------------------------------------------- */

typedef struct {
    size_t pos;
    uint64_t bits;
    int available;
} piz_reader;

static void hgetchar(piz_reader *r, const uint8_t *__counted_by(size) data, size_t size) {
    (void)size;
    r->bits = (r->bits << 8) | data[r->pos++];
    r->available += 8;
}

static void hrefill(piz_reader *r, const uint8_t *__counted_by(size) data, size_t size) {
    while (r->available <= 48 && r->pos < size) hgetchar(r, data, size);
}

static uint64_t hgetbits(piz_reader *r, const uint8_t *__counted_by(size) data,
                         size_t size, int count) {
    while (r->available < count) hgetchar(r, data, size);
    r->available -= count;
    return (r->bits >> r->available) & ((UINT64_C(1) << count) - 1u);
}

/* Only hcode[im..iM] can be non-zero (symbols outside that span have length 0);
 * the length-0 count n[0] is never used, so collecting non-zero symbols while
 * unpacking avoids walking all 65537 slots again during table construction. */
static void canonical_code_table(
    const uint8_t *__counted_by(count) lengths, int64_t *__counted_by(count) hcode,
    size_t count, const uint32_t *__counted_by(symbol_count) symbols, size_t symbol_count) {
    (void)count;
    int64_t n[59];
    size_t j;
    int i;
    int64_t c = 0;
    for (i = 0; i <= 58; ++i) n[i] = 0;
    for (j = 0; j < symbol_count; ++j)
        n[lengths[symbols[j]]]++;
    for (i = 58; i > 0; --i) {
        int64_t nc = ((c + n[i]) >> 1);
        n[i] = c;
        c = nc;
    }
    for (j = 0; j < symbol_count; ++j) {
        int symbol = (int)symbols[j];
        int l = (int)lengths[symbol];
        hcode[symbol] = l | (n[l]++ << 6);
    }
}

static void canonical_code_table64(int64_t *__counted_by(iM + 1) hcode, int im, int iM) {
    int64_t n[59];
    int i;
    int64_t c = 0;
    for (i = 0; i <= 58; ++i) n[i] = 0;
    for (i = im; i <= iM; ++i) n[hcode[i]]++;
    for (i = 58; i > 0; --i) {
        int64_t nc = ((c + n[i]) >> 1);
        n[i] = c;
        c = nc;
    }
    for (i = im; i <= iM; ++i) {
        int l = (int)hcode[i];
        if (l > 0) hcode[i] = l | (n[l]++ << 6);
    }
}

static int unpack_enc_table(
    const uint8_t *__counted_by(size) data, size_t size, size_t *bytes_read,
    int im, int iM, uint8_t *__counted_by(iM + 1) lengths,
    int64_t *__counted_by(iM + 1) hcode,
    uint32_t *__counted_by(symbols_capacity) symbols, size_t symbols_capacity,
    size_t *symbol_count) {
    piz_reader r = {0};
    size_t n_symbols = 0;
    memset(lengths + im, 0, (size_t)(iM - im + 1));
    for (; im <= iM; im++) {
        int64_t l;
        if (r.available < 6 && r.pos == size) return 0;
        l = (int64_t)hgetbits(&r, data, size, 6);
        if (l == (int64_t)LONG_ZEROCODE_RUN) {
            int zerun;
            if (r.available < 8 && r.pos == size) return 0;
            zerun = (int)hgetbits(&r, data, size, 8) + SHORTEST_LONG_RUN;
            if (im + zerun > iM + 1) return 0;
            im += zerun - 1;
        } else if (l >= (int64_t)SHORT_ZEROCODE_RUN) {
            int zerun = (int)(l - SHORT_ZEROCODE_RUN + 2);
            if (im + zerun > iM + 1) return 0;
            im += zerun - 1;
        } else {
            if (l != 0) {
                if (n_symbols >= symbols_capacity) return 0;
                symbols[n_symbols++] = (uint32_t)im;
            }
            lengths[im] = (uint8_t)l;
        }
    }
    *bytes_read = r.pos;
    *symbol_count = n_symbols;
    canonical_code_table(lengths, hcode, (size_t)iM + 1, symbols, n_symbols);
    return 1;
}

static int build_dec_table(const exr_allocator *a, PizHuffman *w, size_t symbol_count) {
    const uint32_t *symbols = w->symbols;
    const int64_t *hcode = w->hcode;
    uint32_t *fast = w->fast, *counts = w->counts;
    HufDec *longdec = w->longdec;
    if (!symbols || !hcode || !fast || !counts || !longdec) return 0;
    size_t total_long = 0;
    size_t j;
    int i;

    memset(counts, 0, HUF_DECSIZE * sizeof(*counts));
    memset(fast, 0, HUF_DECSIZE * sizeof(*fast));
    memset(longdec, 0, HUF_DECSIZE * sizeof(*longdec));
    for (j = 0; j < symbol_count; ++j) {
        i = (int)symbols[j];
        uint64_t code_val = ((uint64_t)hcode[i]) >> 6;
        int l = (int)(hcode[i] & 63);
        if (l == 0) continue;
        if (code_val >> l) return 0;
        if (l > HUF_DECBITS) {
            size_t base = (size_t)(code_val >> (l - HUF_DECBITS));
            if (fast[base]) return 0;
            counts[base]++;
        } else {
            size_t base = (size_t)(code_val << (HUF_DECBITS - l));
            size_t fill = (size_t)1u << (HUF_DECBITS - l), k;
            for (k = 0; k < fill; ++k) {
                if (counts[base + k] != 0 || fast[base + k]) {
                    return 0;
                }
                fast[base + k] = ((uint32_t)i << 6) | (uint32_t)l;
            }
        }
    }
    for (i = 0; i < HUF_DECSIZE; ++i) total_long += counts[i];
    if (total_long == 0) return 1;
    if (total_long > w->long_capacity) {
        uint32_t *_Owned _Nullable storage = piz_alloc_u32(a, total_long, 0);
        if (!storage) return -1;
        exr_safec_free(a, _Take(w->long_storage));
        w->long_storage = storage;
        w->long_capacity = total_long;
    }
    uint32_t *storage = w->long_storage;
    if (!storage) return 0;
    size_t offset = 0;
    for (i = 0; i < HUF_DECSIZE; ++i) {
        longdec[i].offset = (uint32_t)offset;
        longdec[i].count = counts[i];
        offset += counts[i];
        counts[i] = 0;
    }
    for (j = 0; j < symbol_count; ++j) {
        int sym = (int)symbols[j];
        uint64_t code_val = ((uint64_t)hcode[sym]) >> 6;
        int l = (int)(hcode[sym] & 63);
        if (l > HUF_DECBITS) {
            size_t base = (size_t)(code_val >> (l - HUF_DECBITS));
            storage[longdec[base].offset + counts[base]++] = (uint32_t)sym;
        }
    }
    return 1;
}

static int get_code(int po, int rlc, piz_reader *r,
    const uint8_t *__counted_by(size) data, size_t size, uint16_t *__counted_by(n) out, size_t n, size_t *pos) {
    if (po == rlc) {
        if (r->available < 8) {
            if (r->pos == size) return 0;
            hgetchar(r, data, size);
        }
        r->available -= 8;
        size_t count = (size_t)((r->bits >> r->available) & 0xffu);
        if (*pos == 0 || n - *pos < count) return 0;
        uint16_t sample = out[*pos - 1];
        while (count-- > 0) out[(*pos)++] = sample;
    } else if (*pos < n) {
        out[(*pos)++] = (uint16_t)po;
    } else {
        return 0;
    }
    return 1;
}

static uint64_t piz_read64be(const uint8_t *__counted_by(8) p) {
    return ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) |
           ((uint64_t)p[2] << 40) | ((uint64_t)p[3] << 32) |
           ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) |
           ((uint64_t)p[6] << 8) | (uint64_t)p[7];
}

/* Decode the Huffman stream with the 14-bit table. `buf` holds the next bits
 * left-aligned, `cnt` of them valid; while 8 source bytes remain a refill is
 * one load (libdeflate's branchless refill: bits past `cnt` are real source
 * bits that a later refill ORs in again), then byte by byte with zeros past
 * the end. Only a stream that ends exactly at nbits counts: on 0 the caller's
 * general decoder decides, so any doubt (a long code past the buffer, an
 * overrun) just returns 0. */
static PIZ_OPT_O3 int piz_fast_huf_decode(
    const uint8_t *__counted_by(src_len) src, size_t src_len, int nbits,
    const uint32_t *__counted_by(HUF_DECSIZE) fast,
    const uint32_t *__counted_by(symbol_count) ids, size_t symbol_count,
    const uint64_t *__counted_by(59) ljbase, const uint64_t *__counted_by(59) ljoffset,
    const int64_t *__counted_by(PIZ_HUF_ENCSIZE) hcode,
    int max_len, uint32_t rlc,
    uint16_t *__counted_by(dst_len) dst, size_t dst_len) {
    uint64_t buf = 0;
    unsigned cnt = 0;
    size_t pos = 0, out = 0;

#define PIZ_REFILL()                                                          \
    do {                                                                      \
        if (src_len >= 8 && pos <= src_len - 8) {                             \
            buf |= piz_read64be(src + pos) >> cnt;                            \
            pos += (63 - cnt) >> 3;                                           \
            cnt |= 56;                                                        \
        } else {                                                              \
            while (cnt <= 56) {                                               \
                buf |= (uint64_t)(pos < src_len ? src[pos] : 0) << (56 - cnt); \
                pos++;                                                        \
                cnt += 8;                                                     \
            }                                                                 \
        }                                                                     \
    } while (0)

    while (out < dst_len) {
        int k;
        PIZ_REFILL();
        /* >= 56 bits: two symbols of the table (14 bits) with run counts */
        for (k = 0; k < 2 && out < dst_len; ++k) {
            uint32_t packed = fast[buf >> (64 - HUF_DECBITS)];
            uint32_t symbol;
            unsigned len;
            if (packed != 0) {
                len = packed & 63u;
                symbol = packed >> 6;
            } else {
                uint64_t id;
                int l = HUF_DECBITS + 1;
                if (k) break; /* a long code wants a full buffer */
                while (l <= max_len && buf < ljbase[l]) ++l;
                if (l > max_len || (unsigned)l > cnt) return 0;
                id = ljoffset[l] + (buf >> (64 - l));
                if (id >= symbol_count) return 0;
                symbol = ids[id];
                /* a damaged table need not be a prefix code: the bits must
                 * be exactly this symbol's code */
                if (symbol >= PIZ_HUF_ENCSIZE ||
                    hcode[symbol] != (int64_t)(((buf >> (64 - l)) << 6) | (uint64_t)l))
                    return 0;
                len = (unsigned)l;
            }
            buf <<= len;
            cnt -= len;
            if (symbol == rlc) {
                uint32_t count;
                if (cnt < 8) PIZ_REFILL();
                count = (uint32_t)(buf >> 56);
                buf <<= 8;
                cnt -= 8;
                if (count == 0 || out == 0 || count > dst_len - out) return 0;
                while (count-- != 0) {
                    dst[out] = dst[out - 1];
                    ++out;
                }
            } else {
                if (symbol > UINT16_MAX) return 0;
                dst[out++] = (uint16_t)symbol;
            }
        }
    }
#undef PIZ_REFILL
    return nbits >= 0 && (uint64_t)pos * 8 - cnt == (uint64_t)nbits;
}

static int piz_build_fast_table(
    const int64_t *__counted_by(PIZ_HUF_ENCSIZE) hcode,
    const uint32_t *__counted_by(symbol_count) symbols, size_t symbol_count,
    uint32_t *__counted_by(HUF_DECSIZE) fast) {
    memset(fast, 0, sizeof(*fast) * HUF_DECSIZE);
    for (size_t j = 0; j < symbol_count; ++j) {
        int sym = (int)symbols[j];
        int len = (int)(hcode[sym] & 63);
        uint64_t code = (uint64_t)hcode[sym] >> 6;
        if (len <= 0) continue;
        if (code >> len) return 0;
        if (len <= HUF_DECBITS) {
            size_t base = (size_t)(code << (HUF_DECBITS - len));
            size_t fill = (size_t)1u << (HUF_DECBITS - len);
            for (size_t k = 0; k < fill; ++k) {
                if (fast[base + k] != 0) return 0;
                fast[base + k] = ((uint32_t)sym << 6) | (uint32_t)len;
            }
        }
    }
    return 1;
}

static PIZ_OPT_O3 int huf_uncompress(
    const exr_allocator *a, PizHuffman *w, const uint8_t *__counted_by(in_len) in,
    size_t in_len, uint16_t *__counted_by(out_len) out, size_t out_len) {
    uint32_t im_val, iM_val, nBits_val;
    int im, iM, nBits, rlc;
    size_t symbol_capacity, coded_bytes;
    size_t symbol_count = 0, table_bytes, out_pos = 0;
    const uint32_t *fast;
    const HufDec *longdec;
    uint64_t ljbase[59], ljoffset[59];
    uint32_t code_count[59], code_write[59], code_pos[59];
    int max_len = 0;

    if (out_len == 0) return in_len == 0;
    if (in_len < 20) return 0;
    im_val = exr_safec_rd_u32(in);
    iM_val = exr_safec_rd_u32(in + 4);
    nBits_val = exr_safec_rd_u32(in + 12);
    if (im_val >= PIZ_HUF_ENCSIZE || iM_val >= PIZ_HUF_ENCSIZE ||
        im_val > iM_val || nBits_val > INT_MAX || in_len - 20 > INT_MAX)
        return 0;
    im = (int)im_val;
    iM = (int)iM_val;
    nBits = (int)nBits_val;
    if (im < 0 || im >= PIZ_HUF_ENCSIZE || iM < 0 || iM >= PIZ_HUF_ENCSIZE ||
        im > iM)
        return 0;

    if (!w->hcode)
        w->hcode = piz_alloc_i64(a, PIZ_HUF_ENCSIZE, 0);
    if (!w->lengths)
        w->lengths = exr_safec_malloc_u8(a, PIZ_HUF_ENCSIZE);
    symbol_capacity = (size_t)(iM - im + 1);
    if (!w->symbols || w->symbols_capacity < symbol_capacity) {
        uint32_t *_Owned _Nullable p = piz_alloc_u32(a, symbol_capacity, 0);
        if (!p) return -1;
        exr_safec_free(a, _Take(w->symbols));
        w->symbols = p;
        w->symbols_capacity = symbol_capacity;
    }
    if (!w->fast)
        w->fast = piz_alloc_u32(a, HUF_DECSIZE, 0);
    if (!w->longdec)
        w->longdec = piz_alloc_dec(a, HUF_DECSIZE, 0);
    if (!w->counts)
        w->counts = piz_alloc_u32(a, HUF_DECSIZE, 0);
    if (!w->hcode || !w->lengths || !w->symbols || !w->fast ||
        !w->longdec || !w->counts) {
        return -1;
    }

    if (!unpack_enc_table(in + 20, in_len - 20, &table_bytes, im, iM, w->lengths, w->hcode,
                          w->symbols, w->symbols_capacity, &symbol_count))
        return 0;

    if (!w->ids || w->ids_capacity < symbol_count) {
        uint32_t *_Owned _Nullable p = piz_alloc_u32(a, symbol_capacity, 0);
        if (!p) return -1;
        exr_safec_free(a, _Take(w->ids));
        w->ids = p;
        w->ids_capacity = symbol_capacity;
    }

    memset(code_count, 0, sizeof(code_count));
    for (int l = 0; l <= 58; ++l) ljbase[l] = UINT64_MAX;
    for (size_t j = 0; j < symbol_count; ++j) {
        int sym = (int)w->symbols[j];
        int len = (int)(w->hcode[sym] & 63);
        uint64_t code = (uint64_t)w->hcode[sym] >> 6;
        ++code_count[len];
        if (len > max_len) max_len = len;
        if (code < ljbase[len]) ljbase[len] = code;
    }
    /* Kraft: the lengths of an intact table fit the code space, so every
     * canonical code is distinct. A damaged one may give two long symbols the
     * same code; then only the general decoder, which takes the first match
     * as OpenEXR does, may run. */
    int prefix_ok = 1;
    {
        uint64_t used = 0; /* of 2^58 */
        for (int l = 1; l <= 58 && prefix_ok; ++l) {
            uint64_t room = (((uint64_t)1 << 58) - used) >> (58 - l);
            if ((uint64_t)code_count[l] > room) prefix_ok = 0;
            else used += (uint64_t)code_count[l] << (58 - l);
        }
    }
    code_write[58] = 0;
    for (int l = 57; l >= 0; --l)
        code_write[l] = code_write[l + 1] + code_count[l + 1];
    memcpy(code_pos, code_write, sizeof(code_pos));
    for (size_t j = 0; j < symbol_count; ++j) {
        int sym = (int)w->symbols[j];
        int len = (int)(w->hcode[sym] & 63);
        w->ids[code_pos[len]++] = (uint32_t)sym;
    }
    for (int l = 0; l <= 58; ++l) {
        if (ljbase[l] != UINT64_MAX) {
            ljoffset[l] = (uint64_t)code_write[l] - ljbase[l];
            ljbase[l] <<= 64 - l;
        } else {
            ljbase[l] = UINT64_MAX;
            ljoffset[l] = 0;
        }
    }
    const uint8_t *payload = in + 20 + table_bytes;
    coded_bytes = (size_t)nBits / 8 + (nBits % 8 != 0);
    if (coded_bytes > in_len - 20 - table_bytes) return 0;
    if (nBits >= 128 && prefix_ok &&
        piz_build_fast_table(w->hcode, w->symbols, symbol_count, w->fast) &&
        piz_fast_huf_decode(payload, coded_bytes, nBits,
                            w->fast, w->ids, symbol_count, ljbase, ljoffset,
                            w->hcode, max_len, (uint32_t) iM, out, out_len)) {
        return 1;
    }

    {
        int built = build_dec_table(a, w, symbol_count);
        if (built <= 0) return built;
    }
    /* Keep the read-only decode tables in local pointers for the symbol loop. */
    fast = w->fast;
    longdec = w->longdec;

    rlc = iM;
    piz_reader r = {0};

    /* The two-window reader covers common streams. Use this bounded reader
     * for short payloads and streams that use secondary Huffman entries. */
    hrefill(&r, payload, coded_bytes);
    while (r.pos < coded_bytes || r.available >= HUF_DECBITS) {
        if (r.available < HUF_DECBITS) hrefill(&r, payload, coded_bytes);
        while (r.available >= HUF_DECBITS) {
            size_t base = (r.bits >> (r.available - HUF_DECBITS)) & HUF_DECMASK;
            uint32_t code = fast[base];
            if (code) {
                int lit = (int)(code >> 6);
                r.available -= (int)(code & 63u);
                if (lit != rlc) {
                    if (out_pos >= out_len) return 0;
                    out[out_pos++] = (uint16_t)lit;
                } else if (!get_code(lit, rlc, &r, payload, coded_bytes, out, out_len, &out_pos)) {
                    return 0;
                }
            } else {
                const HufDec *pl = &longdec[base];
                const uint32_t *storage = w->long_storage;
                if (!storage || !pl->count) return 0;
                uint32_t j;
                for (j = 0; j < pl->count; ++j) {
                    uint32_t symbol = storage[pl->offset + j];
                    int l = (int)(w->hcode[symbol] & 63);
                    while (r.available < l && r.pos < coded_bytes) hgetchar(&r, payload, coded_bytes);
                    if (r.available >= l) {
                        uint64_t cv = ((uint64_t)w->hcode[symbol]) >> 6;
                        if (cv == ((r.bits >> (r.available - l)) & ((UINT64_C(1) << l) - 1u))) {
                            r.available -= l;
                            if (!get_code((int)symbol, rlc, &r, payload, coded_bytes, out, out_len, &out_pos))
                                return 0;
                            break;
                        }
                    }
                }
                if (j == pl->count) return 0;
            }
            if (r.available < HUF_DECBITS && r.pos < coded_bytes) hrefill(&r, payload, coded_bytes);
        }
    }

    {
        /* coded_bytes is bounded by ceil(INT_MAX / 8). */
        size_t loaded_bits = r.pos * 8u;
        if (r.available < 0 ||
            loaded_bits < (size_t)r.available ||
            loaded_bits - (size_t)r.available > (size_t)nBits)
            return 0;
        int padding = (8 - nBits) & 7;
        r.bits >>= padding;
        r.available -= padding;
        while (r.available > 0) {
            uint32_t code = fast[(r.bits << (HUF_DECBITS - r.available)) & HUF_DECMASK];
            int code_len = (int)(code & 63u);
            if (code_len <= 0 || code_len > r.available) return 0;
            r.available -= code_len;
            if (!get_code((int)(code >> 6), rlc, &r, payload, coded_bytes, out, out_len, &out_pos))
                return 0;
        }
    }
    return out_pos == out_len && r.available == 0;
}

/* ---- orchestrator --------------------------------------------------------- */

__unsafe static exr_context *_Nullable piz_codec_context(const exr_codec_ctx *ctx) {
    return ctx->context;
}

__unsafe static const exr_allocator *piz_context_allocator(exr_context *ctx) {
    return exr_context_allocator(ctx);
}

__unsafe static exr_result piz_layout(const exr_codec_ctx *ctx,
    PizChan *__counted_by(count) layout, size_t count, size_t total) {
    const exr_channel *channels;
    int64_t xmax = (int64_t)ctx->x + ctx->width - 1;
    int64_t ymax = (int64_t)ctx->y + ctx->num_lines - 1;
    size_t offset = 0;
    __unsafe {
        channels = __unsafe_forge_bidi_indexable(const exr_channel *, ctx->channels,
                                                   count * sizeof(exr_channel));
    }
    for (size_t c = 0; c < count; ++c) {
        const exr_channel *src = channels + c;
        PizChan *ch = layout + c;
        if (src->x_sampling <= 0 || src->y_sampling <= 0) return EXR_ERROR_CORRUPT;
        ch->width = (size_t)exr_num_samples(ctx->x, xmax, src->x_sampling);
        ch->height = (size_t)exr_num_samples(ctx->y, ymax, src->y_sampling);
        ch->lanes = src->pixel_type == EXR_PIXEL_HALF ? 1 : 2;
        ch->sampling = src->y_sampling;
        ch->offset = offset;
        ch->emitted = 0;
        if (exr_mul_ovf(ch->width, ch->lanes, &ch->row_samples) ||
            exr_mul_ovf(ch->row_samples, ch->height, &ch->samples) ||
            exr_add_ovf(offset, ch->samples, &offset))
            return EXR_ERROR_CORRUPT;
    }
    return offset == total ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

/* Move between canonical little-endian scanlines and native uint16 planes.
 * The layout has already been validated against the canonical byte count. */
static exr_result piz_reorder(const exr_codec_ctx *ctx,
    PizChan *__counted_by(count) layout, size_t count,
    uint16_t *__counted_by(total) samples, size_t total,
    const uint8_t *__counted_by_or_null(bytes) input,
    uint8_t *__counted_by_or_null(bytes) output, size_t bytes) {
    (void)total;
    size_t pos = 0;
    for (int line = 0; line < ctx->num_lines; ++line) {
        int64_t y = (int64_t)ctx->y + line;
        for (size_t c = 0; c < count; ++c) {
            PizChan *ch = layout + c;
            if (y % ch->sampling != 0 || ch->row_samples == 0) continue;
            if (ch->emitted >= ch->height) return EXR_ERROR_CORRUPT;
            size_t row_bytes = ch->row_samples * 2;
            if (bytes - pos < row_bytes) return EXR_ERROR_CORRUPT;
            uint16_t *row = samples + ch->offset + ch->emitted++ * ch->row_samples;
            if (input) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
                memcpy(row, input + pos, row_bytes);
#else
                for (size_t x = 0; x < ch->row_samples; ++x)
                    row[x] = exr_safec_rd_u16(input + pos + x * 2);
#endif
            } else if (output) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
                memcpy(output + pos, row, row_bytes);
#else
                for (size_t x = 0; x < ch->row_samples; ++x)
                    exr_safec_wr_u16(output + pos + x * 2, row[x]);
#endif
            }
            pos += row_bytes;
        }
    }
    return pos == bytes ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

static exr_result piz_decompress_with_workspace(const exr_codec_ctx *ctx,
    const exr_allocator *a, PizHufWorkspace *scratch,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    uint8_t bitmap[PIZ_BITMAP_SIZE] = {0};
    uint16_t max_value;
    exr_result rc;

    if (ctx->num_channels <= 0 || ctx->num_channels > 1024 ||
        src_size < 4 || !dst_size || (dst_size & 1))
        return EXR_ERROR_CORRUPT;
    size_t count = (size_t)ctx->num_channels, total = dst_size / 2;

    uint16_t min_nonzero = exr_safec_rd_u16(src);
    uint16_t max_nonzero = exr_safec_rd_u16(src + 2);
    size_t pos = 4;
    if (max_nonzero >= PIZ_BITMAP_SIZE) return EXR_ERROR_CORRUPT;
    if (min_nonzero <= max_nonzero) {
        size_t length = (size_t)(max_nonzero - min_nonzero + 1);
        if (src_size - pos < length) return EXR_ERROR_CORRUPT;
        memcpy(bitmap + min_nonzero, src + pos, length);
        pos += length;
    } else if (min_nonzero != PIZ_BITMAP_SIZE - 1 || max_nonzero != 0) {
        return EXR_ERROR_CORRUPT;
    }

    if (src_size - pos < 4) return EXR_ERROR_CORRUPT;
    size_t huf_length = exr_safec_rd_u32(src + pos);
    pos += 4;
    if (src_size - pos < huf_length) return EXR_ERROR_CORRUPT;

    rc = EXR_ERROR_OUT_OF_MEMORY;
    if (count > scratch->channels_capacity) {
        PizChan *_Owned _Nullable channels = piz_alloc_chan(a, count, 0);
        if (!channels) goto done;
        exr_safec_free(a, _Take(scratch->channels));
        scratch->channels = channels;
        scratch->channels_capacity = count;
    }
    PizChan *layout = scratch->channels;
    if (!layout) goto done;
    rc = piz_layout(ctx, layout, count, total);
    if (!EXR_OK(rc)) goto done;

    rc = EXR_ERROR_OUT_OF_MEMORY;
    if (total > scratch->tmp_capacity) {
        uint16_t *_Owned _Nullable samples = piz_alloc_u16(a, total, 0);
        if (!samples) goto done;
        exr_safec_free(a, _Take(scratch->tmp));
        scratch->tmp = samples;
        scratch->tmp_capacity = total;
    }
    if (!scratch->rev_lut) scratch->rev_lut = piz_alloc_u16(a, PIZ_USHORT_RANGE, 0);
    if (!scratch->bitmap) scratch->bitmap = exr_safec_malloc_u8(a, PIZ_BITMAP_SIZE);
    uint16_t *tmp = scratch->tmp;
    uint16_t *rev_lut = scratch->rev_lut;
    if (!tmp || !rev_lut || !scratch->bitmap) goto done;
    if (scratch->bitmap_valid && memcmp(scratch->bitmap, bitmap, PIZ_BITMAP_SIZE) == 0) {
        max_value = scratch->bitmap_max;
    } else {
        max_value = reverse_lut_from_bitmap(bitmap, rev_lut);
        memcpy(scratch->bitmap, bitmap, PIZ_BITMAP_SIZE);
        scratch->bitmap_max = max_value;
        scratch->bitmap_valid = 1;
    }

    int decoded = huf_uncompress(a, &scratch->huffman, src + pos, huf_length, tmp, total);
    if (decoded <= 0) {
        rc = decoded < 0 ? EXR_ERROR_OUT_OF_MEMORY : EXR_ERROR_CORRUPT;
        goto done;
    }
    for (size_t c = 0; c < count; ++c) {
        const PizChan *ch = layout + c;
        if (!ch->samples) continue;
        for (size_t lane = 0; lane < ch->lanes; ++lane)
            wav2_decode(tmp + ch->offset + lane, ch->samples - lane, ch->width,
                        ch->lanes, ch->height, ch->row_samples, max_value);
    }
    apply_lut(rev_lut, tmp, total);
    rc = piz_reorder(ctx, layout, count, tmp, total, NULL, dst, dst_size);

done:
    return rc;
}

/* The codec context provides geometry only during decode. Its public
 * context is the single owner of this cached workspace. */
__unsafe static exr_result piz_decode_cached(const exr_codec_ctx *ctx, exr_context *context,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    PizHufWorkspace *scratch = piz_cached_workspace(context);
    if (!scratch) return EXR_ERROR_OUT_OF_MEMORY;
    return piz_decompress_with_workspace(ctx, piz_context_allocator(context), scratch,
                                          src, src_size, dst, dst_size);
}

exr_result exr_piz_decompress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(src_size) src, size_t src_size,
    uint8_t *__counted_by(dst_size) dst, size_t dst_size) {
    exr_context *context = piz_codec_context(ctx);
    if (context && piz_use_cached_workspace(context))
        return piz_decode_cached(ctx, context, src, src_size, dst, dst_size);
    const exr_allocator *a = exr_safec_codec_allocator(ctx);
    PizHufWorkspace scratch = {0};
    exr_result rc = piz_decompress_with_workspace(ctx, a, &scratch, src, src_size, dst, dst_size);
    piz_workspace_release(a, &scratch);
    return rc;
}

/* ===========================================================================
 * PIZ encode (forward wavelet + range LUT + canonical Huffman).
 * Ported from the legacy single-header tinyexr (OpenEXR-derived). The STL heap
 * in hufBuildEncTable is reimplemented as a plain C index min-heap.
 * ========================================================================= */

static void wenc14(uint16_t a, uint16_t b, uint16_t *l, uint16_t *h) {
    int16_t as = (int16_t)a, bs = (int16_t)b;
    *l = (uint16_t)(int16_t)((as + bs) >> 1);
    *h = (uint16_t)(int16_t)(as - bs);
}
static void wenc16(uint16_t a, uint16_t b, uint16_t *l, uint16_t *h) {
    int ao = (a + WAV_A_OFFSET) & WAV_MOD_MASK;
    int m = (ao + b) >> 1;
    int d = ao - b;
    if (d < 0) m = (m + WAV_A_OFFSET) & WAV_MOD_MASK;
    d &= WAV_MOD_MASK;
    *l = (uint16_t)m;
    *h = (uint16_t)d;
}

static PIZ_OPT_O3 void wav2_encode(uint16_t *__counted_by(count) in, size_t count,
    size_t nx, size_t ox, size_t ny, size_t oy, uint16_t mx) {
    (void)count;
    int w14 = (mx < (1 << 14));
    size_t n = (nx > ny) ? ny : nx;
    size_t p = 1, p2 = 2;
    uint16_t i00, i01, i10, i11;
    while (p2 <= n) {
        size_t y, x;
        size_t oy1 = oy * p, ox1 = ox * p;
        for (y = 0; y <= ny - p2; y += p2) {
            for (x = 0; x <= nx - p2; x += p2) {
                uint16_t *px = in + y * oy + x * ox;
                uint16_t *p01 = px + ox1, *p10 = px + oy1, *p11 = p10 + ox1;
                if (w14) {
                    wenc14(*px, *p01, &i00, &i01);
                    wenc14(*p10, *p11, &i10, &i11);
                    wenc14(i00, i10, px, p10);
                    wenc14(i01, i11, p01, p11);
                } else {
                    wenc16(*px, *p01, &i00, &i01);
                    wenc16(*p10, *p11, &i10, &i11);
                    wenc16(i00, i10, px, p10);
                    wenc16(i01, i11, p01, p11);
                }
            }
            if (nx & p) {
                uint16_t *px = in + y * oy + x * ox;
                uint16_t *p10 = px + oy1;
                if (w14) wenc14(*px, *p10, &i00, p10);
                else wenc16(*px, *p10, &i00, p10);
                *px = i00;
            }
        }
        if (ny & p) {
            for (x = 0; x <= nx - p2; x += p2) {
                uint16_t *px = in + y * oy + x * ox;
                uint16_t *p01 = px + ox1;
                if (w14) wenc14(*px, *p01, &i00, p01);
                else wenc16(*px, *p01, &i00, p01);
                *px = i00;
            }
        }
        if (p2 > n / 2) break;
        p = p2;
        p2 <<= 1;
    }
}

static void bitmap_from_data(const uint16_t *__counted_by(n) data, size_t n,
    uint8_t *__counted_by(PIZ_BITMAP_SIZE) bitmap,
                             uint16_t *minNZ, uint16_t *maxNZ) {
    size_t i;
    int mn = PIZ_BITMAP_SIZE - 1, mx = 0;
    memset(bitmap, 0, PIZ_BITMAP_SIZE);
    for (i = 0; i < n; ++i) bitmap[data[i] >> 3] |= (uint8_t)(1 << (data[i] & 7));
    bitmap[0] &= (uint8_t)~1; /* zero never explicitly stored */
    for (i = 0; i < PIZ_BITMAP_SIZE; ++i)
        if (bitmap[i]) {
            if (mn > (int)i) mn = (int)i;
            if (mx < (int)i) mx = (int)i;
        }
    *minNZ = (uint16_t)mn;
    *maxNZ = (uint16_t)mx;
}

static uint16_t forward_lut_from_bitmap(
    const uint8_t *__counted_by(PIZ_BITMAP_SIZE) bitmap,
    uint16_t *__counted_by(PIZ_USHORT_RANGE) lut) {
    int i, k = 0;
    for (i = 0; i < PIZ_USHORT_RANGE; ++i) {
        if (i == 0 || (bitmap[i >> 3] & (1 << (i & 7))))
            lut[i] = (uint16_t)k++;
        else
            lut[i] = 0;
    }
    return (uint16_t)(k - 1);
}

/* MSB-first bit writer for the PIZ Huffman stream. */
typedef struct {
    size_t pos;
    uint64_t c;
    int lc, full;
} pizbw;

static void piz_put_byte(pizbw *w, uint8_t *__counted_by(size) data, size_t size,
                         uint8_t byte) {
    if (w->pos < size) data[w->pos++] = byte;
    else w->full = 1;
}

static void piz_outbits(pizbw *w, uint8_t *__counted_by(size) data, size_t size,
                        int nbits, uint64_t bits) {
    w->c <<= nbits;
    w->lc += nbits;
    w->c |= bits;
    while (w->lc >= 8) {
        w->lc -= 8;
        piz_put_byte(w, data, size, (uint8_t)(w->c >> w->lc));
    }
}

/* index min-heap keyed on frq[idx]. The sift-down makes the same choices as
 * "take the left child if smaller, then the right if smaller still", with
 * selects instead of branches (the order is data-dependent). */
static void heap_sift_down(int *__counted_by(PIZ_HUF_ENCSIZE) heap, int n, int i,
                           const int64_t *__counted_by(PIZ_HUF_ENCSIZE) frq) {
    const int v = heap[i];
    const int64_t fv = frq[v];
    for (;;) {
        int l = 2 * i + 1, s;
        int64_t fs;
        if (l >= n) break;
        s = l;
        fs = frq[heap[l]];
        if (l + 1 < n) {
            const int64_t fr = frq[heap[l + 1]];
            const int right = fr < fs;
            s = right ? l + 1 : l;
            fs = right ? fr : fs;
        }
        if (!(fs < fv)) break;
        heap[i] = heap[s];
        i = s;
    }
    heap[i] = v;
}
static void heap_sift_up(int *__counted_by(PIZ_HUF_ENCSIZE) heap, int i,
                         const int64_t *__counted_by(PIZ_HUF_ENCSIZE) frq) {
    while (i > 0) {
        int parent = (i - 1) / 2, t;
        if (frq[heap[parent]] <= frq[heap[i]]) break;
        t = heap[i]; heap[i] = heap[parent]; heap[parent] = t;
        i = parent;
    }
}

/* OpenEXR's hufBuildEncTable: merge the two least frequent groups until one
 * is left; a symbol's code length is the number of merges its group took part
 * in. Leaves are numbered 0..nf-1 in symbol order and merge t is node nf + t;
 * each merge is recorded as a parent link and the lengths are read off as
 * depths at the end: the same lengths as counting per merge, without walking
 * the groups. */
static int huf_build_enc_table(const exr_allocator *a,
    int64_t *__counted_by(PIZ_HUF_ENCSIZE) frq, int *pim, int *piM) {
    int *_Owned _Nullable node = piz_alloc_int(a, PIZ_HUF_ENCSIZE, 0);
    int *_Owned _Nullable heap = piz_alloc_int(a, PIZ_HUF_ENCSIZE, 0);
    int64_t *_Owned _Nullable scode = piz_alloc_i64(a, PIZ_HUF_ENCSIZE, 1);
    int *_Owned _Nullable tree = NULL; /* parent[2 nf], then depth[2 nf] */
    int im = 0, iM = 0, nf = 0, nleaf, i, k, merges = 0;
    int ret = 0;
    if (!node || !heap || !scode) goto done;

    while (im < PIZ_HUF_ENCSIZE && !frq[im]) im++;
    if (im >= PIZ_HUF_ENCSIZE) goto done;
    for (i = im; i < PIZ_HUF_ENCSIZE; ++i) {
        if (frq[i]) {
            node[i] = nf;
            heap[nf++] = i;
            iM = i;
        }
    }
    iM++;
    frq[iM] = 1;
    node[iM] = nf;
    heap[nf++] = iM;
    nleaf = nf;
    tree = piz_alloc_int(a, 4 * (size_t)nleaf, 0);
    if (!tree) goto done;

    for (k = nf / 2 - 1; k >= 0; --k) heap_sift_down(heap, nf, k, frq);

    while (nf > 1) {
        int mm = heap[0];
        int m, j;
        heap[0] = heap[--nf];
        heap_sift_down(heap, nf, 0, frq);
        m = heap[0];
        heap[0] = heap[--nf];
        heap_sift_down(heap, nf, 0, frq);
        frq[m] += frq[mm];
        heap[nf] = m;
        heap_sift_up(heap, nf, frq);
        nf++;

        j = nleaf + merges++;
        tree[node[m]] = j;
        tree[node[mm]] = j;
        node[m] = j; /* the merged group goes on as m */
    }

    /* Depths: the last merge is the root and every node's parent is a later
     * merge, so one backward pass sets them all. Lengths only grow with
     * merges, so a depth over 58 is where OpenEXR gives up. */
    {
        int *depth = tree + 2 * (size_t)nleaf;
        int t, leaf = 0;
        depth[nleaf + merges - 1] = 0;
        for (t = nleaf + merges - 2; t >= 0; --t) depth[t] = depth[tree[t]] + 1;
        for (i = im; i <= iM; ++i) {
            if (!frq[i]) continue;
            k = depth[leaf++];
            if (k > 58) goto done;
            scode[i] = k;
        }
    }

    canonical_code_table64(scode, im, iM);
    memcpy(frq, scode, sizeof(int64_t) * PIZ_HUF_ENCSIZE);
    *pim = im;
    *piM = iM;
    ret = 1;
done:
    exr_safec_free(a, node);
    exr_safec_free(a, heap);
    exr_safec_free(a, scode);
    exr_safec_free(a, tree);
    return ret;
}

static int64_t huf_length(int64_t code) { return code & 63; }
static int64_t huf_code(int64_t code) { return code >> 6; }

static size_t huf_pack_enc_table(const int64_t *__counted_by(iM + 1) hcode,
    int im, int iM, uint8_t *__counted_by(size) out, size_t size) {
    pizbw w = {0};
    for (; im <= iM && !w.full; ++im) {
        int l = (int)huf_length(hcode[im]);
        if (l == 0) {
            int zerun = 1;
            while ((im < iM) && (zerun < 255 + SHORTEST_LONG_RUN)) {
                if (huf_length(hcode[im + 1]) > 0) break;
                ++im;
                ++zerun;
            }
            if (zerun >= 2) {
                if (zerun >= SHORTEST_LONG_RUN) {
                    piz_outbits(&w, out, size, 6, LONG_ZEROCODE_RUN);
                    piz_outbits(&w, out, size, 8, (uint64_t)(zerun - SHORTEST_LONG_RUN));
                } else {
                    piz_outbits(&w, out, size, 6, (uint64_t)(SHORT_ZEROCODE_RUN + zerun - 2));
                }
                continue;
            }
        }
        piz_outbits(&w, out, size, 6, (uint64_t)l);
    }
    if (w.lc > 0) piz_put_byte(&w, out, size, (uint8_t)(w.c << (8 - w.lc)));
    return w.full ? SIZE_MAX : w.pos;
}

static void huf_output_code(pizbw *w, uint8_t *__counted_by(size) out, size_t size, int64_t code) {
    piz_outbits(w, out, size, (int)huf_length(code), (uint64_t)huf_code(code));
}
static void huf_send_code(pizbw *w, uint8_t *__counted_by(size) out, size_t size,
                          int64_t sCode, int runCount, int64_t rCode) {
    if (huf_length(sCode) + huf_length(rCode) + 8 < huf_length(sCode) * runCount) {
        huf_output_code(w, out, size, sCode);
        huf_output_code(w, out, size, rCode);
        piz_outbits(w, out, size, 8, (uint64_t)runCount);
    } else {
        while (runCount-- >= 0) huf_output_code(w, out, size, sCode);
    }
}

static PIZ_OPT_O3 int huf_encode(const int64_t *__counted_by(rlc + 1) hcode,
    const uint16_t *__counted_by(ni) in, size_t ni, int rlc,
    uint8_t *__counted_by(size) out, size_t size) {
    if (ni == 0) return 0;
    pizbw w = {0};
    int s = in[0], cs = 0;
    for (size_t i = 1; i < ni && !w.full; ++i) {
        if (s == in[i] && cs < 255) {
            cs++;
        } else {
            huf_send_code(&w, out, size, hcode[s], cs, hcode[rlc]);
            cs = 0;
        }
        s = in[i];
    }
    huf_send_code(&w, out, size, hcode[s], cs, hcode[rlc]);
    if (w.pos > (size_t)(INT_MAX - w.lc) / 8) return -1;
    int nbits = (int)(w.pos * 8) + w.lc;
    if (w.lc) piz_put_byte(&w, out, size, (uint8_t)(w.c << (8 - w.lc)));
    return w.full ? -1 : nbits;
}

/* A zero return means the packet was empty or the output did not fit. */
static PIZ_OPT_O3 size_t huf_compress(const exr_allocator *a,
    const uint16_t *__counted_by(nraw) raw, size_t nraw,
    uint8_t *__counted_by(size) out, size_t size, int *err) {
    *err = 0;
    if (nraw == 0 || size < 20) return 0;
    int64_t *_Owned _Nullable freq = piz_alloc_i64(a, PIZ_HUF_ENCSIZE, 1);
    if (!freq) { *err = 1; return 0; }
    for (size_t i = 0; i < nraw; ++i) freq[raw[i]]++;

    int im = 0, iM = 0;
    if (!huf_build_enc_table(a, freq, &im, &iM)) {
        exr_safec_free(a, freq);
        *err = 1;
        return 0;
    }

    size_t table_bytes = huf_pack_enc_table(freq, im, iM, out + 20, size - 20);
    int nbits = -1;
    if (table_bytes != SIZE_MAX) {
        size_t pos = 20 + table_bytes;
        nbits = huf_encode(freq, raw, nraw, iM, out + pos, size - pos);
    }
    exr_safec_free(a, freq);
    if (nbits < 0) return 0;

    exr_safec_wr_u32(out, (uint32_t)im);
    exr_safec_wr_u32(out + 4, (uint32_t)iM);
    exr_safec_wr_u32(out + 8, (uint32_t)table_bytes);
    exr_safec_wr_u32(out + 12, (uint32_t)nbits);
    exr_safec_wr_u32(out + 16, 0);
    return 20 + table_bytes + ((size_t)nbits + 7) / 8;
}

exr_result exr_piz_compress(const exr_codec_ctx *ctx,
    const uint8_t *__counted_by(n) block, size_t n, exr_out_buf *out) {
    const exr_allocator *a = exr_safec_codec_allocator(ctx);
    out->size = 0;
    if (ctx->num_channels <= 0 || ctx->num_channels > 1024 || (n & 1))
        return out->status = EXR_ERROR_INVALID_ARGUMENT;

    size_t count = (size_t)ctx->num_channels, total = n / 2;
    size_t capacity = n ? n : 1, pos = 0;
    PizChan *_Owned _Nullable layout = piz_alloc_chan(a, count, 0);
    uint16_t *_Owned _Nullable tmp = NULL, *_Owned _Nullable lut = NULL;
    uint8_t *_Owned _Nullable data = NULL;
    uint8_t bitmap[PIZ_BITMAP_SIZE];
    uint16_t min_nonzero, max_nonzero, max_value;
    exr_result rc = EXR_ERROR_OUT_OF_MEMORY;
    if (!layout) goto done;
    rc = piz_layout(ctx, layout, count, total);
    if (!EXR_OK(rc)) goto done;

    data = exr_safec_malloc_u8(a, capacity);
    if (!data) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    if (n <= 28) goto raw; /* Even an empty Huffman header would not shrink it. */

    tmp = piz_alloc_u16(a, total, 0);
    lut = piz_alloc_u16(a, PIZ_USHORT_RANGE, 0);
    if (!tmp || !lut) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    rc = piz_reorder(ctx, layout, count, tmp, total, block, NULL, n);
    if (!EXR_OK(rc)) goto done;

    bitmap_from_data(tmp, total, bitmap, &min_nonzero, &max_nonzero);
    size_t bitmap_bytes = min_nonzero <= max_nonzero
        ? (size_t)(max_nonzero - min_nonzero + 1) : 0;
    if (bitmap_bytes >= n - 28) goto raw;

    max_value = forward_lut_from_bitmap(bitmap, lut);
    apply_lut(lut, tmp, total);
    for (size_t c = 0; c < count; ++c) {
        const PizChan *ch = layout + c;
        if (!ch->samples) continue;
        for (size_t lane = 0; lane < ch->lanes; ++lane)
            wav2_encode(tmp + ch->offset + lane, ch->samples - lane, ch->width,
                        ch->lanes, ch->height, ch->row_samples, max_value);
    }

    /* The packet can only use the space that would save bytes over raw data. */
    int err;
    size_t header_bytes = 8 + bitmap_bytes;
    size_t huf_bytes = huf_compress(a, tmp, total, data + header_bytes,
                                    n - header_bytes - 1, &err);
    if (err) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
    if (huf_bytes == 0) goto raw;
    exr_safec_wr_u16(data, min_nonzero);
    exr_safec_wr_u16(data + 2, max_nonzero);
    if (bitmap_bytes) memcpy(data + 4, bitmap + min_nonzero, bitmap_bytes);
    exr_safec_wr_u32(data + 4 + bitmap_bytes, (uint32_t)huf_bytes);
    pos = header_bytes + huf_bytes;
    goto publish;

raw:
    if (n) memcpy(data, block, n);
    pos = n;
publish:
    (void)_Take(out->data);
    out->data = _Take(data);
    out->size = pos;

done:
    exr_safec_free(a, tmp);
    exr_safec_free(a, lut);
    exr_safec_free(a, layout);
    exr_safec_free(a, data);
    return out->status = rc;
}
