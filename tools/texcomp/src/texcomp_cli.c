/*
 * TinyEXR texcomp CLI.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE
#include "safec.h"
#include "texcomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <glob.h>
#endif

#ifdef TEXCOMP_HAVE_ASTCENC
/* Vendored Arm astcenc backend (deps/astcenc, Apache-2.0); its public API
 * has C linkage, so the pure-C CLI can drive it directly. */
#include "astcenc.h"

#if !defined(__STDC_NO_THREADS__) && !defined(TC_NO_THREADS) && \
    !defined(_WIN32)
#include <threads.h>
#define TC_CLI_HAVE_THREADS 1
#endif

#ifdef TC_CLI_HAVE_THREADS
struct tc_cli_astcenc_job {
    struct astcenc_context *ctx;
    const struct astcenc_image *img;
    const struct astcenc_swizzle *swz;
    uint8_t *out;
    size_t out_size;
    unsigned int index;
    int status;
};

static int tc_cli_astcenc_worker(void *arg) {
    struct tc_cli_astcenc_job *job = (struct tc_cli_astcenc_job *)arg;
    job->status = astcenc_compress_image(job->ctx, (struct astcenc_image *)job->img,
                                         job->swz, job->out, job->out_size,
                                         job->index) == ASTCENC_SUCCESS
                      ? 0
                      : 1;
    return 0;
}
#endif

static tc_result tc_cli_astcenc_compress(const uint8_t *rgba, uint32_t w,
                                         uint32_t h,
                                         const tc_astc_options *opt,
                                         uint8_t *out, size_t out_size) {
    static const float presets[3] = {ASTCENC_PRE_FASTEST, ASTCENC_PRE_MEDIUM,
                                     ASTCENC_PRE_THOROUGH};
    struct astcenc_config cfg;
    struct astcenc_context *ctx = NULL;
    struct astcenc_image img;
    const struct astcenc_swizzle swz = {ASTCENC_SWZ_R, ASTCENC_SWZ_G,
                                        ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    void *slice = (void *)rgba;
    int q = opt->quality < 0 ? 0 : (opt->quality > 2 ? 2 : opt->quality);
    tc_result tr = TC_SUCCESS;
    if (astcenc_config_init(opt->srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR,
                            opt->block_x, opt->block_y, 1u, presets[q], 0,
                            &cfg) != ASTCENC_SUCCESS)
        return TC_ERROR_UNSUPPORTED;
    /* Error-weighted ASTC: forward per-channel weights to astcenc. */
    if (opt->channel_weights[0] || opt->channel_weights[1] ||
        opt->channel_weights[2] || opt->channel_weights[3]) {
        cfg.cw_r_weight = opt->channel_weights[0];
        cfg.cw_g_weight = opt->channel_weights[1];
        cfg.cw_b_weight = opt->channel_weights[2];
        cfg.cw_a_weight = opt->channel_weights[3];
    }
    {
        unsigned int nthreads = opt->threads > 0 ? (unsigned int)opt->threads : 1u;
#ifndef TC_CLI_HAVE_THREADS
        nthreads = 1u;
#endif
        if (nthreads > 64u) nthreads = 64u;
        if (astcenc_context_alloc(&cfg, nthreads, &ctx, NULL) !=
            ASTCENC_SUCCESS)
            return TC_ERROR_OUT_OF_MEMORY;
        img.dim_x = w;
        img.dim_y = h;
        img.dim_z = 1u;
        img.data_type = ASTCENC_TYPE_U8;
        img.data = &slice;
#ifdef TC_CLI_HAVE_THREADS
        if (nthreads > 1u) {
            struct tc_cli_astcenc_job jobs[64];
            thrd_t tids[64];
            unsigned int t, spawned = 0;
            for (t = 0; t < nthreads; ++t) {
                jobs[t].ctx = ctx;
                jobs[t].img = &img;
                jobs[t].swz = &swz;
                jobs[t].out = out;
                jobs[t].out_size = out_size;
                jobs[t].index = t;
                jobs[t].status = 0;
            }
            for (t = 1; t < nthreads; ++t) {
                if (thrd_create(&tids[t], tc_cli_astcenc_worker, &jobs[t]) !=
                    thrd_success) {
                    /* astcenc requires all workers; fail hard rather than
                     * deadlock its internal barrier. */
                    fprintf(stderr, "texcomp: thread spawn failed\n");
                    exit(1);
                }
                ++spawned;
            }
            tc_cli_astcenc_worker(&jobs[0]);
            for (t = 1; t <= spawned; ++t) {
                int rr;
                thrd_join(tids[t], &rr);
            }
            for (t = 0; t < nthreads; ++t)
                if (jobs[t].status) tr = TC_ERROR_UNSUPPORTED;
        } else
#endif
        if (astcenc_compress_image(ctx, &img, &swz, out, out_size, 0u) !=
            ASTCENC_SUCCESS)
            tr = TC_ERROR_UNSUPPORTED;
        astcenc_context_free(ctx);
        return tr;
    }
}
#endif

/* Collected CLI options, visible to both ASTCENC and non-ASTCENC builds. */
struct cli_opts;
static int encode_one(const char *__null_terminated in, const char *__null_terminated out,
                       const struct cli_opts *opts);

#include "exr.h"
#include "tinyexr_zstd.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../../../examples/common/stb_image.h"

/* Input file list: one heap array of fixed-capacity paths. */
#define CLI_MAX_FILES 1024
#define CLI_PATH_MAX 4096
typedef char cli_path[CLI_PATH_MAX];

/* Owned pixel buffers: the loaders fill one field, callers keep a borrow. */
typedef struct cli_buf8 { uint8_t *_Owned _Nullable data; } cli_buf8;
typedef struct cli_buff { float *_Owned _Nullable data; } cli_buff;

__unsafe static cli_path *__counted_by(n) files_alloc(size_t n) {
    return __unsafe_forge_bidi_indexable(cli_path *, malloc(n * sizeof(cli_path)),
                                        n);
}

#if !defined(_WIN32)
__unsafe static int cli_glob(const char *_Noescape pattern, glob_t *out) {
    return glob(pattern, GLOB_NOCHECK | GLOB_TILDE, NULL, out);
}

__unsafe static void cli_globfree(glob_t *g) { globfree(g); }
#endif

/* Audited bridges: pointer re-views and calls into APIs whose declarations
 * (legacy or third-party) carry no Safe C ownership contract. */
static const char *__null_terminated cli_cstr(const char *p) {
    __unsafe { return __unsafe_forge_null_terminated(const char *, p); }
}
static const char *__unsafe_indexable cli_uindex(const char *p) {
    __unsafe { return (const char *__unsafe_indexable)p; }
}
__unsafe static const char *_Static res_str(tc_result r) {
    return tc_result_string(r);
}
__unsafe static unsigned char *png_load(const char *path, int *x, int *y,
                                        int *n, int req) {
    return stbi_load(path, x, y, n, req);
}
__unsafe static void png_free(void *_Owned _Nullable p) { stbi_image_free(p); }
__unsafe static size_t zstd_compress(void *dst, size_t cap, const void *src,
                                     size_t n, int level) {
    return tinyexr_zstd_compress(dst, cap, src, n, level);
}
__unsafe static void cli_bc7_options_init(tc_bc7_options *o) {
    tc_bc7_options_init(o);
}
__unsafe static size_t astc_size(uint32_t w, uint32_t h,
                                 const tc_astc_options *o) {
    return tc_astc_compressed_size(w, h, o);
}
__unsafe static tc_result bc7_compress(const uint8_t *_Nullable rgba,
                                       uint32_t w, uint32_t h, size_t stride,
                                       const tc_bc7_options *o, uint8_t *out,
                                       size_t os) {
    return tc_bc7_compress_rgba8(rgba, w, h, stride, o, out, os);
}
__unsafe static size_t zstd_decompress(void *dst, size_t cap, const void *src,
                                       size_t n) {
    return tinyexr_zstd_decompress(dst, cap, src, n);
}
__unsafe static tc_result uni_transcode_bc7(const uint8_t *u, uint32_t w,
                                            uint32_t h, uint8_t *ob,
                                            size_t sz) {
    return tc_uni_transcode_bc7(u, w, h, ob, sz);
}
__unsafe static tc_result uni_transcode_bc1(const uint8_t *u, uint32_t w,
                                            uint32_t h, uint8_t *ob,
                                            size_t sz) {
    return tc_uni_transcode_bc1(u, w, h, ob, sz);
}
__unsafe static tc_result uni_transcode_astc(const uint8_t *u, uint32_t w,
                                             uint32_t h, uint8_t *ob,
                                             size_t sz) {
    return tc_uni_transcode_astc(u, w, h, ob, sz);
}
__unsafe static tc_result uni_transcode_etc2(const uint8_t *u, uint32_t w,
                                             uint32_t h, int rgba,
                                             uint8_t *ob, size_t sz) {
    return tc_uni_transcode_etc2(u, w, h, rgba, ob, sz);
}

/* Owning buffers used by the CLI's mip/UNI plumbing. */
typedef struct cli_blob {
    size_t size;
    uint8_t *_Owned _Nullable __counted_by(size) data;
} cli_blob;

typedef struct cli_mip {
    uint32_t w, h;
    size_t size;
    uint8_t *_Owned _Nullable __counted_by(size) data;
} cli_mip;

/* The legacy exr_part exposes pointer tables (channels, images); these audited
 * accessors are the only places that index them. */
__unsafe static exr_channel part_channel(const exr_part *part, int32_t i) {
    const exr_channel *__unsafe_indexable chans =
        (const exr_channel *__unsafe_indexable)part->header.channels;
    return chans[i];
}

__unsafe static exr_part *image_part(exr_image *img, int32_t i) {
    exr_part *__unsafe_indexable parts =
        (exr_part *__unsafe_indexable)img->parts;
    return __unsafe_forge_single(exr_part *, parts + i);
}

static int ends_with(const char *s, const char *suffix) {
    size_t ns = 0, nf = 0, i;
    const char *__unsafe_indexable a = cli_uindex(s);
    const char *__unsafe_indexable b = cli_uindex(suffix);
    if (!s || !suffix) return 0;
    __unsafe {
        while (a[ns]) ++ns;
        while (b[nf]) ++nf;
        if (ns >= nf) {
            for (i = 0; i <= nf; ++i)
                if (a[ns - nf + i] != b[i]) return 0;
            return 1;
        }
    }
    return 0;
}

static int channel_index(const exr_part *part, const char *name) {
    int32_t i;
    for (i = 0; i < part->header.num_channels; ++i) {
        exr_channel ch = part_channel(part, i);
        if (strcmp(ch.name, name) == 0) return (int)i;
    }
    return -1;
}

__unsafe static float read_exr_sample(const exr_part *part, int ch,
                                      size_t idx) {
    exr_pixel_type t = part_channel(part, ch).pixel_type;
    size_t n = (size_t)part->width * (size_t)part->height;
    void *__unsafe_indexable *__unsafe_indexable imgs =
        (void *__unsafe_indexable *__unsafe_indexable)part->images;
    const uint8_t *__unsafe_indexable plane =
        (const uint8_t *__unsafe_indexable)imgs[ch];
    uint32_t i;
    if (idx >= n) return 0.0f;
    if (t == EXR_PIXEL_UINT) {
        union { uint32_t u; uint8_t b[4]; } cv;
        for (i = 0; i < 4u; ++i) cv.b[i] = plane[idx * 4u + i];
        return (float)cv.u / 255.0f;
    }
    if (t == EXR_PIXEL_HALF) {
        union { uint16_t h; uint8_t b[2]; } cv;
        float f;
        for (i = 0; i < 2u; ++i) cv.b[i] = plane[idx * 2u + i];
        exr_half_to_float(&cv.h, &f, 1);
        return f;
    }
    {
        union { float f; uint8_t b[4]; } cv;
        for (i = 0; i < 4u; ++i) cv.b[i] = plane[idx * 4u + i];
        return cv.f;
    }
}

static uint8_t to_u8(float f) {
    int v;
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    v = (int)(f * 255.0f + 0.5f);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)v;
}

