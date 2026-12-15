/*
 * nanojpxl - gaborish and edge-preserving filters.
 *
 * Cut from jxldec (MIT, see LICENSE): SIMD paths removed, allocation from the
 * decoder's arena, no libc or libm.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_vardct.h"


/* SSE2 is baseline on x64. epf_pass is about half the decode of a VarDCT
   file, and step 0 alone is 12 taps x 5 SAD offsets x 3 channels per
   sample, so it is where hand-vectorising pays most. */
/* -DJXL_EPF_FORCE_SCALAR builds the scalar path only. The SSE2 path is
   meant to be bit-identical to it, and that is worth being able to prove
   rather than assert: build both (with -DJXL_NO_AVX2, see above) and diff
   the output. */

static uint32_t nj_mirror(int64_t offset, uint32_t len) {
    for (;;) {
        if (offset < 0) offset = -(offset + 1);
        else if ((uint64_t)offset >= len) offset = (int64_t)len * 2 - 1 - offset;
        else return (uint32_t)offset;
    }
}


int nj_apply_gabor(nj_ctx *ctx, const nj_fplanes *plane, int nchan,
                    uint32_t w, uint32_t h, size_t stride,
                    const nj_gabor *gab) {
    nj_buf_f32 rb;
    float *ring;
    int c;
    if (w == 0 || h == 0) return 0;
    /* The filter writes row y from rows y-1, y and y+1 of the input. Row y+1
       has not been written yet when row y is produced, so it can be read
       straight out of the plane; only rows y-1 and y need to survive being
       overwritten. Two saved rows is therefore enough to run the whole thing
       in place, where this used to fill a full w*h scratch plane and copy it
       back -- three full passes over the image per channel, in DRAM, against
       one row-sized buffer that stays in L1. */
    if (nj_buf_alloc_raw_f32(ctx, &rb, (size_t)w * 2) != 0) return -1;
    ring = nj_f32s(&rb);

    for (c = 0; c < nchan; c++) {
        float *pc = nj_fplane(plane, c);
        float w0 = gab->weights[c][0], w1 = gab->weights[c][1];
        float gw = 1.0f / (1.0f + w0 * 4.0f + w1 * 4.0f);
        uint32_t x, y;
        for (y = 0; y < h; y++) {
            /* Clamping depends only on the row, so resolve the three rows
               once instead of calling sample_clamped -- four branches --
               eight times per sample. rn and rc are in the ring, rs in the
               plane, or the ring when it is the last row. */
            const size_t cur = (size_t)(y & 1u) * w;
            const size_t rn = y > 0 ? (size_t)((y - 1) & 1u) * w : cur;
            const size_t rs = (size_t)(y + 1) * stride;
            float *dst = pc + (size_t)y * stride;
            uint32_t xlo = w > 1 ? 1 : 0, xhi = w > 1 ? w - 1 : 0;
            /* Save row y before it is overwritten; row y-1 is still in the
               other half of the ring from the previous iteration. */
            for (x = 0; x < w; x++) ring[cur + x] = dst[x];
            /* RS(i): sample i of the row below, the plane's or, on the last
               row, this row's saved copy */
#define NJ_GABOR_ROW(RS)                                                    \
    do {                                                                    \
        for (x = 0; x < xlo; x++) {                                         \
            uint32_t xm = 0, xp = (w > 1) ? 1 : 0;                          \
            dst[x] = (ring[cur + x] +                                       \
                      (ring[rn + x] + RS(x) + ring[cur + xm] +              \
                       ring[cur + xp]) * w0 +                               \
                      (ring[rn + xm] + ring[rn + xp] + RS(xm) + RS(xp)) *   \
                          w1) * gw;                                         \
        }                                                                   \
        x = xlo;                                                            \
        for (; x < xhi; x++) {                                              \
            dst[x] = (ring[cur + x] +                                       \
                      (ring[rn + x] + RS(x) + ring[cur + x - 1] +           \
                       ring[cur + x + 1]) * w0 +                            \
                      (ring[rn + x - 1] + ring[rn + x + 1] + RS(x - 1) +    \
                       RS(x + 1)) * w1) * gw;                               \
        }                                                                   \
        for (x = xhi; x < w; x++) {                                         \
            uint32_t xm = x > 0 ? x - 1 : 0;                                \
            uint32_t xp = x + 1 < w ? x + 1 : w - 1;                        \
            dst[x] = (ring[cur + x] +                                       \
                      (ring[rn + x] + RS(x) + ring[cur + xm] +              \
                       ring[cur + xp]) * w0 +                               \
                      (ring[rn + xm] + ring[rn + xp] + RS(xm) + RS(xp)) *   \
                          w1) * gw;                                         \
        }                                                                   \
    } while (0)
#define NJ_RS_PLANE(i) pc[rs + (i)]
#define NJ_RS_RING(i) ring[cur + (i)]
            if (y + 1 < h)
                NJ_GABOR_ROW(NJ_RS_PLANE);
            else
                NJ_GABOR_ROW(NJ_RS_RING);
#undef NJ_RS_PLANE
#undef NJ_RS_RING
#undef NJ_GABOR_ROW
        }
    }
    return 0;
}

