/*
 * Functional smoke test for the freestanding-compiled core.
 *
 * This harness is built HOSTED (it may use stdio/malloc for reporting and to
 * back a custom allocator), but it links against the core objects compiled with
 * EXR_FREESTANDING. It proves the freestanding build is callable
 * and correct: a memory round-trip with a caller-supplied allocator (the
 * freestanding default allocator is intentionally NULL).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef EXR_FREESTANDING_ZSTD
#include "fs_zstd_blob.inc" /* fs_zstd_exr[] : 4x4 BGR FLOAT, ZSTD, R[i]==i */
#endif

static void *a_alloc(void *u, size_t n) { (void)u; return malloc(n ? n : 1); }
static void a_free(void *u, void *p) { (void)u; free(p); }

typedef struct memory_source {
    const unsigned char *data;
    size_t size;
    int block;
} memory_source;

static exr_result read_memory(void *user, uint64_t offset, uint64_t size, void *dst) {
    memory_source *source = (memory_source *)user;
    if (offset > source->size || size > source->size - (size_t)offset)
        return EXR_ERROR_IO;
    if (source->block) {
        source->block = 0;
        return EXR_WOULD_BLOCK;
    }
    memcpy(dst, source->data + (size_t)offset, (size_t)size);
    return EXR_SUCCESS;
}

static int spectral_roundtrip(const exr_allocator *alloc) {
    const float wavelength = 550.0f;
    const float samples[] = {1.0f, 2.0f, 3.0f, 4.0f};
    exr_result rc;
    exr_context *ctx = exr_context_create(alloc, &rc);
    exr_image image = {0};
    exr_spectral_image spectral = {0};
    void *blob = NULL;
    size_t size = 0;
    exr_reader *reader = NULL;
    int ok = 0;
    if (!ctx || rc != EXR_SUCCESS) goto done;
    if (exr_spectral_setup_emissive(alloc, 2, 2, 1, &wavelength, samples,
                                    "W.m^-2.sr^-1", &image) != EXR_SUCCESS)
        goto done;
    if (exr_save_to_memory(&blob, &size, alloc, &image, EXR_COMPRESSION_ZIP) != EXR_SUCCESS)
        goto done;

    memory_source memory = {blob, size, 1};
    exr_data_source source = {&memory, read_memory, size};
    if (exr_reader_open_source_ctx(ctx, &source, alloc, &reader) != EXR_SUCCESS)
        goto done;
    rc = exr_spectral_read_part(reader, -1, &spectral);
    if (rc != EXR_WOULD_BLOCK || spectral.stokes[0] != NULL) goto done;
    exr_pending_read pending;
    if (exr_reader_pending(reader, &pending) != EXR_SUCCESS ||
        pending.offset > size || pending.size > size - (size_t)pending.offset)
        goto done;
    if (exr_reader_supply(reader, pending.offset, memory.data + (size_t)pending.offset,
                          pending.size) != EXR_SUCCESS)
        goto done;
    if (exr_spectral_read_part(reader, -1, &spectral) != EXR_SUCCESS) goto done;
    ok = spectral.num_wavelengths == 1 && spectral.wavelengths[0] == wavelength &&
        exr_spectral_sample(&spectral, 0, 0, 1, 1) == samples[3];

done:
    exr_spectral_image_free(&spectral);
    exr_reader_close(reader);
    exr_image_free(&image);
    exr_context_destroy(ctx);
    if (blob) alloc->free(alloc->user, blob);
    return ok;
}

static int block_codec_roundtrip(const exr_allocator *alloc, exr_compression codec) {
    enum { WIDTH = 9, HEIGHT = 7, HALF_ROW = WIDTH * 2, UINT_ROW = 5 * 4 };
    uint8_t original[HEIGHT * HALF_ROW + 4 * UINT_ROW] = {0};
    uint8_t decoded[sizeof(original)];
    exr_channel channels[2] = {
        {.pixel_type = EXR_PIXEL_HALF, .x_sampling = 1, .y_sampling = 1},
        {.pixel_type = EXR_PIXEL_UINT, .x_sampling = 2, .y_sampling = 2}
    };
    size_t pos = 0;
    for (int y = 0; y < HEIGHT; ++y) {
        pos += HALF_ROW;
        if ((y % 2) == 0) {
            for (int x = 0; x < UINT_ROW; x += 4) original[pos + (size_t)x] = 1;
            pos += UINT_ROW;
        }
    }

    exr_context *context = exr_context_create(alloc, NULL);
    exr_codec_ctx ctx = {
        .alloc = alloc, .context = context, .compression = codec, .channels = channels,
        .num_channels = 2, .width = WIDTH, .num_lines = HEIGHT, .x = -2, .y = -2
    };
    exr_out_buf packed = {0};
    int htj2k = codec == EXR_COMPRESSION_HTJ2K32 || codec == EXR_COMPRESSION_HTJ2K256;
    int ok = context &&
        exr_compress_block_owned(&ctx, original, sizeof(original), &packed) == EXR_SUCCESS;
    if (ok && htj2k) {
        ok = packed.size >= 2 && packed.size != sizeof(original) &&
            memcmp(packed.data, "HT", 2) == 0;
    } else if (ok) {
        ok = packed.size < sizeof(original);
    }
    for (int i = 0; ok && i < 2; ++i) {
        memset(decoded, 0xff, sizeof(decoded));
        ok = exr_decompress_block(&ctx, packed.data, packed.size, decoded, sizeof(decoded)) ==
                 EXR_SUCCESS &&
             memcmp(decoded, original, sizeof(decoded)) == 0;
    }
    if (packed.data) alloc->free(alloc->user, packed.data);
    exr_context_destroy(context);
    return ok;
}