__unsafe static tc_result load_exr_rgba(const char *path, int part_index, cli_buf8 *dst,
                               uint32_t *w, uint32_t *h) {
    exr_image img;
    exr_part *part;
    int r, g, b, a;
    size_t i, n;
    exr_result er;
    memset(&img, 0, sizeof(img));
    er = exr_load_from_file(path, NULL, &img);
    if (!EXR_OK(er)) return TC_ERROR_CORRUPT;
    if (part_index < 0) part_index = 0;
    if (part_index >= img.num_parts) {
        exr_image_free(&img);
        return TC_ERROR_INVALID_ARGUMENT;
    }
    part = image_part(&img, part_index);
    if (part->is_deep || !part->images || part->width <= 0 || part->height <= 0) {
        exr_image_free(&img);
        return TC_ERROR_UNSUPPORTED;
    }
    r = channel_index(part, "R");
    g = channel_index(part, "G");
    b = channel_index(part, "B");
    a = channel_index(part, "A");
    if (r < 0 || g < 0 || b < 0) {
        exr_image_free(&img);
        return TC_ERROR_UNSUPPORTED;
    }
    n = (size_t)part->width * (size_t)part->height;
    dst->data = (uint8_t *)malloc(n * 4u);
    if (!dst->data) {
        exr_image_free(&img);
        return TC_ERROR_OUT_OF_MEMORY;
    }
    {
        uint8_t *__unsafe_indexable out = (uint8_t *__unsafe_indexable)dst->data;
        for (i = 0; i < n; ++i) {
            out[i * 4u + 0u] = to_u8(read_exr_sample(part, r, i));
            out[i * 4u + 1u] = to_u8(read_exr_sample(part, g, i));
            out[i * 4u + 2u] = to_u8(read_exr_sample(part, b, i));
            out[i * 4u + 3u] = a >= 0 ? to_u8(read_exr_sample(part, a, i)) : 255u;
        }
    }
    *w = (uint32_t)part->width;
    *h = (uint32_t)part->height;
    exr_image_free(&img);
    return TC_SUCCESS;
}

static tc_result load_png_rgba(const char *path, cli_buf8 *dst, uint32_t *w,
                               uint32_t *h) {
    int x, y, n;
    unsigned char *p = png_load(path, &x, &y, &n, 4);
    (void)n;
    if (!p) return TC_ERROR_CORRUPT;
    if (x <= 0 || y <= 0) {
        png_free(p);
        return TC_ERROR_CORRUPT;
    }
    dst->data = (uint8_t *)p;
    *w = (uint32_t)x;
    *h = (uint32_t)y;
    return TC_SUCCESS;
}

__unsafe static tc_result load_exr_rgbf(const char *path, int part_index, cli_buff *dst,
                               uint32_t *w, uint32_t *h) {
    exr_image img;
    exr_part *part;
    int r, g, b;
    size_t i, n;
    exr_result er;
    memset(&img, 0, sizeof(img));
    er = exr_load_from_file(path, NULL, &img);
    if (!EXR_OK(er)) return TC_ERROR_CORRUPT;
    if (part_index < 0) part_index = 0;
    if (part_index >= img.num_parts) {
        exr_image_free(&img);
        return TC_ERROR_INVALID_ARGUMENT;
    }
    part = image_part(&img, part_index);
    if (part->is_deep || !part->images || part->width <= 0 || part->height <= 0) {
        exr_image_free(&img);
        return TC_ERROR_UNSUPPORTED;
    }
    r = channel_index(part, "R");
    g = channel_index(part, "G");
    b = channel_index(part, "B");
    if (r < 0 || g < 0 || b < 0) {
        exr_image_free(&img);
        return TC_ERROR_UNSUPPORTED;
    }
    n = (size_t)part->width * (size_t)part->height;
    dst->data = (float *)malloc(n * 3u * sizeof(float));
    if (!dst->data) {
        exr_image_free(&img);
        return TC_ERROR_OUT_OF_MEMORY;
    }
    {
        float *__unsafe_indexable out = (float *__unsafe_indexable)dst->data;
        for (i = 0; i < n; ++i) {
            out[i * 3u + 0u] = read_exr_sample(part, r, i);
            out[i * 3u + 1u] = read_exr_sample(part, g, i);
            out[i * 3u + 2u] = read_exr_sample(part, b, i);
        }
    }
    *w = (uint32_t)part->width;
    *h = (uint32_t)part->height;
    exr_image_free(&img);
    return TC_SUCCESS;
}

/* Load an EXR as float RGBA (for HDR-alpha / CEM 15). A defaults to 1.0 when the
 * part has no alpha channel. */
__unsafe static tc_result load_exr_rgbaf(const char *path, int part_index, cli_buff *dst,
                                uint32_t *w, uint32_t *h) {
    exr_image img;
    exr_part *part;
    int r, g, b, a;
    size_t i, n;
    exr_result er;
    memset(&img, 0, sizeof(img));
    er = exr_load_from_file(path, NULL, &img);
    if (!EXR_OK(er)) return TC_ERROR_CORRUPT;
    if (part_index < 0) part_index = 0;
    if (part_index >= img.num_parts) {
        exr_image_free(&img);
        return TC_ERROR_INVALID_ARGUMENT;
    }
    part = image_part(&img, part_index);
    if (part->is_deep || !part->images || part->width <= 0 || part->height <= 0) {
        exr_image_free(&img);
        return TC_ERROR_UNSUPPORTED;
    }
    r = channel_index(part, "R");
    g = channel_index(part, "G");
    b = channel_index(part, "B");
    a = channel_index(part, "A");
    if (r < 0 || g < 0 || b < 0) {
        exr_image_free(&img);
        return TC_ERROR_UNSUPPORTED;
    }
    n = (size_t)part->width * (size_t)part->height;
    dst->data = (float *)malloc(n * 4u * sizeof(float));
    if (!dst->data) {
        exr_image_free(&img);
        return TC_ERROR_OUT_OF_MEMORY;
    }
    {
        float *__unsafe_indexable out = (float *__unsafe_indexable)dst->data;
        for (i = 0; i < n; ++i) {
            out[i * 4u + 0u] = read_exr_sample(part, r, i);
            out[i * 4u + 1u] = read_exr_sample(part, g, i);
            out[i * 4u + 2u] = read_exr_sample(part, b, i);
            out[i * 4u + 3u] = (a >= 0) ? read_exr_sample(part, a, i) : 1.0f;
        }
    }
    *w = (uint32_t)part->width;
    *h = (uint32_t)part->height;
    exr_image_free(&img);
    return TC_SUCCESS;
}