/* Kernel taps per EPF step, and the offsets summed for the distance term. */
static const int8_t epf_kernel_2[12][2] = {
    {0,-2},{-1,-1},{0,-1},{1,-1},{-2,0},{-1,0},{1,0},{2,0},
    {-1,1},{0,1},{1,1},{0,2}
};
static const int8_t epf_kernel_1[4][2] = {{0,-1},{0,1},{-1,0},{1,0}};
static const int8_t epf_dist_0[5][2] = {{0,-1},{1,0},{0,0},{-1,0},{0,1}};
static const int8_t epf_dist_1[5][2] = {{0,-1},{0,0},{0,1},{-1,0},{1,0}};
static const int8_t epf_dist_2[1][2] = {{0,0}};

/* The weight is 1 + dist * (a negative constant / sigma * step_mul). Sigma
   and step_mul are fixed for a whole sample, so the reciprocal is hoisted out
   of the tap loop; only the multiply-add stays per tap.

   Gray. A grayscale Modular frame is filtered as three identical channels
   (that is what libjxl's pipeline does), and they stay identical through
   every pass: the weights come from the distance summed over the channels
   and are applied to each. So every kernel below has a `gray` form that
   reads and writes channel 0 only. Its distance is still folded in as
   cs0 * a + cs1 * a + cs2 * a, term by term in channel order -- exactly the
   operations the three-channel code performs on three equal channels -- so
   the result is bit-identical to filtering all three, at about a third of
   the work. Each AVX2 kernel body is written once with `gray` as a
   compile-time constant and instantiated twice through a force-inlined
   wrapper, so the three-channel path compiles to what it was. */
#define NJ_EPF_NCH(gray) ((gray) ? 1 : 3)


/* A sample whose whole footprint is inside the image needs no mirroring, so
   every neighbour it reads is a fixed sample offset from its centre. Those
   offsets depend only on the pass, so they are tabulated once per pass. */