static exr_result encode_plan_on_cpu(void *bad_record, const exr_jph_enc_plan *plan,
    uint8_t *bytes, unsigned int stride, unsigned int *missing,
    unsigned int *cleanup, unsigned int *lengths) {
    for (size_t i = 0; i < plan->num_records; ++i) {
        const exr_jph_enc_record *rec = &plan->records[i];
        if (rec->coeff_offset > plan->coeff_count) return EXR_ERROR_CORRUPT;
        size_t size = 0;
        exr_result rc = exr_jph_encode_one_block_i32(rec, plan->coeffs + rec->coeff_offset,
            plan->coeff_count - rec->coeff_offset, bytes + i * stride, stride,
            &missing[i], &cleanup[i], &size);
        if (rc != EXR_SUCCESS) return rc;
        lengths[i] = (unsigned int)size;
    }
    if (bad_record && plan->num_records) lengths[plan->num_records - 1u] = stride + 1u;
    return EXR_SUCCESS;
}

typedef struct {
    exr_codec_ctx *ctx;
    const exr_out_buf *encoded;
    uint8_t *decoded;
    size_t decoded_size;
} JphPlanTest;

static exr_result decode_plan_on_cpu(void *user, const exr_jph_cb_plan *plan,
    const size_t *offsets, size_t count, int32_t *coeffs) {
    JphPlanTest *test = (JphPlanTest *)user;
    /* Reenter with the same context while the outer decoder owns its cache. */
    exr_result rc = exr_jph_decompress(test->ctx, test->encoded->data, test->encoded->size,
                                      test->decoded, test->decoded_size);
    if (rc != EXR_SUCCESS) return rc;
    for (size_t i = 0; i < plan->num_records; ++i) {
        const exr_jph_cb_record *rec = &plan->records[i];
        if (offsets[i] > count) return EXR_ERROR_CORRUPT;
        rc = exr_jph_decode_one_block_i32(rec, plan->data, plan->data_size,
            coeffs + offsets[i], count - offsets[i], (rec->width + 7u) & ~7u, test->ctx->alloc);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

static int jph_plan_roundtrip(const exr_allocator *alloc) {
    enum { WIDTH = 129, HEIGHT = 35, BYTES = 2 * WIDTH * HEIGHT };
    uint8_t input[BYTES], decoded[BYTES], reentered[BYTES];
    for (size_t i = 0; i < WIDTH * HEIGHT; ++i) {
        uint16_t value = (uint16_t)(0x2100u + i % 513u);
        input[2u * i] = (uint8_t)value;
        input[2u * i + 1u] = (uint8_t)(value >> 8);
    }
    const exr_channel channel = {
        .name = "Y", .pixel_type = EXR_PIXEL_HALF, .x_sampling = 1, .y_sampling = 1
    };
    exr_context *context = exr_context_create(alloc, NULL);
    exr_codec_ctx ctx = {
        .alloc = alloc, .context = context, .compression = EXR_COMPRESSION_HTJ2K256,
        .channels = &channel, .num_channels = 1, .width = WIDTH, .num_lines = HEIGHT
    };
    exr_out_buf cpu = {0}, gpu = {0}, invalid = {0};
    exr_jph_enc_plan encode = {0};
    exr_jph_cb_plan decode = {0};
    JphPlanTest test = {&ctx, &cpu, reentered, sizeof(reentered)};
    int ok = context &&
        exr_jph_collect_encode_blocks(&ctx, input, sizeof(input), &encode) == EXR_SUCCESS &&
        encode.num_records > 0 && encode.coeff_count > 0 &&
        exr_jph_compress(&ctx, input, sizeof(input), &cpu) == EXR_SUCCESS &&
        exr_jph_compress_gpu(&ctx, input, sizeof(input), &gpu, encode_plan_on_cpu, NULL) ==
            EXR_SUCCESS &&
        cpu.size == gpu.size && memcmp(cpu.data, gpu.data, cpu.size) == 0 &&
        exr_jph_collect_codeblocks(&ctx, gpu.data, gpu.size, &decode) == EXR_SUCCESS &&
        decode.num_records > 0 && decode.data_size > 0 &&
        exr_jph_decompress_gpu(&ctx, gpu.data, gpu.size, decoded, sizeof(decoded),
                               decode_plan_on_cpu, &test) == EXR_SUCCESS &&
        memcmp(input, decoded, sizeof(input)) == 0 &&
        memcmp(input, reentered, sizeof(input)) == 0 &&
        exr_jph_compress_gpu(&ctx, input, sizeof(input), &invalid,
                             encode_plan_on_cpu, &test) == EXR_ERROR_CORRUPT &&
        !invalid.data;

    if (cpu.data) alloc->free(alloc->user, cpu.data);
    if (gpu.data) alloc->free(alloc->user, gpu.data);
    if (invalid.data) alloc->free(alloc->user, invalid.data);
    exr_jph_cb_plan_free(alloc, &decode);
    exr_jph_enc_plan_free(alloc, &encode);
    exr_context_destroy(context);
    return ok;
}

/* Zero-byte mem* calls on one-past-the-end addresses. The volatile pointers
 * keep the compiler from folding the calls away. */
static int mem_zero_bytes(void) {
    void *(*volatile cpy)(void *, const void *, size_t) = memcpy;
    void *(*volatile mov)(void *, const void *, size_t) = memmove;
    void *(*volatile set)(void *, int, size_t) = memset;
    int (*volatile cmp)(const void *, const void *, size_t) = memcmp;
    char a[4] = {1, 2, 3, 4}, b[4] = {5, 6, 7, 8};
    int ok = cpy(a + 4, b + 4, 0) == a + 4 && mov(a + 4, b + 4, 0) == a + 4 &&
             set(a + 4, 9, 0) == a + 4 && cmp(a + 4, b + 4, 0) == 0;
    if (!ok) printf("FAIL: zero-byte mem* call\n");
    return ok;
}

int main(void) {
    exr_allocator al = {NULL, a_alloc, a_free};
    enum { W = 4, H = 4 };
    float r[W * H], g[W * H], b[W * H];
    exr_channel chans[3];
    exr_part part;
    exr_image img, back;
    void *buf = NULL;
    size_t sz = 0, i;
    int ok = mem_zero_bytes(), c;

    for (i = 0; i < (size_t)(W * H); ++i) {
        r[i] = (float)i;
        g[i] = (float)i * 2.0f;
        b[i] = (float)i * 3.0f;
    }
    memset(chans, 0, sizeof(chans));
    strcpy(chans[0].name, "B"); strcpy(chans[1].name, "G"); strcpy(chans[2].name, "R");
    for (c = 0; c < 3; ++c) {
        chans[c].pixel_type = EXR_PIXEL_FLOAT;
        chans[c].x_sampling = 1;
        chans[c].y_sampling = 1;
    }
    memset(&part, 0, sizeof(part));
    part.header.part_type = EXR_PART_SCANLINE;
    part.header.compression = EXR_COMPRESSION_ZIP;
    part.header.data_window.max_x = W - 1;
    part.header.data_window.max_y = H - 1;
    part.header.display_window = part.header.data_window;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.header.num_channels = 3;
    part.header.channels = chans;
    part.width = W;
    part.height = H;
    {
        static void *planes[3];
        planes[0] = b; planes[1] = g; planes[2] = r; /* B,G,R order */
        part.images = planes;
    }
    memset(&img, 0, sizeof(img));
    img.num_parts = 1;
    img.parts = &part;

    /* default allocator must be NULL in freestanding builds */
    if (exr_default_allocator() != NULL) {
        printf("FAIL: freestanding default allocator is non-NULL\n");
        return 1;
    }

    exr_result no_alloc;
    if (exr_context_create(NULL, &no_alloc) != NULL ||
        no_alloc != EXR_ERROR_INVALID_ARGUMENT || !spectral_roundtrip(&al)) {
        printf("FAIL: freestanding context or spectral callback round-trip\n");
        return 1;
    }
    printf("ok: freestanding spectral callback round-trip\n");

    if (!block_codec_roundtrip(&al, EXR_COMPRESSION_PIZ) ||
        !block_codec_roundtrip(&al, EXR_COMPRESSION_B44) ||
        !block_codec_roundtrip(&al, EXR_COMPRESSION_B44A)) {
        printf("FAIL: freestanding PIZ/B44/B44A block round-trip\n");
        return 1;
    }
    printf("ok: freestanding PIZ/B44/B44A block round-trip\n");
    if (!block_codec_roundtrip(&al, EXR_COMPRESSION_HTJ2K32) ||
        !block_codec_roundtrip(&al, EXR_COMPRESSION_HTJ2K256)) {
        printf("FAIL: freestanding HTJ2K block round-trip\n");
        return 1;
    }
    printf("ok: freestanding HTJ2K block round-trip\n");
    if (!jph_plan_roundtrip(&al)) {
        printf("FAIL: freestanding HTJ2K GPU callback plans\n");
        return 1;
    }
    printf("ok: freestanding HTJ2K GPU callback plans\n");

    if (!EXR_OK(exr_save_to_memory(&buf, &sz, &al, &img, EXR_COMPRESSION_ZIP))) {
        printf("FAIL: save\n");
        return 1;
    }
    memset(&back, 0, sizeof(back));
    if (!EXR_OK(exr_load_from_memory(buf, sz, &al, &back))) {
        printf("FAIL: load\n");
        al.free(NULL, buf);
        return 1;
    }
    al.free(NULL, buf);

    ok = ok && back.num_parts == 1 && back.parts[0].width == W &&
         back.parts[0].height == H && back.parts[0].header.num_channels == 3;
    /* spot-check a channel round-trips (find R) */
    if (ok) {
        const exr_part *p = &back.parts[0];
        int rc = -1;
        for (c = 0; c < p->header.num_channels; ++c)
            if (strcmp(p->header.channels[c].name, "R") == 0) rc = c;
        if (rc < 0) ok = 0;
        else {
            const float *rr = (const float *)p->images[rc];
            for (i = 0; i < (size_t)(W * H); ++i)
                if (rr[i] != (float)i) { ok = 0; break; }
        }
    }
    exr_image_free(&back);

    printf("%s: freestanding memory round-trip (%dx%d, zip, %zu bytes)\n",
           ok ? "ok" : "FAIL", W, H, sz);

#ifdef EXR_FREESTANDING_ZSTD
    /* Decode a hosted encoder fixture with the caller-supplied workspace. */
    {
        exr_image z;
        int zok;
        memset(&z, 0, sizeof(z));
        zok = EXR_OK(exr_load_from_memory(fs_zstd_exr, fs_zstd_exr_len, &al, &z));
        if (zok) {
            const exr_part *p = &z.parts[0];
            int rc = -1;
            zok = z.num_parts == 1 && p->width == W && p->height == H;
            for (c = 0; c < p->header.num_channels; ++c)
                if (strcmp(p->header.channels[c].name, "R") == 0) rc = c;
            if (rc < 0) zok = 0;
            else {
                const float *rr = (const float *)p->images[rc];
                for (i = 0; i < (size_t)(W * H); ++i)
                    if (rr[i] != (float)i) { zok = 0; break; }
            }
            exr_image_free(&z);
        }
        printf("%s: freestanding zstd decode (%dx%d, %u bytes)\n",
               zok ? "ok" : "FAIL", W, H, fs_zstd_exr_len);
        ok = ok && zok;
    }
    {
        static const unsigned char magic[] = {0x28, 0xb5, 0x2f, 0xfd};
        int frame = 0, zok;
        /* A constant block can leave a zero-byte final literal run. */
        memset(r, 0, sizeof(r));
        memset(g, 0, sizeof(g));
        memset(b, 0, sizeof(b));
        buf = NULL;
        zok = exr_save_to_memory(&buf, &sz, &al, &img, EXR_COMPRESSION_ZSTD) == EXR_SUCCESS;
        if (zok) {
            const unsigned char *encoded = (const unsigned char *)buf;
            for (i = 0; i + sizeof(magic) <= sz; ++i)
                if (memcmp(encoded + i, magic, sizeof(magic)) == 0) { frame = 1; break; }
            zok = frame && exr_load_from_memory(buf, sz, &al, &back) == EXR_SUCCESS;
            if (zok) {
                const float *roundtrip_r = (const float *)back.parts[0].images[2];
                zok = memcmp(roundtrip_r, r, sizeof(r)) == 0;
                exr_image_free(&back);
            }
            al.free(NULL, buf);
        }
        printf("%s: freestanding zstd encode and round-trip\n", zok ? "ok" : "FAIL");
        ok = ok && zok;
    }

#endif

    return ok ? 0 : 1;
}