__unsafe static tc_result rgba_to_rgbf(const uint8_t *rgba, uint32_t w, uint32_t h,
                              cli_buff *dst) {
    size_t i, n = (size_t)w * (size_t)h;
    dst->data = (float *)malloc(n * 3u * sizeof(float));
    if (!dst->data) return TC_ERROR_OUT_OF_MEMORY;
    {
        float *__unsafe_indexable out = (float *__unsafe_indexable)dst->data;
        const uint8_t *__unsafe_indexable in = (const uint8_t *__unsafe_indexable)rgba;
        for (i = 0; i < n; ++i) {
            out[i * 3u + 0u] = (float)in[i * 4u + 0u] / 255.0f;
            out[i * 3u + 1u] = (float)in[i * 4u + 1u] / 255.0f;
            out[i * 3u + 2u] = (float)in[i * 4u + 2u] / 255.0f;
        }
    }
    return TC_SUCCESS;
}

static tc_result write_file(const char *path, const void *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) return TC_ERROR_IO;
    if (fwrite(data, 1, size, f) != size) {
        fclose(f);
        return TC_ERROR_IO;
    }
    if (fclose(f) != 0) return TC_ERROR_IO;
    return TC_SUCCESS;
}

/* --- xbc7: supercompressed BC7 (windowed RDO + zstd) ----------------------
 * Container: "XBC7" magic, then a 24-byte header, then a zstd frame holding the
 * raw RDO'd BC7 block stream. Transcoding is just a zstd decode back to a
 * standard BC7 stream, which any BC7 device/decoder reads directly. This is a
 * texcomp-native format, not Basis's XBC7 bitstream. */
#define XBC7_HDR 24u
static void xbc7_put32(uint8_t p[4], uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static uint32_t xbc7_get32(const uint8_t p[4]) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Encode RGBA -> RDO'd BC7 -> zstd -> .xbc7 file. */
static tc_result xbc7_encode(const uint8_t *rgba, uint32_t w, uint32_t h,
                             const tc_bc7_options *opt, const char *out_path,
                             const char *raw_path) {
    size_t bc7_size = tc_bc7_compressed_size(w, h), zbound, zc;
    uint8_t *_Owned _Nullable bc7, *_Owned _Nullable xf;
    tc_result tr;
    if (!bc7_size) return TC_ERROR_INVALID_ARGUMENT;
    bc7 = (uint8_t *)malloc(bc7_size);
    if (!bc7) return TC_ERROR_OUT_OF_MEMORY;
    tr = bc7_compress(rgba, w, h, (size_t)w * 4u, opt, bc7, bc7_size);
    if (tr != TC_SUCCESS) {
        free(bc7);
        return tr;
    }
    zbound = tinyexr_zstd_compress_bound(bc7_size);
    xf = (uint8_t *)malloc(XBC7_HDR + zbound);
    if (!xf) {
        free(bc7);
        return TC_ERROR_OUT_OF_MEMORY;
    }
    zc = zstd_compress(xf + XBC7_HDR, zbound, bc7, bc7_size, 19);
    if (tinyexr_zstd_is_error(zc)) {
        free(bc7);
        free(xf);
        return TC_ERROR_CORRUPT;
    }
    memcpy(xf, "XBC7", 4u);
    xf[4] = 1u;      /* version */
    xf[5] = 1u;      /* flags: zstd */
    xf[6] = 4u;      /* block_x */
    xf[7] = 4u;      /* block_y */
    xbc7_put32(xf + 8, w);
    xbc7_put32(xf + 12, h);
    xbc7_put32(xf + 16, (uint32_t)bc7_size);
    xbc7_put32(xf + 20, (uint32_t)zc);
    tr = write_file(out_path, xf, XBC7_HDR + zc);
    if (tr == TC_SUCCESS && raw_path)
        tr = write_file(raw_path, bc7, bc7_size);
    if (tr == TC_SUCCESS)
        printf("xbc7: %ux%u  rdo=%d  BC7=%zu -> xbc7=%zu (%.1f%%, %.3f bpp)\n", w,
               h, opt->rdo, bc7_size, (size_t)(XBC7_HDR + zc),
               100.0 * (double)(XBC7_HDR + zc) / (double)bc7_size,
               (double)(XBC7_HDR + zc) * 8.0 / ((double)w * h));
    free(bc7);
    free(xf);
    return tr;
}

/* Transcode a .xbc7 file back to a standard BC7 DDS (or raw .bc7). */
static tc_result xbc7_transcode(const char *in_path, const char *out_path,
                                const char *raw_path) {
    FILE *f = fopen(in_path, "rb");
    uint8_t hdr[XBC7_HDR];
    uint8_t *_Owned _Nullable comp = NULL, *_Owned _Nullable bc7 = NULL, *_Owned _Nullable dds = NULL;
    uint32_t w, h, raw_size, comp_size;
    size_t got, dds_size;
    tc_result tr = TC_ERROR_CORRUPT;
    tc_bc7_options bopt;
    if (!f) return TC_ERROR_IO;
    if (fread(hdr, 1u, XBC7_HDR, f) != XBC7_HDR || memcmp(hdr, "XBC7", 4u) != 0) {
        fclose(f);
        return TC_ERROR_CORRUPT;
    }
    w = xbc7_get32(hdr + 8);
    h = xbc7_get32(hdr + 12);
    raw_size = xbc7_get32(hdr + 16);
    comp_size = xbc7_get32(hdr + 20);
    comp = (uint8_t *)malloc(comp_size);
    bc7 = (uint8_t *)malloc(raw_size);
    if (!comp || !bc7) {
        fclose(f);
        free(comp);
        free(bc7);
        return TC_ERROR_OUT_OF_MEMORY;
    }
    got = fread(comp, 1u, comp_size, f);
    fclose(f);
    if (got != comp_size) goto done;
    if (zstd_decompress(bc7, raw_size, comp, comp_size) != raw_size)
        goto done;
    cli_bc7_options_init(&bopt);
    dds_size = tc_dds_bc7_size(w, h);
    dds = (uint8_t *)malloc(dds_size);
    if (!dds) {
        tr = TC_ERROR_OUT_OF_MEMORY;
        goto done;
    }
    tr = tc_dds_write_bc7_memory(bc7, w, h, &bopt, dds, dds_size);
    if (tr == TC_SUCCESS) tr = write_file(out_path, dds, dds_size);
    if (tr == TC_SUCCESS && raw_path) tr = write_file(raw_path, bc7, raw_size);
    if (tr == TC_SUCCESS)
        printf("xbc7 transcode: %ux%u -> BC7 DDS %zu bytes\n", w, h, dds_size);
done:
    free(comp);
    free(bc7);
    free(dds);
    return tr;
}

/* --- uni universal intermediate: KTX2 (Zstd-supercompressed) container ---- */

static void uni_put64(uint8_t p[8], uint64_t v) {
    xbc7_put32(p, (uint32_t)v);
    xbc7_put32(p + 4, (uint32_t)(v >> 32));
}
static uint64_t uni_get64(const uint8_t p[8]) {
    return (uint64_t)xbc7_get32(p) | ((uint64_t)xbc7_get32(p + 4) << 32);
}
static uint8_t *_Owned _Nullable __counted_by(*out_size)
read_whole_file(const char *path, size_t *out_size) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *_Owned _Nullable buf;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    buf = (uint8_t *)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *out_size = (size_t)sz;
    return buf;
}

#define UNI_MAX_LEVELS 16

static uint16_t uni_get16(const uint8_t p[2]) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Reverse encode_uni_basis: reconstruct the raw uni block stream (kept for
 * old UBAS-wrapped files that may still exist on disk). */