static NJ_INLINE_HINT int epf_pass_impl(
    const nj_fplanes *in, const nj_fplanes *out, uint32_t w, uint32_t h,
    size_t stride, const float *__bidi_indexable sigma, uint32_t sigma_stride,
    const nj_epf *epf, int step, const uint8_t *__bidi_indexable copy_map,
    size_t copy_stride, uint32_t y_begin, uint32_t y_end, const int gray) {
    const int8_t (*kernel)[2];
    const int8_t (*dist_off)[2];
    ptrdiff_t koff[12];      /* kernel tap -> sample offset */
    ptrdiff_t doff[5];       /* SAD footprint tap around the centre */
    float cscale[3];
    int nkernel, ndist, pad;
    float step_mul, border_mul;
    uint32_t x, y;
    int c, k, d;
    /* in and out may be rings: sample i of the plane is at i - bias */
    const size_t ib = in->bias, ob = out->bias;

    if (step == 0) {
        kernel = epf_kernel_2; nkernel = 12;
        dist_off = epf_dist_0; ndist = 5;
        step_mul = epf->pass0_sigma_scale;
        pad = 3;             /* kernel reaches 2, its footprint one further */
    } else if (step == 1) {
        kernel = epf_kernel_1; nkernel = 4;
        dist_off = epf_dist_1; ndist = 5;
        step_mul = 1.0f;
        pad = 2;
    } else {
        kernel = epf_kernel_1; nkernel = 4;
        dist_off = epf_dist_2; ndist = 1;
        step_mul = epf->pass2_sigma_scale;
        pad = 1;
    }
    border_mul = step_mul * epf->border_sad_mul;
    for (c = 0; c < 3; c++) cscale[c] = epf->channel_scale[c];
    for (d = 0; d < ndist; d++)
        doff[d] = (ptrdiff_t)dist_off[d][1] * (ptrdiff_t)stride + dist_off[d][0];
    for (k = 0; k < nkernel; k++)
        koff[k] = (ptrdiff_t)kernel[k][1] * (ptrdiff_t)stride + kernel[k][0];

    for (y = y_begin; y < y_end; y++) {
        int is_y_border = ((y + 1) & 6u) == 0;
        /* Rows this close to an edge mirror; they are O(pad) of the image. */
        int y_inside = (y >= (uint32_t)pad && y + (uint32_t)pad < h);
        const float *sigma_row = sigma + (size_t)(y / 8) * sigma_stride;
        /* Nonzero where a block with sigma 0 still has to reach `out`. */
        const uint8_t *copy_row = copy_map + (size_t)(y / 8) * copy_stride;
        size_t row = (size_t)y * stride;
        for (x = 0; x < w; ) {
            float sigma_val = sigma_row[x / 8];

            float dist[12];   /* SAD to each kernel tap, all channels folded in */
            size_t soff[12];  /* kernel tap -> absolute sample index */
            float sum[3];
            float sum_weights, inv_w, sm, neg_inv_sigma;

            if (sigma_val == 0.0f) {
                if (copy_row[x / 8]) {
                    for (c = 0; c < NJ_EPF_NCH(gray); c++)
                        nj_fplane(out, c)[row + x - ob] = nj_fplane(in, c)[row + x - ib];
                }
                x++;
                continue;
            }
            if (is_y_border || (x & 7u) == 0 || (x & 7u) == 7) sm = border_mul;
            else sm = step_mul;
            neg_inv_sigma = sigma_val * sm;

            /* The SADs come first, one channel at a time: a channel's whole
               footprint then comes from one plane, and its centre samples stay
               in registers across the taps. Folding the channels into dist[]
               in channel order keeps the sum bit-identical to doing it per
               tap, which is what libjxl's vector loop also does. */
            for (k = 0; k < nkernel; k++) dist[k] = 0.0f;

            if (y_inside && x >= (uint32_t)pad && x + (uint32_t)pad < w) {
                /* Fast path: nothing mirrors, so every neighbour is a fixed
                   offset off the centre sample. */
                for (k = 0; k < nkernel; k++) soff[k] = row + x + koff[k];
                for (c = 0; c < NJ_EPF_NCH(gray); c++) {
                    const float *p = nj_fplane(in, c) + (row + x - ib);
                    float cs = cscale[c];
                    float cen[5];
                    for (d = 0; d < ndist; d++) cen[d] = p[doff[d]];
                    for (k = 0; k < nkernel; k++) {
                        const float *pk = p + koff[k];
                        float acc = 0.0f;
                        for (d = 0; d < ndist; d++)
                            acc += nj_fabsf(pk[doff[d]] - cen[d]);
                        dist[k] += cs * acc;
                        if (gray) {
                            dist[k] += cscale[1] * acc;
                            dist[k] += cscale[2] * acc;
                        }
                    }
                }
            } else {
                /* Slow path for the pad-wide frame around the image, where
                   coordinates mirror. The mirrored indices do not depend on
                   the channel, so they are resolved once per sample. */
                size_t bo[5], ao[12][5];
                for (d = 0; d < ndist; d++) {
                    uint32_t bx = nj_mirror((int64_t)x + dist_off[d][0], w);
                    uint32_t by = nj_mirror((int64_t)y + dist_off[d][1], h);
                    bo[d] = (size_t)by * stride + bx;
                }
                for (k = 0; k < nkernel; k++) {
                    int64_t kx = (int64_t)x + kernel[k][0];
                    int64_t ky = (int64_t)y + kernel[k][1];
                    for (d = 0; d < ndist; d++) {
                        uint32_t ax = nj_mirror(kx + dist_off[d][0], w);
                        uint32_t ay = nj_mirror(ky + dist_off[d][1], h);
                        ao[k][d] = (size_t)ay * stride + ax;
                    }
                    soff[k] = (size_t)nj_mirror(ky, h) * stride +
                              nj_mirror(kx, w);
                }
                for (c = 0; c < NJ_EPF_NCH(gray); c++) {
                    const float *p = nj_fplane(in, c);
                    float cs = cscale[c];
                    float cen[5];
                    for (d = 0; d < ndist; d++) cen[d] = p[bo[d] - ib];
                    for (k = 0; k < nkernel; k++) {
                        float acc = 0.0f;
                        for (d = 0; d < ndist; d++)
                            acc += nj_fabsf(p[ao[k][d] - ib] - cen[d]);
                        dist[k] += cs * acc;
                        if (gray) {
                            dist[k] += cscale[1] * acc;
                            dist[k] += cscale[2] * acc;
                        }
                    }
                }
            }

            for (c = 0; c < NJ_EPF_NCH(gray); c++)
                sum[c] = nj_fplane(in, c)[row + x - ib];
            sum_weights = 1.0f;
            for (k = 0; k < nkernel; k++) {
                float weight = 1.0f + dist[k] * neg_inv_sigma;
                if (weight < 0.0f) weight = 0.0f;
                sum_weights += weight;
                for (c = 0; c < NJ_EPF_NCH(gray); c++)
                    sum[c] += weight * nj_fplane(in, c)[soff[k] - ib];
            }
            /* One reciprocal and three multiplies, as libjxl does, rather
               than three divisions. */
            inv_w = 1.0f / sum_weights;
            for (c = 0; c < NJ_EPF_NCH(gray); c++)
                nj_fplane(out, c)[row + x - ob] = sum[c] * inv_w;
            x++;
        }
    }
    return 0;
}

/* The two forms of a pass (see the note above epf_row8 for `gray`): the
   three-channel one compiles exactly as before, the gray one reads and
   writes channel 0 only. */
static int epf_pass(const nj_fplanes *in, const nj_fplanes *out, uint32_t w,
                    uint32_t h, size_t stride,
                    const float *__bidi_indexable sigma, uint32_t sigma_stride,
                    const nj_epf *epf, int step,
                    const uint8_t *__bidi_indexable copy_map,
                    size_t copy_stride, uint32_t y_begin, uint32_t y_end,
                    int gray) {
    if (gray)
        return epf_pass_impl(in, out, w, h, stride, sigma, sigma_stride, epf,
                             step, copy_map, copy_stride, y_begin, y_end, 1);
    return epf_pass_impl(in, out, w, h, stride, sigma, sigma_stride, epf, step,
                         copy_map, copy_stride, y_begin, y_end, 0);
}

/* Copies the filtered blocks of row y of `src` over `dst`. */
static void epf_copy_active_row(const nj_fplanes *dst, const nj_fplanes *src,
                                int nch, uint32_t w, uint32_t y, size_t stride,
                                const float *__bidi_indexable sigma,
                                uint32_t sigma_stride) {
    const float *sigma_row = sigma + (size_t)(y / 8) * sigma_stride;
    uint32_t bw = (w + 7) / 8, x;
    size_t row = (size_t)y * stride;
    int c;
    for (x = 0; x < bw; x++) {
        uint32_t n, i;
        if (sigma_row[x] == 0.0f) continue;
        n = NJ_MIN(8u, w - x * 8);
        for (c = 0; c < nch; c++) {
            float *d = nj_fplane(dst, c) + (row + x * 8 - dst->bias);
            const float *s = nj_fplane(src, c) + (row + x * 8 - src->bias);
            for (i = 0; i < n; i++) d[i] = s[i];
        }
    }
}