__unsafe static tc_result decode_uni_basis(const uint8_t *__counted_by(size) buf,
                                           size_t size, cli_mip *out) {
    size_t nblocks, i;
    uint32_t nep, nsel;
    int epb, selb;
    const uint8_t *p = buf, *epcb, *selcb, *epidx, *selidx;
    uint8_t *uni;
    uint8_t *__unsafe_indexable uv;
    if (size < 18u || memcmp(buf, "UBAS", 4) != 0) return TC_ERROR_CORRUPT;
    p += 4; nblocks = xbc7_get32(p); p += 4; nep = xbc7_get32(p); p += 4; nsel = xbc7_get32(p); p += 4;
    epb = *p++; selb = *p++;
    epcb = p; p += (size_t)nep * 8u;
    selcb = p; p += (size_t)nsel * 8u;
    epidx = p; p += nblocks * (size_t)epb;
    selidx = p; p += nblocks * (size_t)selb;
    if ((size_t)(p - buf) > size) return TC_ERROR_CORRUPT;
    uni = (uint8_t *)malloc(nblocks * 16u);
    if (!uni) return TC_ERROR_OUT_OF_MEMORY;
    uv = (uint8_t *__unsafe_indexable)uni;
    for (i = 0; i < nblocks; ++i) {
        uint32_t ei = epb == 1 ? epidx[i] : uni_get16(epidx + i * 2u);
        uint32_t si = selb == 1 ? selidx[i] : uni_get16(selidx + i * 2u);
        size_t k;
        if (ei >= nep || si >= nsel) { free(uni); return TC_ERROR_CORRUPT; }
        for (k = 0; k < 8u; ++k) uv[i * 16u + k] = epcb[(size_t)ei * 8u + k];
        for (k = 0; k < 8u; ++k)
            uv[i * 16u + 8u + k] = selcb[(size_t)si * 8u + k];
    }
    out->size = nblocks * 16u;
    out->data = uni;
    return TC_SUCCESS;
}

/* Box-filter (2x2, from previous level) mip chain of an RGBA8 image. Fills
 * levels[]/lw[]/lh[] (each level malloc'd) and returns the level count. */
static uint8_t *_Owned _Nullable __counted_by(n) cli_alloc(size_t n) {
    __unsafe {
        return __unsafe_forge_bidi_indexable(uint8_t *, (uint8_t *)malloc(n), n);
    }
}

static uint8_t *_Owned _Nullable __counted_by(n) cli_calloc(size_t n) {
    __unsafe {
        return __unsafe_forge_bidi_indexable(uint8_t *,
                                             (uint8_t *)calloc(1, n), n);
    }
}

/* Option initialisers live in other translation units and are declared
 * through the legacy internal header with no ownership contract. */
__unsafe static void cli_astc_options_init(tc_astc_options *o) {
    tc_astc_options_init(o);
}

__unsafe static int build_mips(const uint8_t *base, uint32_t w, uint32_t h,
                               cli_mip *__counted_by(cap) levels, int cap) {
    int n = 1, l;
    uint32_t x, y, c, m = w > h ? w : h;
    const uint8_t *__unsafe_indexable bv = (const uint8_t *__unsafe_indexable)base;
    while (m > 1u) { m >>= 1; ++n; }
    if (n > cap) n = cap;
    {
        size_t sz = (size_t)w * h * 4u;
        uint8_t *_Owned _Nullable d0 = cli_alloc(sz);
        if (!d0) return 0;
        levels[0] = (cli_mip){w, h, sz, d0};
    }
    {
        uint8_t *__unsafe_indexable d =
            (uint8_t *__unsafe_indexable)levels[0].data;
        size_t sz = levels[0].size, i;
        for (i = 0; i < sz; ++i) d[i] = bv[i];
    }
    for (l = 1; l < n; ++l) {
        uint32_t pw = levels[l - 1].w, ph = levels[l - 1].h;
        uint32_t cw = pw > 1u ? pw >> 1 : 1u, ch = ph > 1u ? ph >> 1 : 1u;
        const uint8_t *__unsafe_indexable p =
            (const uint8_t *__unsafe_indexable)levels[l - 1].data;
        size_t sz = (size_t)cw * ch * 4u;
        uint8_t *_Owned _Nullable d = cli_alloc(sz);
        if (!d) {
            while (--l >= 0) free(levels[l].data);
            return 0;
        }
        levels[l] = (cli_mip){cw, ch, sz, d};
        for (y = 0; y < ch; ++y)
            for (x = 0; x < cw; ++x) {
                uint32_t x0 = 2u * x, x1 = x0 + 1u < pw ? x0 + 1u : pw - 1u;
                uint32_t y0 = 2u * y, y1 = y0 + 1u < ph ? y0 + 1u : ph - 1u;
                uint8_t *__unsafe_indexable o =
                    (uint8_t *__unsafe_indexable)levels[l].data +
                    ((size_t)y * cw + x) * 4u;
                for (c = 0; c < 4u; ++c)
                    o[c] = (uint8_t)((p[((size_t)y0 * pw + x0) * 4u + c] +
                                      p[((size_t)y0 * pw + x1) * 4u + c] +
                                      p[((size_t)y1 * pw + x0) * 4u + c] +
                                      p[((size_t)y1 * pw + x1) * 4u + c] + 2u) / 4u);
            }
    }
    return n;
}

/* Write uni levels as standard ASTC 4x4 KTX2 with Zstd supercompression.
 * Each mip level is Zstd-compressed independently; data is packed smallest-first
 * (KTX2 convention). Uni blocks are valid ASTC; they are not Basis UASTC. */