/* A few rows of three planes that stand in for a full-size image. The passes
   address a sample as y * stride + x and subtract the ring's bias of `base`
   rows: rows base .. base + rows - 1 are real, and writing the row past them
   slides the newest `keep` rows to the front. */
#define NJ_EPF_RING_ROWS 48u
typedef struct {
    nj_fplanes p;     /* bias: base * stride */
    uint32_t base, keep;
    int nch;          /* channels held: 3, or 1 for gray */
} epf_ring;
NJ_ZERO_FN(epf_ring_zero, epf_ring)

static int epf_ring_init(nj_ctx *ctx, epf_ring *r, size_t stride,
                         uint32_t keep, int nch) {
    size_t n;
    int c;
    /* One spare row: the kernels load a vector that may start in the last
       columns of a row and run on into the next. */
    if (!nj_size_mul(stride, NJ_EPF_RING_ROWS + 1, &n)) return -1;
    r->nch = nch;
    r->p.len = n;
    for (c = 0; c < nch; c++) {
        r->p.p[c] = nj_alloc_raw_f32(ctx, n);
        if (!r->p.p[c]) return -1;
    }
    r->base = 0;
    r->keep = keep;
    r->p.bias = 0;
    return 0;
}

/* Makes row y writable. Rows are written in order. */
static void epf_ring_advance(epf_ring *r, uint32_t y, size_t stride) {
    const size_t from = (size_t)(NJ_EPF_RING_ROWS - r->keep) * stride;
    const size_t n = (size_t)r->keep * stride;
    size_t i;
    int c;
    if (y - r->base < NJ_EPF_RING_ROWS) return;
    for (c = 0; c < r->nch; c++) {
        float *b = nj_fplane(&r->p, c);
        for (i = 0; i < n; i++) b[i] = b[from + i];
    }
    r->base = y - r->keep;
    r->p.bias = (size_t)r->base * stride;
}

/* The passes used to run one after another over three full-size scratch
   planes. Nothing about the filter needs that: a pass reads at most three
   rows either side of the row it writes, so the passes can follow each other
   down the image a few rows apart. The plane is then read once and written
   once while its rows are still in cache, and the intermediates live in two
   small row rings instead of in 12 bytes per sample of freshly faulted-in
   memory -- on a 12-megapixel page the page faults alone cost more than the
   arithmetic.
 *
 * Where sigma is 0 a sample passes through every pass unchanged, so only
 * filtered blocks are ever written back. With three passes:
 *
 *   pass 0   plane  -> ring a   (plus the unfiltered rim pass 1 reads)
 *   pass 1   ring a -> plane    3 rows behind pass 0
 *   pass 2   plane  -> ring b   2 rows behind pass 1
 *   copy     ring b -> plane    1 row behind pass 2
 *
 * Each lag is the larger of what the pass ahead still reads from the buffer
 * being overwritten (its pad) and how far ahead the pass behind reads. */