static tc_result write_uni_ktx2(
    const char *path, const cli_mip *__counted_by(nlevels) levels, int nlevels,
    int basis, float rdo) {
    static const uint8_t id[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32,
                                   0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    cli_blob comp[UNI_MAX_LEVELS] = {{0, NULL}};
    uint8_t *_Owned _Nullable ktx = NULL;
    size_t dfd_off, dfd_len = 44u, data_base, cursor, total;
    uint64_t loff[UNI_MAX_LEVELS];
    int l;
    tc_result r = TC_SUCCESS;
    (void)basis; (void)rdo; /* Codebook layer removed from the private uni layout. */
    for (l = 0; l < nlevels; ++l) {
        const uint8_t *src = levels[l].data;
        size_t src_size = levels[l].size, bound;
        if (!src) { r = TC_ERROR_INVALID_ARGUMENT; goto done; }
        bound = tinyexr_zstd_compress_bound(src_size);
        {
            uint8_t *_Owned _Nullable cd = cli_alloc(bound);
            size_t csz;
            if (!cd) { r = TC_ERROR_OUT_OF_MEMORY; goto done; }
            csz = zstd_compress(cd, bound, src, src_size, 19);
            if (tinyexr_zstd_is_error(csz)) {
                free(cd);
                r = TC_ERROR_UNSUPPORTED;
                goto done;
            }
            comp[l] = (cli_blob){csz, cd};
        }
    }
    dfd_off = 80u + (size_t)nlevels * 24u;
    data_base = dfd_off + dfd_len;
    cursor = data_base; /* supercompressed: tightly packed, smallest-first */
    for (l = nlevels - 1; l >= 0; --l) {
        loff[l] = cursor;
        cursor += comp[l].size;
    }
    total = cursor;
    ktx = cli_calloc(total);
    if (!ktx) { r = TC_ERROR_OUT_OF_MEMORY; goto done; }
    memcpy(ktx, id, 12);
    xbc7_put32(ktx + 12, 157u);            /* ASTC_4x4_UNORM_BLOCK */
    xbc7_put32(ktx + 16, 1u);              /* typeSize */
    xbc7_put32(ktx + 20, levels[0].w);
    xbc7_put32(ktx + 24, levels[0].h);
    xbc7_put32(ktx + 36, 1u);              /* faceCount */
    xbc7_put32(ktx + 40, (uint32_t)nlevels);
    xbc7_put32(ktx + 44, 2u);              /* Zstandard */
    xbc7_put32(ktx + 48, (uint32_t)dfd_off);
    xbc7_put32(ktx + 52, dfd_len);
    for (l = 0; l < nlevels; ++l) {
        uint8_t *e = ktx + 80u + (size_t)l * 24u;
        uni_put64(e + 0, loff[l]);
        uni_put64(e + 8, comp[l].size);      /* byteLength (compressed) */
        uni_put64(e + 16, levels[l].size);   /* uncompressedByteLength */
    }
    xbc7_put32(ktx + dfd_off, 44u);
    xbc7_put32(ktx + dfd_off + 8, 2u | (40u << 16));
    ktx[dfd_off + 12] = 162u; ktx[dfd_off + 13] = 1u; ktx[dfd_off + 14] = 1u;
    ktx[dfd_off + 16] = 3u; ktx[dfd_off + 17] = 3u; ktx[dfd_off + 20] = 16u;
    ktx[dfd_off + 30] = 127u; xbc7_put32(ktx + dfd_off + 40, 0xffffffffu);
    for (l = 0; l < nlevels; ++l) {
        const uint8_t *cd = comp[l].data;
        if (!cd) { r = TC_ERROR_OUT_OF_MEMORY; goto done; }
        memcpy(ktx + loff[l], cd, comp[l].size);
    }
    r = write_file(path, ktx, total);
    if (r == TC_SUCCESS)
        printf("wrote %s (uni as ASTC 4x4 KTX2, %d mip levels, Zstd, %zu bytes)\n",
               path, nlevels, total);
done:
    for (l = 0; l < nlevels; ++l) free(comp[l].data);
    free(ktx);
    return r;
}

/* Read all uni levels back from a KTX2 (Zstd-decompressed). Returns level count
 * or -1; fills uni[]/uni_sizes[]/lw[]/lh[] (each level malloc'd). */
static int read_uni_ktx2(const char *path,
                         cli_mip *__counted_by(cap) levels, int cap) {
    size_t fsz;
    uint8_t *_Owned _Nullable buf = read_whole_file(path, &fsz);
    uint32_t pw, ph;
    int nlevels, l;
    if (!buf) return -1;
    if (fsz < 80u ||
        (xbc7_get32(buf + 12) != 157u && xbc7_get32(buf + 12) != 158u) ||
        xbc7_get32(buf + 44) != 2u) {
        free(buf); return -1;
    }
    nlevels = (int)xbc7_get32(buf + 40);
    if (nlevels < 1 || nlevels > cap || fsz < 80u + (size_t)nlevels * 24u) { free(buf); return -1; }
    pw = xbc7_get32(buf + 20); ph = xbc7_get32(buf + 24);
    for (l = 0; l < nlevels; ++l) {
        const uint8_t *e = buf + 80u + (size_t)l * 24u;
        uint64_t off = uni_get64(e), clen = uni_get64(e + 8), ulen = uni_get64(e + 16);
        size_t dec;
        uint8_t *_Owned _Nullable dbuf;
        levels[l].w = pw >> l ? pw >> l : 1u;
        levels[l].h = ph >> l ? ph >> l : 1u;
        dbuf = cli_alloc((size_t)ulen);
        if (off + clen > fsz || ulen == 0 || !dbuf) {
            while (--l >= 0) free(levels[l].data);
            free(buf);
            return -1;
        }
        dec = zstd_decompress(dbuf, (size_t)ulen, buf + off, (size_t)clen);
        if (tinyexr_zstd_is_error(dec) || dec != ulen) {
            free(dbuf);
            while (--l >= 0) free(levels[l].data);
            free(buf);
            return -1;
        }
        /* codebook layer (Basis-style) is nested inside the Zstd frame. */
        if (ulen >= 4u && memcmp(dbuf, "UBAS", 4) == 0) {
            tc_result dr = decode_uni_basis(dbuf, (size_t)ulen, &levels[l]);
            free(dbuf);
            if (dr != TC_SUCCESS) {
                while (--l >= 0) free(levels[l].data);
                free(buf);
                return -1;
            }
        } else {
            uint32_t lwv = levels[l].w, lhv = levels[l].h;
            levels[l] = (cli_mip){lwv, lhv, (size_t)ulen, dbuf};
        }
    }
    free(buf);
    return nlevels;
}

/* Transcode one uni level into `out` (owned target blocks). */
static tc_result transcode_uni_level(const uint8_t *ubuf, uint32_t uw,
                                     uint32_t uh, const char *format,
                                     cli_blob *out) {
    uint8_t *_Owned _Nullable ob;
    size_t sz = 0;
    tc_result tr;
    int kind;
    if (!strcmp(format, "bc7")) {
        kind = 0;
        sz = tc_bc7_compressed_size(uw, uh);
    } else if (!strcmp(format, "bc1") || !strcmp(format, "dxt1")) {
        kind = 1;
        sz = tc_bc1_compressed_size(uw, uh);
    } else if (!strcmp(format, "astc")) {
        tc_astc_options ao;
        cli_astc_options_init(&ao);
        ao.block_x = 4;
        ao.block_y = 4;
        ao.uastc = 1;
        kind = 2;
        sz = astc_size(uw, uh, &ao);
    } else if (!strcmp(format, "etc2") || !strcmp(format, "etc2_rgba")) {
        kind = 3;
        sz = tc_etc2_rgba_compressed_size(uw, uh);
    } else {
        fprintf(stderr, "texcomp: --format for uni transcode must be bc7|bc1|astc|etc2\n");
        return TC_ERROR_INVALID_ARGUMENT;
    }
    ob = cli_alloc(sz);
    if (!ob) return TC_ERROR_OUT_OF_MEMORY;
    switch (kind) {
        case 0: tr = uni_transcode_bc7(ubuf, uw, uh, ob, sz); break;
        case 1: tr = uni_transcode_bc1(ubuf, uw, uh, ob, sz); break;
        case 2: tr = uni_transcode_astc(ubuf, uw, uh, ob, sz); break;
        default: tr = uni_transcode_etc2(ubuf, uw, uh, 1, ob, sz); break;
    }
    if (tr != TC_SUCCESS) {
        free(ob);
        return tr;
    }
    *out = (cli_blob){sz, ob};
    return TC_SUCCESS;
}

typedef struct cli_opts {
    const char *__null_terminated _Static format;
    int part; int hdr_alpha; int uni_basis; float uni_rdo;
    const char *__null_terminated _Static raw;
    tc_bc7_options bc7; tc_bc1_options bc1; tc_bc3_options bc3;
    tc_bc5_options bc5; tc_bc6h_options bc6h;
    tc_etc2_options etc2; tc_astc_options astc;
    int use_arm_encoder; int progress;
} cli_opts;

static int encode_one(const char *__null_terminated in, const char *__null_terminated out,
                       const struct cli_opts *opts) {
    cli_buf8 rgba_b = {NULL};
    cli_buff rgbf_b = {NULL}, rgbaf_b = {NULL};
    uint8_t *rgba;
    uint8_t *compressed = NULL, *container = NULL;
    float *rgbf, *rgbaf;
    uint32_t w = 0, h = 0;
    size_t compressed_size, container_size;
    tc_result tr;
    int part = opts->part;
    const char *format = opts->format;
    int hdr_alpha = opts->hdr_alpha;

    if (ends_with(in, ".xbc7")) {
        tr = xbc7_transcode(in, out, opts->raw);
        if (tr != TC_SUCCESS)
            fprintf(stderr, "texcomp: xbc7 transcode failed: %s\n",
                    res_str(tr));
        return tr == TC_SUCCESS ? 0 : 1;
    }

    if (ends_with(in, ".uni") || ends_with(in, ".ktx2")) {
        cli_mip ulev[UNI_MAX_LEVELS] = {{0, 0, 0, NULL}};
        cli_blob blocks[UNI_MAX_LEVELS] = {{0, NULL}};
        uint8_t *_Owned _Nullable cat = NULL;
        size_t total = 0;
        int nl = 0, l;
        if (ends_with(in, ".ktx2")) {
            nl = read_uni_ktx2(in, ulev, UNI_MAX_LEVELS);
            if (nl < 1) { fprintf(stderr, "texcomp: %s is not a uni KTX2\n", in); return 1; }
        } else {
            size_t fsz;
            uint8_t *_Owned _Nullable raw = read_whole_file(in, &fsz);
            if (!raw || fsz < 12u || memcmp(raw, "TUN2", 4) != 0) { free(raw); fprintf(stderr, "texcomp: not a .uni file (expected TUN2 magic)\n"); return 1; }
            size_t usz0 = fsz - 12u;
            uint8_t *_Owned _Nullable d0 = cli_alloc(usz0);
            if (d0) memcpy(d0, raw + 12u, usz0);
            ulev[0] = (cli_mip){xbc7_get32(raw + 4), xbc7_get32(raw + 8),
                                d0 ? usz0 : 0u, d0};
            free(raw);
            if (!ulev[0].data) return 1;
            nl = 1;
        }
        tr = TC_SUCCESS;
        for (l = 0; l < nl; ++l) {
            const uint8_t *ud = ulev[l].data;
            if (!ud) { tr = TC_ERROR_INVALID_ARGUMENT; break; }
            tr = transcode_uni_level(ud, ulev[l].w, ulev[l].h, format,
                                     &blocks[l]);
            if (tr != TC_SUCCESS) break;
            total += blocks[l].size;
        }
        if (tr == TC_SUCCESS) {
            cat = cli_alloc(total ? total : 1u);
            if (cat) {
                size_t off = 0;
                for (l = 0; l < nl; ++l) {
                    const uint8_t *bd = blocks[l].data;
                    if (!bd) { tr = TC_ERROR_INVALID_ARGUMENT; break; }
                    memcpy(cat + off, bd, blocks[l].size);
                    off += blocks[l].size;
                }
                tr = write_file(out, cat, total);
            } else tr = TC_ERROR_OUT_OF_MEMORY;
        }
        if (tr == TC_SUCCESS)
            printf("converted uni %s -> %s (%s, %d level%s, %zu bytes)\n", in,
                   out, format, nl, nl == 1 ? "" : "s", total);
        else fprintf(stderr, "texcomp: uni transcode failed\n");
        for (l = 0; l < nl; ++l) { free(blocks[l].data); free(ulev[l].data); }
        free(cat);
        return tr == TC_SUCCESS ? 0 : 1;
    }

    if (strcmp(format, "bc6h") == 0 && ends_with(in, ".exr")) {
        tr = load_exr_rgbf(in, part, &rgbf_b, &w, &h);
    } else if ((strcmp(format, "astc_hdr") == 0 && hdr_alpha && ends_with(in, ".exr"))) {
        tr = load_exr_rgbaf(in, part, &rgbaf_b, &w, &h);
    } else if (strcmp(format, "astc_hdr") == 0 && ends_with(in, ".exr")) {
        tr = load_exr_rgbf(in, part, &rgbf_b, &w, &h);
    } else {
        if (ends_with(in, ".png")) tr = load_png_rgba(in, &rgba_b, &w, &h);
        else if (ends_with(in, ".exr")) tr = load_exr_rgba(in, part, &rgba_b, &w, &h);
        else tr = TC_ERROR_UNSUPPORTED;
    }
    if (tr != TC_SUCCESS) {
        fprintf(stderr, "texcomp: load failed: %s\n", res_str(tr));
        return 1;
    }
    rgba = rgba_b.data;
    rgbf = rgbf_b.data;
    rgbaf = rgbaf_b.data;

    /* xbc7: supercompressed BC7 with RDO + zstd. */
    if (strcmp(format, "xbc7") == 0) {
        tc_bc7_options b7 = opts->bc7;
        if (b7.rdo <= 0) b7.rdo = 16;
        if (!rgba) { free(rgbf_b.data); free(rgbaf_b.data); return 1; }
        tr = xbc7_encode(rgba, w, h, &b7, out, opts->raw);
        if (tr != TC_SUCCESS)
            fprintf(stderr, "texcomp: xbc7 encode failed: %s\n",
                    res_str(tr));
        free(rgba_b.data); free(rgbf_b.data); free(rgbaf_b.data);
        return tr == TC_SUCCESS ? 0 : 1;
    }

    /* uni: universal intermediate. */
    if (strcmp(format, "uni") == 0) {
        if (ends_with(out, ".ktx2")) {
            cli_mip rlev[UNI_MAX_LEVELS] = {{0, 0, 0, NULL}};
            cli_blob ulev[UNI_MAX_LEVELS] = {{0, NULL}};
            int nl, l;
            if (!rgba) { free(rgbf_b.data); free(rgbaf_b.data); return 1; }
            nl = build_mips(rgba, w, h, rlev, UNI_MAX_LEVELS);
            tr = nl >= 1 ? TC_SUCCESS : TC_ERROR_OUT_OF_MEMORY;
            for (l = 0; l < nl && tr == TC_SUCCESS; ++l) {
                size_t usz = tc_uni_compressed_size(rlev[l].w, rlev[l].h);
                uint8_t *_Owned _Nullable d = cli_alloc(usz);
                if (!d) { tr = TC_ERROR_OUT_OF_MEMORY; break; }
                ulev[l] = (cli_blob){usz, d};
                tr = tc_uni_compress_rgba8(rlev[l].data, rlev[l].w, rlev[l].h,
                                           (size_t)rlev[l].w * 4u, d, usz);
            }
            if (tr == TC_SUCCESS)
                tr = write_uni_ktx2(out, rlev, nl, opts->uni_basis,
                                    opts->uni_rdo);
            for (l = 0; l < nl; ++l) { free(rlev[l].data); free(ulev[l].data); }
        } else {
            size_t usz = tc_uni_compressed_size(w, h);
            uint8_t *_Owned _Nullable u = cli_alloc(usz);
            tr = u ? tc_uni_compress_rgba8(rgba, w, h, (size_t)w * 4u, u, usz)
                   : TC_ERROR_OUT_OF_MEMORY;
            if (tr == TC_SUCCESS) {
                uint8_t *_Owned _Nullable f = cli_alloc(12u + usz);
                if (f && u) {
                    memcpy(f, "TUN2", 4);
                    xbc7_put32(f + 4, w);
                    xbc7_put32(f + 8, h);
                    memcpy(f + 12, u, usz);
                    tr = write_file(out, f, 12u + usz);
                    if (tr == TC_SUCCESS) printf("wrote %s (universal intermediate, %ux%u, %zu bytes)\n", out, w, h, usz);
                    free(f);
                } else tr = TC_ERROR_OUT_OF_MEMORY;
            }
            free(u);
        }
        if (tr != TC_SUCCESS) fprintf(stderr, "texcomp: uni encode failed\n");
        free(rgba_b.data); free(rgbf_b.data); free(rgbaf_b.data);
        return tr == TC_SUCCESS ? 0 : 1;
    }

    if (strcmp(format, "bc7") == 0) {
        compressed_size = tc_bc7_compressed_size(w, h);
        container_size = tc_dds_bc7_size(w, h);
    } else if (strcmp(format, "bc1") == 0) {
        compressed_size = tc_bc1_compressed_size(w, h);
        container_size = tc_dds_bc1_size(w, h);
    } else if (strcmp(format, "bc3") == 0) {
        compressed_size = tc_bc3_compressed_size(w, h);
        container_size = tc_dds_bc3_size(w, h);
    } else if (strcmp(format, "bc5") == 0) {
        compressed_size = tc_bc5_compressed_size(w, h);
        container_size = tc_dds_bc5_size(w, h);
    } else if (strcmp(format, "bc6h") == 0) {
        compressed_size = tc_bc6h_compressed_size(w, h);
        container_size = tc_dds_bc6h_size(w, h);
    } else if (strcmp(format, "astc_hdr") == 0) {
        tc_astc_options hdr4;
        tc_astc_options_init(&hdr4);
        hdr4.block_x = 4; hdr4.block_y = 4;
        compressed_size = tc_astc_hdr_compressed_size(w, h);
        container_size = tc_astc_file_size(w, h, &hdr4);
    } else if (strcmp(format, "etc2_rgba") == 0 || strcmp(format, "etc2_rgb") == 0) {
        compressed_size = opts->etc2.alpha ? tc_etc2_rgba_compressed_size(w, h)
                                          : tc_etc2_rgb_compressed_size(w, h);
        container_size = tc_ktx_etc2_size(w, h, &opts->etc2);
    } else if (strcmp(format, "eac_r11") == 0) {
        compressed_size = tc_eac_r11_compressed_size(w, h);
        container_size = 68u + compressed_size;
    } else if (strcmp(format, "eac_rg11") == 0) {
        compressed_size = tc_eac_rg11_compressed_size(w, h);
        container_size = 68u + compressed_size;
    } else if (strcmp(format, "astc") == 0) {
        compressed_size = astc_size(w, h, &opts->astc);
        container_size = tc_astc_file_size(w, h, &opts->astc);
    } else {
        fprintf(stderr, "texcomp: unsupported format: %s\n", format);
        free(rgba_b.data); free(rgbf_b.data); free(rgbaf_b.data);
        return 1;
    }
    if (!compressed_size || !container_size) {
        fprintf(stderr, "texcomp: invalid output size for format: %s\n", format);
        free(rgba_b.data); free(rgbf_b.data); free(rgbaf_b.data);
        return 1;
    }
    compressed = (uint8_t *)malloc(compressed_size);
    container = (uint8_t *)malloc(container_size);
    if (!compressed || !container) {
        fprintf(stderr, "texcomp: out of memory\n");
        free(rgba_b.data); free(rgbf_b.data); free(rgbaf_b.data);
        free(compressed); free(container);
        return 1;
    }

    if (strcmp(format, "bc7") == 0) {
        tr = bc7_compress(rgba, w, h, (size_t)w * 4u, &opts->bc7,
                                   compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_dds_write_bc7_memory(compressed, w, h, &opts->bc7, container,
                                         container_size);
    } else if (strcmp(format, "bc1") == 0) {
        tr = tc_bc1_compress_rgba8(rgba, w, h, (size_t)w * 4u, &opts->bc1,
                                   compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_dds_write_bc1_memory(compressed, w, h, &opts->bc1, container,
                                         container_size);
    } else if (strcmp(format, "bc3") == 0) {
        tr = tc_bc3_compress_rgba8(rgba, w, h, (size_t)w * 4u, &opts->bc3,
                                   compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_dds_write_bc3_memory(compressed, w, h, &opts->bc3, container,
                                         container_size);
    } else if (strcmp(format, "bc5") == 0) {
        tr = tc_bc5_compress_rgba8(rgba, w, h, (size_t)w * 4u, &opts->bc5,
                                   compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_dds_write_bc5_memory(compressed, w, h, &opts->bc5, container,
                                         container_size);
    } else if (strcmp(format, "bc6h") == 0) {
        if (!rgbf) {
            if (!rgba) tr = TC_ERROR_INVALID_ARGUMENT;
            else tr = rgba_to_rgbf(rgba, w, h, &rgbf_b);
            rgbf = rgbf_b.data;
        }
        if (tr == TC_SUCCESS && !rgbf) tr = TC_ERROR_OUT_OF_MEMORY;
        if (tr == TC_SUCCESS)
            tr = tc_bc6h_compress_rgb32f(rgbf, w, h, (size_t)w * 3u * sizeof(float),
                                         &opts->bc6h, compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_dds_write_bc6h_memory(compressed, w, h, &opts->bc6h, container,
                                          container_size);
    } else if (strcmp(format, "astc_hdr") == 0) {
        tc_astc_options hdr4;
        tc_astc_hdr_options hdr_opt;
        tc_astc_hdr_options_init(&hdr_opt);
        tc_astc_options_init(&hdr4);
        hdr4.block_x = 4; hdr4.block_y = 4;
        if (rgbaf) {
            tr = tc_astc_hdr_compress_rgbaf(rgbaf, w, h,
                                            (size_t)w * 4u * sizeof(float),
                                            &hdr_opt, compressed, compressed_size);
        } else {
            if (!rgbf) {
                if (!rgba) tr = TC_ERROR_INVALID_ARGUMENT;
                else tr = rgba_to_rgbf(rgba, w, h, &rgbf_b);
                rgbf = rgbf_b.data;
            }
            if (tr == TC_SUCCESS && !rgbf) tr = TC_ERROR_OUT_OF_MEMORY;
            if (tr == TC_SUCCESS)
                tr = tc_astc_hdr_compress_rgbf(rgbf, w, h,
                                               (size_t)w * 3u * sizeof(float),
                                               &hdr_opt, compressed, compressed_size);
        }
        if (tr == TC_SUCCESS)
            tr = tc_astc_write_file_memory(compressed, w, h, &hdr4, container,
                                           container_size);
    } else if (strcmp(format, "etc2_rgba") == 0 || strcmp(format, "etc2_rgb") == 0) {
        tr = tc_etc2_compress_rgba8(rgba, w, h, (size_t)w * 4u, &opts->etc2,
                                   compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_ktx_write_etc2_memory(compressed, w, h, &opts->etc2, container,
                                          container_size);
    } else if (strcmp(format, "eac_r11") == 0 || strcmp(format, "eac_rg11") == 0) {
        int rg11 = strcmp(format, "eac_rg11") == 0;
        tr = tc_eac_compress_rgba8(rgba, w, h, (size_t)w * 4u, rg11,
                                   compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_ktx_write_eac_memory(compressed, w, h, rg11, container,
                                         container_size);
    } else {
#ifdef TEXCOMP_HAVE_ASTCENC
        if (opts->use_arm_encoder)
            tr = tc_cli_astcenc_compress(rgba, w, h, &opts->astc, compressed,
                                         compressed_size);
        else
#endif
        tr = tc_astc_compress_rgba8(rgba, w, h, (size_t)w * 4u, &opts->astc,
                                    compressed, compressed_size);
        if (tr == TC_SUCCESS)
            tr = tc_astc_write_file_memory(compressed, w, h, &opts->astc, container,
                                           container_size);
    }
    if (tr == TC_SUCCESS) tr = write_file(out, container, container_size);
    if (tr == TC_SUCCESS && opts->raw) tr = write_file(opts->raw, compressed, compressed_size);
    if (tr != TC_SUCCESS) fprintf(stderr, "texcomp: write failed: %s\n", res_str(tr));
    free(rgba_b.data); free(rgbf_b.data); free(rgbaf_b.data);
    free(compressed); free(container);
    return tr == TC_SUCCESS ? 0 : 1;
}

static void usage(void) {
    fprintf(stderr,
            "usage: texcomp -i in.{png,exr} -o out [--format bc1|bc3|bc7|bc5|bc6h|etc2|etc2_rgb|eac_r11|eac_rg11|astc|astc_hdr|uastc_ldr|xbc7|uni] "
            "[--raw out.bin] [--raw-bc7 out.bc7] [--part N] [--srgb] "
            "[--signed] [--astc-block WxH] [--quality fast|medium|normal] [--encoder tc|arm] [--threads N] "
            "[--quick on|off] [--bc7-quality fastest|speed|medium] [--mode-mask HEX] [--rdo N] "
            "[--channel-weights R,G,B,A] "
            "[--linear|--perceptual]\n"
            "  --channel-weights: per-channel error weights for BC7 (pure-C) and\n"
            "        ASTC (astcenc/--encoder arm); e.g. 2,2,1,1 favours R,G.\n"
            "  --bc7-pca: also seed BC7 endpoints from the weighted principal\n"
            "        color axis, keep-best (off by default; ~+0.09 dB, ~1.7x slower).\n"
            "  --hdr-alpha: for --format astc_hdr on an EXR, encode the alpha\n"
            "        channel too (ASTC HDR CEM 15); default is RGB-only.\n"
            "  uni: private universal intermediate made of valid ASTC 4x4 blocks.\n"
            "        `--format uni -o x.uni` (raw, level 0) or `-o x.ktx2` (KTX2,\n"
            "        standard ASTC KTX2 mip chain, Zstd-supercompressed). Convert levels\n"
            "        with `-i x.{uni,ktx2} -o out.bin --format bc7|bc1|astc|etc2`.\n"
            "        ASTC 4x4 is a byte-copy (the stored blocks are valid ASTC);\n"
            "        bc7/bc1/etc2 go through decode+re-encode.\n"
            "  xbc7: supercompressed BC7 (windowed RDO + zstd); --rdo N sets the\n"
            "        max per-channel RMS reuse budget. Transcode back with\n"
            "        `-i in.xbc7 -o out.dds` (standard BC7, any device reads it).\n");
}

static int parse_astc_block(const char *__null_terminated s, uint32_t *bx,
                            uint32_t *by) {
    unsigned long x = 0, y = 0;
    int n = 0;
    if (!s) return 0;
    if (sscanf(s, "%lux%lu%n", &x, &y, &n) != 2) return 0;
    if (strlen(s) != (size_t)n || x > UINT32_MAX || y > UINT32_MAX) return 0;
    *bx = (uint32_t)x;
    *by = (uint32_t)y;
    return 1;
}

int main(int argc, char **argv) {
    struct cli_opts opts;
    const char *in = NULL, *out = NULL;
    int i, nfiles = 0, nfail = 0;
    cli_path *files = NULL;

    memset(&opts, 0, sizeof(opts));
    opts.format = "bc7";
    cli_bc7_options_init(&opts.bc7);
    tc_bc1_options_init(&opts.bc1);
    tc_bc3_options_init(&opts.bc3);
    tc_bc5_options_init(&opts.bc5);
    tc_bc6h_options_init(&opts.bc6h);
    tc_etc2_options_init(&opts.etc2);
    tc_astc_options_init(&opts.astc);

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) in = __null_terminated_to_indexable(argv[++i]);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out = __null_terminated_to_indexable(argv[++i]);
        else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) opts.format = argv[++i];
        else if (strcmp(argv[i], "--raw") == 0 && i + 1 < argc) opts.raw = argv[++i];
        else if (strcmp(argv[i], "--raw-bc7") == 0 && i + 1 < argc) opts.raw = argv[++i];
        else if (strcmp(argv[i], "--part") == 0 && i + 1 < argc) opts.part = (int)strtol(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--srgb") == 0) {
            opts.bc7.srgb = 1; opts.bc1.srgb = 1; opts.bc3.srgb = 1;
            opts.etc2.srgb = 1; opts.astc.srgb = 1;
        }
        else if (strcmp(argv[i], "--signed") == 0) opts.bc6h.signed_float = 1;
        else if (strcmp(argv[i], "--encoder") == 0 && i + 1 < argc) {
            const char *__null_terminated e = argv[++i];
            if (strcmp(e, "arm") == 0) {
#ifdef TEXCOMP_HAVE_ASTCENC
                opts.use_arm_encoder = 1;
#else
                fprintf(stderr, "texcomp: built without the Arm astcenc backend\n");
                return 1;
#endif
            } else if (strcmp(e, "tc") != 0) { usage(); return 2; }
        }
        else if (strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
            opts.astc.threads = (int)strtol(argv[++i], NULL, 10);
            if (opts.astc.threads < 1) opts.astc.threads = 1;
        }
        else if (strcmp(argv[i], "--astc-block") == 0 && i + 1 < argc) {
            if (!parse_astc_block(argv[++i], &opts.astc.block_x, &opts.astc.block_y)) { usage(); return 2; }
        }
        else if (strcmp(argv[i], "--quality") == 0 && i + 1 < argc) {
            const char *__null_terminated q = argv[++i];
            if (strcmp(q, "fast") == 0) opts.astc.quality = 0;
            else if (strcmp(q, "medium") == 0) opts.astc.quality = 1;
            else if (strcmp(q, "normal") == 0) opts.astc.quality = 2;
            else { usage(); return 2; }
        }
        else if (strcmp(argv[i], "--linear") == 0) opts.bc7.perceptual = 0;
        else if (strcmp(argv[i], "--perceptual") == 0) opts.bc7.perceptual = 1;
        else if (strcmp(argv[i], "--quick") == 0 && i + 1 < argc) {
            const char *__null_terminated qv = argv[++i];
            if (strcmp(qv, "off") == 0) opts.bc7.quick = 0;
            else if (strcmp(qv, "on") == 0) opts.bc7.quick = 1;
            else if (strcmp(qv, "medium") == 0) opts.bc7.quick = 2;
            else opts.bc7.quick = (int)strtol(qv, NULL, 10);
        }
        else if (strcmp(argv[i], "--bc7-quality") == 0 && i + 1 < argc) {
            const char *__null_terminated qv = argv[++i];
            if (strcmp(qv, "speed") == 0) opts.bc7.quality = TC_BC7_QUALITY_SPEED;
            else if (strcmp(qv, "fastest") == 0) opts.bc7.quality = TC_BC7_QUALITY_FASTEST;
            else if (strcmp(qv, "fast") == 0) opts.bc7.quality = TC_BC7_QUALITY_FAST;
            else if (strcmp(qv, "quick") == 0) opts.bc7.quality = TC_BC7_QUALITY_QUICKBC7;
            else if (strcmp(qv, "medium") == 0) opts.bc7.quality = TC_BC7_QUALITY_MEDIUM;
            else { usage(); return 2; }
        }
        else if (strcmp(argv[i], "--mode-mask") == 0 && i + 1 < argc)
            opts.bc7.mode_mask = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--rdo") == 0 && i + 1 < argc) opts.bc7.rdo = (int)strtol(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--bc7-pca") == 0) opts.bc7.pca_endpoints = 1;
        else if (strcmp(argv[i], "--hdr-alpha") == 0) opts.hdr_alpha = 1;
        else if (strcmp(argv[i], "--basis") == 0) opts.uni_basis = 2048;
        else if (strcmp(argv[i], "--basis-cap") == 0 && i + 1 < argc) opts.uni_basis = (int)strtol(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--basis-rdo") == 0 && i + 1 < argc) opts.uni_rdo = (float)atof(argv[++i]);
        else if (strcmp(argv[i], "--progress") == 0) opts.progress = 1;
        else if (strcmp(argv[i], "--channel-weights") == 0 && i + 1 < argc) {
            float wr = 1, wg = 1, wb = 1, wa = 1;
            sscanf(argv[++i], "%f,%f,%f,%f", &wr, &wg, &wb, &wa);
            opts.astc.channel_weights[0] = wr; opts.astc.channel_weights[1] = wg;
            opts.astc.channel_weights[2] = wb; opts.astc.channel_weights[3] = wa;
            {
                float wv[4] = {wr, wg, wb, wa};
                int k;
                for (k = 0; k < 4; ++k) {
                    int iw = (int)(wv[k] + 0.5f);
                    if (iw < 0) iw = 0;
                    if (iw > 255) iw = 255;
                    opts.bc7.channel_weights[k] = (uint8_t)iw;
                }
            }
        }
        else { usage(); return 2; }
    }

    if (!in) { usage(); return 2; }

    /* Normalize format aliases. */
    if (strcmp(opts.format, "bc6") == 0) opts.format = "bc6h";
    if (strcmp(opts.format, "dxt1") == 0) opts.format = "bc1";
    if (strcmp(opts.format, "dxt5") == 0) opts.format = "bc3";
    if (strcmp(opts.format, "uastc_hdr") == 0) opts.format = "astc_hdr";
    if (strcmp(opts.format, "uastc_ldr") == 0 || strcmp(opts.format, "uastc") == 0) {
        opts.format = "astc";
        opts.astc.block_x = 4; opts.astc.block_y = 4; opts.astc.uastc = 1;
    }
    if (strcmp(opts.format, "etc2") == 0 || strcmp(opts.format, "etc2_rgba") == 0) {
        opts.etc2.alpha = 1; opts.format = "etc2_rgba";
    } else if (strcmp(opts.format, "etc2_rgb") == 0) {
        opts.etc2.alpha = 0;
    } else if (strcmp(opts.format, "etc2_r11") == 0) {
        opts.format = "eac_r11";
    } else if (strcmp(opts.format, "etc2_rg11") == 0) {
        opts.format = "eac_rg11";
    }

    /* Expand input glob. */
    {
        files = files_alloc(CLI_MAX_FILES);
        if (!files) {
            fprintf(stderr, "texcomp: out of memory\n");
            return 1;
        }
#if !defined(_WIN32)
        {
            glob_t gl;
            int has_glob = 0;
            const char *__null_terminated inz;
            __unsafe {
                inz = cli_cstr(in);
                const char *__unsafe_indexable iv =
                    cli_uindex(in);
                size_t gi = 0;
                while (iv[gi] && !has_glob) {
                    has_glob = iv[gi] == '*' || iv[gi] == '?' || iv[gi] == '[';
                    ++gi;
                }
            }
            if (has_glob) {
                int r = cli_glob(inz, &gl);
                if (r != 0) {
                    fprintf(stderr, "texcomp: glob failed: %s\n", in);
                    free(files);
                    return 1;
                }
                nfiles = (int)gl.gl_pathc;
                if (nfiles > CLI_MAX_FILES) nfiles = CLI_MAX_FILES;
                __unsafe {
                    char *__unsafe_indexable *__unsafe_indexable pv =
                        (char *__unsafe_indexable *__unsafe_indexable)gl.gl_pathv;
                    for (i = 0; i < nfiles; ++i) {
                        size_t k = 0;
                        while (pv[i][k] && k + 1u < CLI_PATH_MAX) {
                            files[i][k] = pv[i][k];
                            ++k;
                        }
                        files[i][k] = 0;
                    }
                }
                cli_globfree(&gl);
            } else {
                nfiles = 1;
                __unsafe {
                    const char *__unsafe_indexable iv = cli_uindex(in);
                    size_t k = 0;
                    while (iv[k] && k + 1u < CLI_PATH_MAX) {
                        files[0][k] = iv[k];
                        ++k;
                    }
                    files[0][k] = 0;
                }
            }
        }
#else
        nfiles = 1;
        (void)snprintf(files[0], CLI_PATH_MAX, "%s", cli_cstr(in));
#endif
    }

    /* Determine if -o is a directory (batch mode) or single file. */
    {
        int is_dir = 0;
        int out_slash = 0;
        size_t olen = 0;
        const char *__null_terminated outz = "";
        if (out) {
            olen = strlen(out);
            __unsafe {
                outz = cli_cstr(out);
            }
            {
                const char *ov = __null_terminated_to_indexable(outz);
                out_slash =
                    olen > 0 && (ov[olen - 1] == '/' || ov[olen - 1] == '\\');
            }
            is_dir = out_slash;
        }
        if (nfiles > 1 && !out) {
            fprintf(stderr, "texcomp: batch mode requires -o output/\n");
            free(files);
            return 2;
        }

        for (i = 0; i < nfiles; ++i) {
            char dstbuf[CLI_PATH_MAX];
            const char *dst = dstbuf;
            int ec = 0;

            if (is_dir) {
                const char *ext;
                size_t slen = 0, base_off = 0, dot_off = 0, k, blen, p = 0;
                while (files[i][slen]) ++slen;
                dot_off = slen;
                for (k = 0; k < slen; ++k) {
                    if (files[i][k] == '/') base_off = k + 1;
                    else if (files[i][k] == '.' && k >= base_off) dot_off = k;
                }
                blen = dot_off > base_off ? dot_off - base_off : slen - base_off;
                if (strcmp(opts.format, "bc6h") == 0) ext = "_bc6h.dds";
                else if (strcmp(opts.format, "bc7") == 0) ext = "_bc7.dds";
                else if (strcmp(opts.format, "xbc7") == 0) ext = ".xbc7";
                else if (strcmp(opts.format, "astc_hdr") == 0 ||
                         strcmp(opts.format, "astc") == 0) ext = ".astc";
                else ext = ".dds";
                if (olen + (out_slash || !olen ? 0u : 1u) + blen +
                        strlen(ext) + 1u >
                    sizeof dstbuf) {
                    fprintf(stderr, "texcomp: output path too long\n");
                    ec = 1;
                } else {
                    if (olen) {
                        memcpy(dstbuf, __null_terminated_to_indexable(outz), olen);
                        p = olen;
                    }
                    if (olen && !out_slash) dstbuf[p++] = '/';
                    memcpy(dstbuf + p, files[i] + base_off, blen);
                    p += blen;
                    memcpy(dstbuf + p, ext, strlen(ext) + 1u);
                }
            } else {
                size_t k = 0;
                if (out) {
                    const char *ov = __null_terminated_to_indexable(outz);
                    while (ov[k] && k + 1u < sizeof dstbuf) {
                        dstbuf[k] = ov[k];
                        ++k;
                    }
                } else {
                    while (files[i][k] && k + 1u < sizeof dstbuf) {
                        dstbuf[k] = files[i][k];
                        ++k;
                    }
                }
                dstbuf[k] = 0;
            }

            if (!ec) {
                const char *__null_terminated fz, *__null_terminated dtz;
                __unsafe {
                    fz = cli_cstr(files[i]);
                    dtz = cli_cstr(dst);
                }
                ec = encode_one(fz, dtz, &opts);
            }
            if (ec != 0) ++nfail;
            if (opts.progress)
                fprintf(stderr, "[%d/%d] %s -> %s  %s\n",
                        i + 1, nfiles, files[i], dst, ec == 0 ? "OK" : "FAIL");
        }
    }

    free(files);
    if (nfail > 0)
        fprintf(stderr, "texcomp: %d/%d file(s) failed\n", nfail, nfiles);
    return nfail > 0 ? 1 : 0;
}