int nj_apply_epf(nj_ctx *ctx, const nj_fplanes *plane, int gray, uint32_t w,
                  uint32_t h, size_t stride,
                  const float *__bidi_indexable sigma, uint32_t sigma_stride,
                  const nj_epf *epf) {
    static const uint32_t step_pad[3] = {3, 2, 1};
    epf_ring ring_a, ring_b;
    nj_buf_u8 cm;
    const uint8_t *copy_map;
    const uint32_t bw = (w + 7) / 8, bh = (h + 7) / 8;
    int steps[3], nsteps = 0, i;
    uint32_t lag[4], t, t_end;

    epf_ring_zero(&ring_a);
    epf_ring_zero(&ring_b);
    if (!epf->enabled || w == 0 || h == 0) return 0;

    if (epf->iters == 3) steps[nsteps++] = 0;
    steps[nsteps++] = 1;
    if (epf->iters >= 2) steps[nsteps++] = 2;

    /* Pass i reads the plane when i is even and ring a when it is odd; an
       odd pass count leaves the last output in ring b. `keep` is how far
       behind the newest row the reader of a ring still looks. */
    if (nsteps > 1 &&
        epf_ring_init(ctx, &ring_a, stride, 6, NJ_EPF_NCH(gray)) != 0)
        return -1;
    if ((nsteps & 1) &&
        epf_ring_init(ctx, &ring_b, stride, 3, NJ_EPF_NCH(gray)) != 0)
        return -1;

    /* Row 0 of the map is all zeros, for a pass whose unfiltered blocks are
       already where they belong; the rest marks, per block, an unfiltered
       block that touches a filtered one, which is all pass 1 or 2 can reach
       from a filtered sample. */
    {
        size_t n;
        uint32_t x, y;
        uint8_t *map;
        if (!nj_size_mul(bw, (size_t)bh + 1, &n)) return -1;
        if (nj_buf_alloc_u8(ctx, &cm, n) != 0) return -1;
        map = nj_u8s(&cm);
        for (y = 0; y < bh; y++) {
            uint8_t *halo = map + (size_t)(y + 1) * bw;
            uint32_t y0 = y ? y - 1 : 0, y1 = NJ_MIN(y + 1, bh - 1);
            for (x = 0; x < bw; x++) {
                uint32_t x0 = x ? x - 1 : 0, x1 = NJ_MIN(x + 1, bw - 1);
                uint32_t xx, yy;
                for (yy = y0; yy <= y1 && !halo[x]; yy++) {
                    const float *srow = sigma + (size_t)yy * sigma_stride;
                    for (xx = x0; xx <= x1; xx++) {
                        if (srow[xx] != 0.0f) { halo[x] = 1; break; }
                    }
                }
            }
        }
    }

    copy_map = nj_u8s(&cm);
    lag[0] = 0;
    for (i = 1; i < nsteps; i++) {
        lag[i] = lag[i - 1] +
                 NJ_MAX(step_pad[steps[i - 1]], step_pad[steps[i]]);
    }
    lag[nsteps] = lag[nsteps - 1] + step_pad[steps[nsteps - 1]];
    t_end = h + lag[nsteps];

    for (t = 0; t < t_end; t++) {
        for (i = 0; i < nsteps; i++) {
            uint32_t y = t - lag[i];
            int to_plane = (i & 1) != 0;
            int last = i + 1 == nsteps;
            int r;
            if (t < lag[i] || y >= h) continue;
            if (to_plane) {
                r = epf_pass(&ring_a.p, plane, w, h, stride, sigma,
                             sigma_stride, epf, steps[i], copy_map, 0, y,
                             y + 1, gray);
            } else if (last) {
                epf_ring_advance(&ring_b, y, stride);
                r = epf_pass(plane, &ring_b.p, w, h, stride, sigma,
                             sigma_stride, epf, steps[i], copy_map, 0, y,
                             y + 1, gray);
            } else {
                /* Only a ring that a later pass reads needs the rim. */
                epf_ring_advance(&ring_a, y, stride);
                r = epf_pass(plane, &ring_a.p, w, h, stride, sigma,
                             sigma_stride, epf, steps[i], copy_map + bw, bw,
                             y, y + 1, gray);
            }
            if (r != 0) return -1;
        }
        if ((nsteps & 1) && t >= lag[nsteps] && t - lag[nsteps] < h) {
            epf_copy_active_row(plane, &ring_b.p, NJ_EPF_NCH(gray), w,
                                t - lag[nsteps], stride, sigma, sigma_stride);
        }
    }
    return 0;
}
