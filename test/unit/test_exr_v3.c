/*
 * TinyEXR v3 (pure C11) reader unit test.
 *
 * Run from the repository root (paths are relative to it):
 *     make test-c
 *
 * Validates the public load API against the bundled corpus and confirms that
 * malformed / fuzzer files fail cleanly without crashing (run under ASan).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr.h"
#include "exr_internal.h" /* exr_fpnge_deflate / exr_inflate_zlib (internal) */
#include "exr_jph_block.h"
#include "exr_jph_entropy_reader.h"
#include "exr_jph_dbuf.h"
#include "exr_jph_writer.h"

#include <math.h> /* libm reference for the B44 table-correctness test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (cond) {                                                            \
            g_pass++;                                                          \
        } else {                                                               \
            g_fail++;                                                          \
            printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);           \
        }                                                                      \
    } while (0)

typedef struct test_alloc_stats {
    int allocs;
    int frees;
} test_alloc_stats;

static void *test_counting_alloc(void *user, size_t size) {
    test_alloc_stats *stats = (test_alloc_stats *)user;
    if (stats) stats->allocs++;
    return malloc(size ? size : 1);
}

static void test_counting_free(void *user, void *ptr) {
    test_alloc_stats *stats = (test_alloc_stats *)user;
    if (stats && ptr) stats->frees++;
    free(ptr);
}

/* Load a file expected to succeed; check dims + channel count of part 0. */
static void expect_load(const char *path, int parts, int w, int h, int nch) {
    exr_image img;
    exr_result rc;
    memset(&img, 0, sizeof(img));
    rc = exr_load_from_file(path, NULL, &img);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: %s did not load: %s\n", path, exr_result_string(rc));
        return;
    }
    CHECK(img.num_parts == parts, path);
    if (img.num_parts > 0) {
        CHECK(img.parts[0].width == w, path);
        CHECK(img.parts[0].height == h, path);
        CHECK(img.parts[0].header.num_channels == nch, path);
        CHECK(img.parts[0].images != NULL, path);
    }
    exr_image_free(&img);
    printf("  ok: %s (%dx%d, %d ch)\n", path, w, h, nch);
}

/* Load a file expected to fail; the subsequent free must be safe. */
static void expect_fail(const char *path) {
    exr_image img;
    exr_result rc;
    memset(&img, 0, sizeof(img));
    rc = exr_load_from_file(path, NULL, &img);
    CHECK(!EXR_OK(rc) || rc == EXR_WOULD_BLOCK ? !EXR_OK(rc) : 0, path);
    exr_image_free(&img); /* must not crash / double-free */
    if (!EXR_OK(rc)) printf("  ok (rejected): %s -> %s\n", path,
                            exr_result_string(rc));
}

/* Run a file purely for crash-safety (any result accepted). */
static void run_safe(const char *path) {
    exr_image img;
    memset(&img, 0, sizeof(img));
    (void)exr_load_from_file(path, NULL, &img);
    exr_image_free(&img);
    g_pass++;
}

static int file_readable(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    fclose(fp);
    return 1;
}

static unsigned char *read_test_file(const char *path, size_t *size) {
    FILE *fp = fopen(path, "rb");
    long n;
    unsigned char *p;
    if (!fp || fseek(fp, 0, SEEK_END) != 0 || (n = ftell(fp)) < 0 ||
        fseek(fp, 0, SEEK_SET) != 0) {
        if (fp) fclose(fp);
        return NULL;
    }
    p = (unsigned char *)malloc((size_t)n ? (size_t)n : 1);
    if (!p || ((size_t)n && fread(p, 1, (size_t)n, fp) != (size_t)n)) {
        free(p); fclose(fp); return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return p;
}

static void hardening_api_tests(void) {
    unsigned char *file;
    size_t size = 0;
    exr_reader *r = NULL;
    exr_part part;
    exr_result first, second;
    uint32_t blocks = 0;
    exr_context *ctx = NULL;
    exr_image img;

    file = read_test_file("build/fuzz-corpus-v3/multipart-tiled-mismatch",
                          &size);
    memset(&part, 0, sizeof(part));
    first = file && EXR_OK(exr_reader_open_memory(file, size, NULL, &r))
                ? exr_reader_read_part(r, 0, &part)
                : EXR_ERROR_IO;
    second = r ? exr_reader_num_blocks(r, 0, &blocks) : EXR_ERROR_IO;
    CHECK(first < 0 && second == first && exr_reader_num_parts(r) == 0,
          "terminal header parse error is latched and exposes no parts");
    exr_reader_close(r);
    free(file);

    file = read_test_file("test/unit/regression/2by2.exr", &size);
    memset(&img, 0, sizeof(img));
    CHECK((ctx = exr_context_create(NULL, NULL)) != NULL, "create context for limits");
    CHECK(EXR_OK(exr_context_set_max_image_bytes(ctx, 1)),
          "set image byte limit");
    first = file ? exr_load_from_memory_ctx(ctx, file, size, NULL, &img)
                 : EXR_ERROR_IO;
    CHECK(first == EXR_ERROR_LIMIT_EXCEEDED,
          "materialized image byte limit rejects before plane allocation");
    exr_image_free(&img);
    CHECK(EXR_OK(exr_context_set_max_file_bytes(ctx, 0)),
          "disable file byte limit");
    CHECK(EXR_OK(exr_context_set_max_header_bytes(ctx, 8)),
          "set header byte limit");
    r = NULL;
    if (file && EXR_OK(exr_reader_open_memory_ctx(ctx, file, size, NULL, &r))) {
        CHECK(exr_reader_parse_header(r) == EXR_ERROR_LIMIT_EXCEEDED,
              "header byte limit rejects metadata incrementally");
    } else {
        CHECK(0, "open memory reader for header byte limit");
    }
    exr_reader_close(r);
    CHECK(EXR_OK(exr_context_set_max_file_bytes(ctx, 1)),
          "set owned file byte limit");
    r = NULL;
    r = exr_reader_open_file_ctx(ctx, "test/unit/regression/2by2.exr", NULL, &first);
    CHECK(first == EXR_ERROR_LIMIT_EXCEEDED && r == NULL,
          "owned file byte limit rejects before buffering");
    exr_context_destroy(ctx);

    r = NULL;
    if (file && EXR_OK(exr_reader_open_memory(file, size, NULL, &r)) &&
        EXR_OK(exr_reader_parse_header(r))) {
        exr_block_info bi;
        void *block = NULL;
        if (EXR_OK(exr_reader_block_info(r, 0, 0, &bi))) {
            block = malloc(bi.uncompressed_size ? bi.uncompressed_size : 1);
            if (block && EXR_OK(exr_reader_decode_block(
                             r, 0, 0, block, bi.uncompressed_size))) {
                unsigned char dst[1];
                CHECK(exr_block_extract_channel(
                          exr_reader_part_header(r, 0), &bi, block,
                          bi.uncompressed_size, 0, dst, 0) ==
                          EXR_ERROR_INVALID_ARGUMENT,
                      "channel extraction rejects undersized destination");
            }
            free(block);
        }
    }
    exr_reader_close(r);
    free(file);

    {
        exr_header h;
        exr_channel ch;
        exr_writer *w = NULL;
        memset(&h, 0, sizeof(h));
        memset(&ch, 0, sizeof(ch));
        strcpy(ch.name, "R");
        ch.pixel_type = EXR_PIXEL_HALF;
        ch.x_sampling = ch.y_sampling = 1;
        h.part_type = EXR_PART_SCANLINE;
        h.compression = EXR_COMPRESSION_NONE;
        h.line_order = EXR_LINEORDER_INCREASING_Y;
        h.pixel_aspect_ratio = 1.0f;
        h.screen_window_width = 1.0f;
        h.data_window.max_x = h.data_window.max_y = 0;
        h.display_window = h.data_window;
        h.num_channels = 1;
        h.channels = &ch;
        CHECK(EXR_OK(exr_writer_create(NULL, &w)), "create writer for validation");
        h.data_window.min_x = INT32_MIN;
        h.data_window.max_x = INT32_MAX;
        CHECK(exr_writer_add_part(w, &h, NULL) == EXR_ERROR_INVALID_ARGUMENT,
              "writer rejects overflowing data window");
        h.data_window.min_x = h.data_window.max_x = 0;
        ch.y_sampling = 0;
        CHECK(exr_writer_add_part(w, &h, NULL) == EXR_ERROR_INVALID_ARGUMENT,
              "writer rejects zero channel sampling");
        ch.y_sampling = 1;
        CHECK(EXR_OK(exr_writer_add_part(w, &h, NULL)),
              "writer accepts valid header");
        CHECK(exr_writer_set_channel(w, 0, "R", NULL) ==
                  EXR_ERROR_INVALID_ARGUMENT,
              "writer rejects null channel pixels");
        {
            void *encoded = NULL;
            size_t encoded_size = 0;
            CHECK(exr_writer_finalize_to_memory(w, &encoded, &encoded_size) ==
                      EXR_ERROR_INVALID_ARGUMENT && encoded == NULL,
                  "writer rejects an unset channel before serialization");
            free(encoded);
        }
        exr_writer_destroy(w);
    }
    {
        exr_header h;
        exr_channel ch;
        exr_writer *w = NULL;
        uint16_t pixel = 0;
        void *encoded = NULL;
        size_t encoded_size = 0;
        memset(&h, 0, sizeof(h));
        memset(&ch, 0, sizeof(ch));
        strcpy(ch.name, "channel_name_longer_than_thirty_one_bytes");
        ch.pixel_type = EXR_PIXEL_HALF;
        ch.x_sampling = ch.y_sampling = 1;
        h.part_type = EXR_PART_SCANLINE;
        h.compression = EXR_COMPRESSION_NONE;
        h.line_order = EXR_LINEORDER_INCREASING_Y;
        h.pixel_aspect_ratio = 1.0f;
        h.screen_window_width = 1.0f;
        h.display_window = h.data_window;
        h.num_channels = 1;
        h.channels = &ch;
        if (EXR_OK(exr_writer_create(NULL, &w)) &&
            EXR_OK(exr_writer_add_part(w, &h, NULL)) &&
            EXR_OK(exr_writer_set_channel(w, 0, ch.name, &pixel)))
            first = exr_writer_finalize_to_memory(w, &encoded, &encoded_size);
        else
            first = EXR_ERROR_INVALID_ARGUMENT;
        CHECK(EXR_OK(first) && encoded_size >= 8 &&
                  (exr_rd_u32((const uint8_t *)encoded + 4) &
                   EXR_VERSION_FLAG_LONG_NAMES),
              "writer emits long-name version flag automatically");
        free(encoded);
        exr_writer_destroy(w);
    }
}

static int images_equal(const exr_image *a, const exr_image *b) {
    int p, c;
    if (a->num_parts != b->num_parts) return 0;
    for (p = 0; p < a->num_parts; ++p) {
        const exr_part *pa = &a->parts[p], *pb = &b->parts[p];
        if (pa->width != pb->width || pa->height != pb->height) return 0;
        if (pa->header.num_channels != pb->header.num_channels) return 0;
        for (c = 0; c < pa->header.num_channels; ++c) {
            size_t ps =
                pa->header.channels[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4;
            if (memcmp(pa->images[c], pb->images[c],
                       (size_t)pa->width * pa->height * ps) != 0)
                return 0;
        }
    }
    return 1;
}

/* Decode an HTJ2K regression fixture and assert each channel's pixels match a
 * pre-captured expected byte sequence. The expected arrays below were produced
 * by loading each fixture once via v3 and dumping the raw channel bytes; the
 * goal is byte-equal regression coverage independent of the openexr-images
 * corpus (which the v3 test suite intentionally does not depend on). */
static void jph_decode_known_pixels(const char *path, const char *name,
                                    const int *expected_w, const int *expected_h,
                                    const char *const *channel_names,
                                    const unsigned char *const *expected_bytes,
                                    const size_t *expected_sizes,
                                    int n_channels) {
    exr_image img;
    exr_result rc;
    int c;
    memset(&img, 0, sizeof(img));
    rc = exr_load_from_file(path, NULL, &img);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: HTJ2K decode %s load: %s\n", name,
               exr_result_string(rc));
        exr_image_free(&img);
        return;
    }
    CHECK(img.num_parts == 1, "HTJ2K decode: one part");
    CHECK(img.parts[0].width == *expected_w, "HTJ2K decode: width");
    CHECK(img.parts[0].height == *expected_h, "HTJ2K decode: height");
    CHECK(img.parts[0].header.num_channels == n_channels,
          "HTJ2K decode: channel count");
    for (c = 0; c < n_channels; ++c) {
        const exr_channel *ch = &img.parts[0].header.channels[c];
        const unsigned char *got =
            (const unsigned char *)img.parts[0].images[c];
        size_t expected_size = expected_sizes[c];
        if (strcmp(ch->name, channel_names[c]) != 0) {
            g_fail++;
            printf("  FAIL: HTJ2K decode %s channel %d name: got %s want %s\n",
                   name, c, ch->name, channel_names[c]);
            continue;
        }
        if (memcmp(got, expected_bytes[c], expected_size) != 0) {
            g_fail++;
            printf("  FAIL: HTJ2K decode %s channel %s pixel mismatch\n", name,
                   ch->name);
            printf("    first diff at byte: ");
            for (size_t b = 0; b < expected_size; ++b) {
                if (got[b] != expected_bytes[c][b]) {
                    printf("%zu (got %02x want %02x)\n", b, got[b],
                           expected_bytes[c][b]);
                    break;
                }
            }
        }
    }
    if (g_fail == 0)
        printf("  ok: HTJ2K decode known pixels %s\n", name);
    exr_image_free(&img);
}

static void jph_decode_matches(const char *ref_path, const char *ht_path,
                               const char *name) {
    exr_image ref, ht;
    exr_result rc_ref, rc_ht;
    if (!file_readable(ref_path) || !file_readable(ht_path)) {
        printf("  skip: %s or %s missing (HTJ2K decode compare %s)\n",
               ref_path, ht_path, name);
        return;
    }
    memset(&ref, 0, sizeof(ref));
    memset(&ht, 0, sizeof(ht));
    rc_ref = exr_load_from_file(ref_path, NULL, &ref);
    rc_ht = exr_load_from_file(ht_path, NULL, &ht);
    if (!EXR_OK(rc_ref) || !EXR_OK(rc_ht)) {
        g_fail++;
        printf("  FAIL: HTJ2K decode compare %s load ref=%s ht=%s\n", name,
               exr_result_string(rc_ref), exr_result_string(rc_ht));
    } else {
        if (!images_equal(&ref, &ht)) {
            int p, c;
            CHECK(0, name);
            for (p = 0; p < ref.num_parts && p < ht.num_parts; ++p) {
                for (c = 0; c < ref.parts[p].header.num_channels &&
                            c < ht.parts[p].header.num_channels; ++c) {
                    const exr_part *rp = &ref.parts[p];
                    const exr_part *hp = &ht.parts[p];
                    size_t ps = rp->header.channels[c].pixel_type ==
                                        EXR_PIXEL_HALF
                                    ? 2
                                    : 4;
                    size_t n = (size_t)rp->width * rp->height * ps;
                    size_t k;
                    for (k = 0; k < n; ++k) {
                        if (((const unsigned char *)rp->images[c])[k] !=
                            ((const unsigned char *)hp->images[c])[k]) {
                            printf("  first diff %s part %d channel %d %s byte %zu: %02x != %02x\n",
                                   name, p, c, rp->header.channels[c].name, k,
                                   ((const unsigned char *)rp->images[c])[k],
                                   ((const unsigned char *)hp->images[c])[k]);
                            goto diff_done;
                        }
                    }
                }
            }
diff_done:
            ;
        } else {
            CHECK(1, name);
            printf("  ok: HTJ2K decode matches %s\n", name);
        }
    }
    exr_image_free(&ref);
    exr_image_free(&ht);
}

/* Encode with non-1 subsampling and verify the resulting file decodes and has
 * the expected (sampled-down) dimensions. */
static void jph_encode_subsampling_roundtrip(void) {
    exr_image img, dec;
    exr_part part;
    exr_channel channels[2];
    void *images[2];
    /* 4x2 file: channel A (subsampled 2x1) and channel B (full-res). */
    uint16_t a_pixels[4] = {0x3c00, 0x4000, 0xbc00, 0x0001};
    uint16_t b_pixels[8] = {0x0000, 0x3c00, 0x4000, 0xffff,
                            0xbc00, 0x8000, 0x0001, 0x7bff};
    size_t i;
    exr_result rc;
    memset(&img, 0, sizeof(img));
    img.num_parts = 1;
    img.parts = &part;
    memset(&part, 0, sizeof(part));
    part.header.num_channels = 2;
    part.header.channels = channels;
    memset(channels, 0, sizeof(channels));
    channels[0] = (exr_channel){"A", EXR_PIXEL_HALF, 2, 1, 0};
    channels[1] = (exr_channel){"B", EXR_PIXEL_HALF, 1, 1, 0};
    part.header.data_window.min_x = 0;
    part.header.data_window.min_y = 0;
    part.header.data_window.max_x = 3;
    part.header.data_window.max_y = 1;
    part.header.display_window = part.header.data_window;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.width = 4;
    part.height = 2;
    part.images = images;
    images[0] = a_pixels;
    images[1] = b_pixels;
    part.header.compression = EXR_COMPRESSION_HTJ2K32;
    {
        void *buf = NULL;
        size_t sz = 0;
        rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_HTJ2K32);
        if (rc != EXR_SUCCESS) {
            g_fail++;
            printf("  FAIL: HTJ2K subsampling encode: %s\n",
                   exr_result_string(rc));
            return;
        }
        memset(&dec, 0, sizeof(dec));
        rc = exr_load_from_memory(buf, sz, NULL, &dec);
        free(buf);
        if (!EXR_OK(rc)) {
            g_fail++;
            printf("  FAIL: HTJ2K subsampling decode: %s\n",
                   exr_result_string(rc));
            return;
        }
    }
    /* Channel A should be 2x2 (sampled 2x1 from 4x2). Channel B 4x2. */
    if (dec.num_parts != 1) {
        g_fail++;
        printf("  FAIL: HTJ2K subsampling wrong part count\n");
        return;
    }
    if (dec.parts[0].header.num_channels != 2) {
        g_fail++;
        printf("  FAIL: HTJ2K subsampling wrong channel count\n");
        return;
    }
    for (i = 0; i < 2; ++i) {
        const exr_channel *ch = &dec.parts[0].header.channels[i];
        const unsigned char *got =
            (const unsigned char *)dec.parts[0].images[i];
        size_t expected_size;
        if (strcmp(ch->name, "A") == 0) {
            expected_size = 4 * 2; /* 2x2 half */
            if (memcmp(got, a_pixels, expected_size) != 0) {
                g_fail++;
                printf("  FAIL: HTJ2K subsampling channel A mismatch\n");
            }
        } else {
            expected_size = 8 * 2; /* 4x2 half */
            if (memcmp(got, b_pixels, expected_size) != 0) {
                g_fail++;
                printf("  FAIL: HTJ2K subsampling channel B mismatch\n");
            }
        }
    }
    if (g_fail == 0) {
        g_pass++;
        printf("  ok: HTJ2K subsampling encode round-trips losslessly\n");
    }
    exr_image_free(&dec);
}

/* Encode a 3-channel RGB file (HALF + FLOAT) and decode it losslessly. Exactly
 * 3 same-type channels triggers the multicomponent RCT (mc_trans=1) on encode;
 * a bit-exact round-trip proves the forward RCT + inverse RCT agree. */
static void jph_encode_rct_roundtrip(void) {
    const int W = 5, H = 4, N = 20;
    int i, ok = 1;
    float Rf[20], Gf[20], Bf[20];
    uint16_t Rh[20], Gh[20], Bh[20];
    for (i = 0; i < N; ++i) {
        Rf[i] = (float)i * 0.1f - 0.5f;       /* incl. negatives */
        Gf[i] = (float)((i * 7) % 13) * 0.3f;
        Bf[i] = (float)(N - i) * 0.07f;
    }
    exr_float_to_half(Rf, Rh, N);
    exr_float_to_half(Gf, Gh, N);
    exr_float_to_half(Bf, Bh, N);
    {
        struct { exr_pixel_type pt; void *r, *g, *b; size_t bytes; const char *nm; }
        cases[2] = {
            {EXR_PIXEL_HALF, Rh, Gh, Bh, (size_t)N * 2, "HALF"},
            {EXR_PIXEL_FLOAT, Rf, Gf, Bf, (size_t)N * 4, "FLOAT"}};
        int k;
        for (k = 0; k < 2; ++k) {
            exr_image img, dec;
            exr_part part;
            exr_channel ch[3];
            void *images[3], *buf = NULL;
            size_t sz = 0;
            exr_result rc;
            memset(&img, 0, sizeof(img));
            img.num_parts = 1; img.parts = &part;
            memset(&part, 0, sizeof(part));
            part.header.num_channels = 3;
            part.header.channels = ch;
            memset(ch, 0, sizeof(ch));
            ch[0] = (exr_channel){"B", cases[k].pt, 1, 1, 0}; /* sorted B,G,R */
            ch[1] = (exr_channel){"G", cases[k].pt, 1, 1, 0};
            ch[2] = (exr_channel){"R", cases[k].pt, 1, 1, 0};
            part.header.data_window.min_x = 0;
            part.header.data_window.min_y = 0;
            part.header.data_window.max_x = W - 1;
            part.header.data_window.max_y = H - 1;
            part.header.display_window = part.header.data_window;
            part.header.pixel_aspect_ratio = 1.0f;
            part.header.screen_window_width = 1.0f;
            part.width = W; part.height = H;
            part.images = images;
            images[0] = cases[k].b; images[1] = cases[k].g; images[2] = cases[k].r;
            part.header.compression = EXR_COMPRESSION_HTJ2K32;
            rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_HTJ2K32);
            if (!EXR_OK(rc)) { ok = 0; continue; }
            memset(&dec, 0, sizeof(dec));
            rc = exr_load_from_memory(buf, sz, NULL, &dec);
            free(buf);
            if (!EXR_OK(rc) || dec.parts[0].header.num_channels != 3) {
                ok = 0;
            } else {
                if (memcmp(dec.parts[0].images[0], cases[k].b, cases[k].bytes) ||
                    memcmp(dec.parts[0].images[1], cases[k].g, cases[k].bytes) ||
                    memcmp(dec.parts[0].images[2], cases[k].r, cases[k].bytes))
                    ok = 0;
                exr_image_free(&dec);
            }
        }
    }
    CHECK(ok, "3-channel RGB HTJ2K (RCT) round-trips losslessly (HALF+FLOAT)");
    if (ok) printf("  ok: 3-channel HTJ2K RCT round-trips (mc_trans=1)\n");
}

/* Encode a UINT-only file and decode it losslessly. */
static void jph_encode_uint_roundtrip(void) {
    exr_image img, dec;
    exr_part part;
    exr_channel channels[1];
    void *images[1];
    /* 3x2 UINT "Z" with a range covering the full 32-bit width including
     * the high bit, plus zero, to exercise the zero-extension path. */
    uint32_t pixels[6] = {0u, 1u, 0x7fffffffu, 0x80000000u, 0xffffffffu,
                          0xdeadbeefu};
    exr_result rc;
    memset(&img, 0, sizeof(img));
    img.num_parts = 1;
    img.parts = &part;
    memset(&part, 0, sizeof(part));
    part.header.num_channels = 1;
    part.header.channels = channels;
    memset(channels, 0, sizeof(channels));
    channels[0] = (exr_channel){"Z", EXR_PIXEL_UINT, 1, 1, 0};
    part.header.data_window.min_x = 0;
    part.header.data_window.min_y = 0;
    part.header.data_window.max_x = 2;
    part.header.data_window.max_y = 1;
    part.header.display_window = part.header.data_window;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.width = 3;
    part.height = 2;
    part.images = images;
    images[0] = pixels;
    part.header.compression = EXR_COMPRESSION_HTJ2K32;
    {
        void *buf = NULL;
        size_t sz = 0;
        rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_HTJ2K32);
        if (rc != EXR_SUCCESS) {
            g_fail++;
            printf("  FAIL: HTJ2K UINT encode: %s\n", exr_result_string(rc));
            return;
        }
        memset(&dec, 0, sizeof(dec));
        rc = exr_load_from_memory(buf, sz, NULL, &dec);
        free(buf);
        if (!EXR_OK(rc)) {
            g_fail++;
            printf("  FAIL: HTJ2K UINT decode: %s\n", exr_result_string(rc));
            return;
        }
    }
    if (dec.num_parts != 1 || dec.parts[0].header.num_channels != 1) {
        g_fail++;
        printf("  FAIL: HTJ2K UINT roundtrip part/channel count\n");
    } else {
        const unsigned char *got =
            (const unsigned char *)dec.parts[0].images[0];
        if (memcmp(got, pixels, sizeof(pixels)) != 0) {
            g_fail++;
            printf("  FAIL: HTJ2K UINT pixel mismatch\n");
        }
    }
    if (g_fail == 0) {
        g_pass++;
        printf("  ok: HTJ2K UINT encode round-trips losslessly\n");
    }
    exr_image_free(&dec);
}

/* OpenEXR (OpenJPH 0.32) splits each HTJ2K tile into one tile-part per
 * resolution. The fixture is OpenEXR's HTJ2K32 encoding of the image below:
 * three chunks of six tile-parts each, HALF A,B,G,R and FLOAT Z (its QCC).
 * It must decode to the source pixels, and broken tile-part sequences must
 * fail cleanly. */
static void jph_multi_tile_part_fixture(void) {
    enum { W = 47, H = 70, N = W * H };
    static uint16_t h[4][N];
    static float z[N], f[N];
    size_t size = 0, sot = 0, sots = 0;
    uint8_t *file = read_test_file("test/unit/regression/htj2k32_tile_parts_openexr.exr", &size);
    exr_image img;
    int ok = file != NULL;
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < N; ++i)
            f[i] = (float)(i % W) * 0.031f + (float)(i / W) * 0.017f + (float)c * 0.5f - 1.0f;
        exr_float_to_half(f, h[c], N);
    }
    for (int i = 0; i < N; ++i)
        z[i] = (float)((i % W) * (i / W)) * 0.25f - 3.0f + 1e-3f * (float)(i % W);
    memset(&img, 0, sizeof(img));
    if (ok && exr_load_from_memory(file, size, NULL, &img) == EXR_SUCCESS &&
        img.num_parts == 1 && img.parts[0].header.num_channels == 5 &&
        img.parts[0].width == W && img.parts[0].height == H) {
        for (int c = 0; c < 4; ++c)
            if (memcmp(img.parts[0].images[c], h[c], sizeof(h[c])) != 0) ok = 0;
        if (memcmp(img.parts[0].images[4], z, sizeof(z)) != 0) ok = 0;
        exr_image_free(&img);
    } else {
        ok = 0;
    }
    CHECK(ok, "HTJ2K multi-tile-part (OpenEXR) fixture decodes to its source");
    if (ok) printf("  ok: HTJ2K multi-tile-part OpenEXR fixture decodes\n");

    /* The second SOT of the first codestream (Lsot 10, TPsot 1, TNsot 6). */
    for (size_t i = 0; file && i + 12 <= size; ++i) {
        if (file[i] == 0xff && file[i + 1] == 0x90 && file[i + 2] == 0 &&
            file[i + 3] == 10 && file[i + 10] == 1 && file[i + 11] == 6) {
            sot = i;
            break;
        }
    }
    for (size_t i = 0; file && i + 12 <= size; ++i)
        sots += file[i] == 0xff && file[i + 1] == 0x90 && file[i + 2] == 0 && file[i + 3] == 10;
    CHECK(sot != 0 && sots == 18, "multi-tile-part fixture has 3 x 6 tile-parts");
    if (sot) {
        /* TPsot out of order, TNsot changed, Psot too short / past the end,
         * Isot nonzero, and Psot 0 (runs to EOC) on a non-final part. */
        /* off 6 sets the whole big-endian Psot (UINT32_MAX: one byte short
         * of the real length). */
        static const struct { size_t off; uint32_t val; } edits[] = {
            {10, 2}, {11, 5}, {11, 1}, {4, 0xff}, {5, 1},
            {6, 5u}, {6, 0x7fffffffu}, {6, 0u}, {6, UINT32_MAX}};
        int clean = 1;
        for (size_t e = 0; e < sizeof(edits) / sizeof(edits[0]); ++e) {
            uint8_t *bad = (uint8_t *)malloc(size);
            exr_image out;
            exr_result rc;
            if (!bad) { clean = 0; break; }
            memcpy(bad, file, size);
            if (edits[e].off == 6) {
                uint32_t psot = edits[e].val;
                if (psot == UINT32_MAX) /* one byte short */
                    psot = ((uint32_t)bad[sot + 6] << 24 | (uint32_t)bad[sot + 7] << 16 |
                            (uint32_t)bad[sot + 8] << 8 | bad[sot + 9]) - 1u;
                bad[sot + 6] = (uint8_t)(psot >> 24);
                bad[sot + 7] = (uint8_t)(psot >> 16);
                bad[sot + 8] = (uint8_t)(psot >> 8);
                bad[sot + 9] = (uint8_t)psot;
            } else {
                bad[sot + edits[e].off] = (uint8_t)edits[e].val;
            }
            memset(&out, 0, sizeof(out));
            rc = exr_load_from_memory(bad, size, NULL, &out);
            if (rc == EXR_SUCCESS) { clean = 0; exr_image_free(&out); }
            free(bad);
        }
        CHECK(clean, "broken HTJ2K tile-part sequences are rejected");
        if (clean) printf("  ok: broken HTJ2K tile-part sequences are rejected\n");
    }
    free(file);
}

/* Mixed HALF and FLOAT/UINT channels with an RGB triplet: the HALF channels
 * take int32 coefficients with K_max 20 and the others int64 with a QCC, in
 * both directions of the mix; every case must round-trip bit-exactly. */
/* With several threads, HTJ2K encodes a chunk's code blocks and wavelet
 * planes in parallel and decodes its code blocks after parsing every
 * packet. The bytes and pixels must not depend on the thread count: one
 * chunk (all threads inside it), several chunks (shared out), RCT on HALF
 * planes and an int64 FLOAT plane. */
static void jph_threads_match_serial(void) {
    enum { W = 301, MAXH = 530 };
    static uint32_t data[4][W * MAXH];
    static const int heights[2] = {200, MAXH};
    static const exr_compression comps[2] = {EXR_COMPRESSION_HTJ2K256,
                                             EXR_COMPRESSION_HTJ2K32};
    const char *names[4] = {"B", "G", "R", "Z"};
    const exr_pixel_type types[4] = {EXR_PIXEL_HALF, EXR_PIXEL_HALF, EXR_PIXEL_HALF,
                                     EXR_PIXEL_FLOAT};
    int saved = exr_get_num_threads();
    uint32_t rng = 0x9e3779b9u;
    int bytes_ok = 1, pixels_ok = 1;
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < W * MAXH; ++i) {
            rng = rng * 1664525u + 1013904223u;
            int x = i % W, y = i / W;
            if (types[c] == EXR_PIXEL_HALF) {
                /* smooth with noise: most blocks have few significant bits */
                uint16_t h = (uint16_t)(0x3800u + ((x * 7 + y * 3 + c * 50) & 0x3ffu) +
                                        ((rng >> 28) & 3u));
                ((uint16_t *)data[c])[i] = (rng & 0xf00u) ? h : (uint16_t)(rng >> 16 & 0x3bffu);
            } else {
                float f = (float)(x - y) * 0.25f + (float)(rng >> 24) / 256.0f;
                memcpy(&data[c][i], &f, 4);
            }
        }
    }
    for (int hi = 0; hi < 2; ++hi) {
        for (int ci = 0; ci < 2; ++ci) {
            exr_image img;
            exr_part part;
            exr_channel ch[4];
            void *images[4], *ref = NULL;
            size_t ref_size = 0;
            int H = heights[hi];
            memset(&img, 0, sizeof(img));
            memset(&part, 0, sizeof(part));
            memset(ch, 0, sizeof(ch));
            for (int c = 0; c < 4; ++c) {
                strcpy(ch[c].name, names[c]);
                ch[c].pixel_type = types[c];
                ch[c].x_sampling = 1;
                ch[c].y_sampling = 1;
                images[c] = data[c];
            }
            part.header.part_type = EXR_PART_SCANLINE;
            part.header.compression = comps[ci];
            part.header.line_order = EXR_LINEORDER_INCREASING_Y;
            part.header.data_window.max_x = W - 1;
            part.header.data_window.max_y = H - 1;
            part.header.display_window = part.header.data_window;
            part.header.pixel_aspect_ratio = 1.0f;
            part.header.screen_window_width = 1.0f;
            part.header.num_channels = 4;
            part.header.channels = ch;
            part.width = W;
            part.height = H;
            part.images = images;
            img.num_parts = 1;
            img.parts = &part;
            static const int threads[3] = {1, 3, 8};
            for (int ti = 0; ti < 3; ++ti) {
                void *buf = NULL;
                size_t sz = 0;
                exr_set_num_threads(threads[ti]);
                if (!EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &img, comps[ci])) || !buf) {
                    bytes_ok = 0;
                    continue;
                }
                if (ti == 0) {
                    ref = buf;
                    ref_size = sz;
                } else {
                    if (sz != ref_size || memcmp(buf, ref, sz) != 0) bytes_ok = 0;
                    free(buf);
                }
            }
            for (int ti = 0; ti < 3 && ref; ++ti) {
                exr_image dec;
                memset(&dec, 0, sizeof(dec));
                exr_set_num_threads(threads[ti]);
                if (!EXR_OK(exr_load_from_memory(ref, ref_size, NULL, &dec)) ||
                    dec.num_parts != 1 || dec.parts[0].header.num_channels != 4) {
                    pixels_ok = 0;
                    exr_image_free(&dec);
                    continue;
                }
                for (int c = 0; c < 4; ++c)
                    if (memcmp(dec.parts[0].images[c], data[c],
                               (size_t)W * H * (types[c] == EXR_PIXEL_HALF ? 2u : 4u)) != 0)
                        pixels_ok = 0;
                exr_image_free(&dec);
            }
            free(ref);
        }
    }
    exr_set_num_threads(saved);
    CHECK(bytes_ok, "HTJ2K bytes do not depend on the thread count");
    CHECK(pixels_ok, "HTJ2K decodes losslessly with any thread count");
}

/* All-HALF chunks take the fused finest-level decode (wavelet, RCT, NLT and
 * pack in row bands, the bands on workers for large chunks). It must stay
 * lossless for RGB (RCT) and non-RGB parts, odd sizes, a last chunk of one
 * line (whole-plane path) or of five, and any thread count. */
static void jph_fused_half_roundtrip(void) {
    static const struct { int w, h, n; const char *names[4]; } cases[4] = {
        {1103, 517, 4, {"A", "B", "G", "R"}},
        {1100, 513, 3, {"B", "G", "R", NULL}},
        {37, 19, 3, {"B", "G", "R", NULL}},
        {641, 262, 2, {"A", "Y", NULL, NULL}}};
    static const exr_compression comps[2] = {EXR_COMPRESSION_HTJ2K256,
                                             EXR_COMPRESSION_HTJ2K32};
    static const int threads[3] = {1, 4, 16};
    int saved = exr_get_num_threads();
    uint32_t rng = 0x2545f491u;
    int ok = 1;
    for (int ci = 0; ci < 4 && ok; ++ci) {
        int W = cases[ci].w, H = cases[ci].h, n = cases[ci].n;
        size_t N = (size_t)W * (size_t)H;
        uint16_t *data[4] = {NULL, NULL, NULL, NULL};
        void *images[4];
        exr_channel ch[4];
        memset(ch, 0, sizeof(ch));
        for (int c = 0; c < n; ++c) {
            data[c] = (uint16_t *)malloc(N * 2u);
            if (!data[c]) { ok = 0; break; }
            for (size_t i = 0; i < N; ++i) {
                int x = (int)(i % (size_t)W), y = (int)(i / (size_t)W);
                rng = rng * 1664525u + 1013904223u;
                uint16_t h = (uint16_t)(0x3400u + ((x * 5 + y * 9 + c * 77) & 0x7ffu) +
                                        ((rng >> 29) & 3u));
                if ((rng & 0x7f00u) == 0u) h = (uint16_t)((rng >> 16) & 0xbbffu);
                data[c][i] = h; /* never Inf/NaN: exponent bits below 0x7c00 */
            }
            strcpy(ch[c].name, cases[ci].names[c]);
            ch[c].pixel_type = EXR_PIXEL_HALF;
            ch[c].x_sampling = 1;
            ch[c].y_sampling = 1;
            images[c] = data[c];
        }
        for (int k = 0; k < 2 && ok; ++k) {
            exr_image img;
            exr_part part;
            void *buf = NULL;
            size_t sz = 0;
            memset(&img, 0, sizeof(img));
            memset(&part, 0, sizeof(part));
            part.header.part_type = EXR_PART_SCANLINE;
            part.header.compression = comps[k];
            part.header.line_order = EXR_LINEORDER_INCREASING_Y;
            part.header.data_window.max_x = W - 1;
            part.header.data_window.max_y = H - 1;
            part.header.display_window = part.header.data_window;
            part.header.pixel_aspect_ratio = 1.0f;
            part.header.screen_window_width = 1.0f;
            part.header.num_channels = n;
            part.header.channels = ch;
            part.width = W;
            part.height = H;
            part.images = images;
            img.num_parts = 1;
            img.parts = &part;
            exr_set_num_threads(1);
            if (!EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &img, comps[k])) || !buf) {
                ok = 0;
                break;
            }
            for (int ti = 0; ti < 3 && ok; ++ti) {
                exr_image dec;
                memset(&dec, 0, sizeof(dec));
                exr_set_num_threads(threads[ti]);
                if (!EXR_OK(exr_load_from_memory(buf, sz, NULL, &dec)) ||
                    dec.num_parts != 1 || dec.parts[0].header.num_channels != n) {
                    ok = 0;
                } else {
                    for (int c = 0; c < n; ++c)
                        if (memcmp(dec.parts[0].images[c], data[c], N * 2u) != 0) ok = 0;
                }
                exr_image_free(&dec);
            }
            free(buf);
        }
        for (int c = 0; c < n; ++c) free(data[c]);
    }
    exr_set_num_threads(saved);
    CHECK(ok, "HTJ2K all-HALF parts decode losslessly through the fused stage");
}

static void jph_encode_mixed_rgb_roundtrip(void) {
    enum { W = 37, H = 19, N = W * H };
    static const struct { exr_pixel_type rgb, extra; const char *extra_name; } cases[3] = {
        {EXR_PIXEL_HALF, EXR_PIXEL_FLOAT, "Z"},
        {EXR_PIXEL_FLOAT, EXR_PIXEL_HALF, "A"},
        {EXR_PIXEL_HALF, EXR_PIXEL_UINT, "id"}};
    uint32_t rng = 0x51debeefu;
    int ok = 1;
    for (int k = 0; k < 3 && ok; ++k) {
        static uint32_t data[4][N]; /* largest sample: 4 bytes */
        exr_image img, dec;
        exr_part part;
        exr_channel ch[4];
        void *images[4], *buf = NULL;
        size_t sz = 0, qcc = 0;
        const char *names[4] = {"B", "G", "R", cases[k].extra_name};
        exr_pixel_type types[4] = {cases[k].rgb, cases[k].rgb, cases[k].rgb, cases[k].extra};
        int order[4];
        exr_result rc;
        for (int c = 0; c < 4; ++c) {
            for (int i = 0; i < N; ++i) {
                rng = rng * 1664525u + 1013904223u;
                if (types[c] == EXR_PIXEL_HALF) {
                    uint16_t h = (uint16_t)(rng >> 16);
                    if ((h & 0x7c00u) == 0x7c00u) h &= 0xbfffu; /* no Inf/NaN */
                    ((uint16_t *)data[c])[i] = h;
                } else if (types[c] == EXR_PIXEL_FLOAT) {
                    uint32_t f = rng;
                    if ((f & 0x7f800000u) == 0x7f800000u) f &= 0xbfffffffu;
                    data[c][i] = f;
                } else {
                    data[c][i] = rng;
                }
            }
        }
        /* channels sorted by name */
        {
            int n = 0;
            for (int c = 0; c < 4; ++c) order[n++] = c;
            for (int a = 0; a < 4; ++a)
                for (int b = a + 1; b < 4; ++b)
                    if (strcmp(names[order[b]], names[order[a]]) < 0) {
                        int t = order[a]; order[a] = order[b]; order[b] = t;
                    }
        }
        memset(&img, 0, sizeof(img));
        memset(&dec, 0, sizeof(dec));
        memset(&part, 0, sizeof(part));
        memset(ch, 0, sizeof(ch));
        for (int c = 0; c < 4; ++c) {
            strcpy(ch[c].name, names[order[c]]);
            ch[c].pixel_type = types[order[c]];
            ch[c].x_sampling = 1;
            ch[c].y_sampling = 1;
            images[c] = data[order[c]];
        }
        part.header.part_type = EXR_PART_SCANLINE;
        part.header.compression = EXR_COMPRESSION_HTJ2K256;
        part.header.line_order = EXR_LINEORDER_INCREASING_Y;
        part.header.data_window.max_x = W - 1;
        part.header.data_window.max_y = H - 1;
        part.header.display_window = part.header.data_window;
        part.header.pixel_aspect_ratio = 1.0f;
        part.header.screen_window_width = 1.0f;
        part.header.num_channels = 4;
        part.header.channels = ch;
        part.width = W;
        part.height = H;
        part.images = images;
        img.num_parts = 1;
        img.parts = &part;
        rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_HTJ2K256);
        if (!EXR_OK(rc) || !buf) { ok = 0; break; }
        {
            const uint8_t *bytes = (const uint8_t *)buf;
            for (size_t i = 0; i + 4 < sz; ++i) /* QCC, Lqcc 20, the wide comps */
                qcc += bytes[i] == 0xff && bytes[i + 1] == 0x5d && bytes[i + 2] == 0 &&
                       bytes[i + 3] == 20 &&
                       (k != 1 ? bytes[i + 4] == 3 : bytes[i + 4] < 3);
        }
        if (qcc != (k == 1 ? 3u : 1u)) ok = 0;
        rc = exr_load_from_memory(buf, sz, NULL, &dec);
        free(buf);
        if (!EXR_OK(rc) || dec.parts[0].header.num_channels != 4) { ok = 0; break; }
        for (int c = 0; c < 4; ++c) {
            size_t bytes = (size_t)N * (types[order[c]] == EXR_PIXEL_HALF ? 2u : 4u);
            if (dec.parts[0].header.channels[c].pixel_type != types[order[c]] ||
                memcmp(dec.parts[0].images[c], data[order[c]], bytes) != 0)
                ok = 0;
        }
        exr_image_free(&dec);
    }
    CHECK(ok, "HTJ2K mixed RGB + HALF/FLOAT/UINT (per-component K_max) round-trips");
    if (ok) printf("  ok: HTJ2K mixed RGB per-component K_max round-trips\n");
}

/* Mixed half + float channels in one HTJ2K codestream must encode and then
 * decode back losslessly (reversible 5/3 + per-component bit depth). */
static void jph_encode_mixed_precision_roundtrip(void) {
    exr_image img, dec;
    exr_part part;
    exr_channel channels[2];
    void *images[2];
    /* 2x2 half "A" and 2x2 float "Z" with non-trivial values. */
    uint16_t half_pixels[4] = {0x3c00, 0x4000, 0xbc00, 0x0001};
    float float_pixels[4] = {0.0f, 1.5f, -2.5f, 12345.678f};
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    int ok = 0;

    memset(&img, 0, sizeof(img));
    memset(&dec, 0, sizeof(dec));
    memset(&part, 0, sizeof(part));
    memset(channels, 0, sizeof(channels));
    memset(images, 0, sizeof(images));

    strcpy(channels[0].name, "A");
    channels[0].pixel_type = EXR_PIXEL_HALF;
    channels[0].x_sampling = 1;
    channels[0].y_sampling = 1;
    strcpy(channels[1].name, "Z");
    channels[1].pixel_type = EXR_PIXEL_FLOAT;
    channels[1].x_sampling = 1;
    channels[1].y_sampling = 1;
    images[0] = half_pixels;
    images[1] = float_pixels;

    part.header.part_type = EXR_PART_SCANLINE;
    part.header.compression = EXR_COMPRESSION_HTJ2K32;
    part.header.line_order = EXR_LINEORDER_INCREASING_Y;
    part.header.data_window.min_x = 0;
    part.header.data_window.min_y = 0;
    part.header.data_window.max_x = 1;
    part.header.data_window.max_y = 1;
    part.header.display_window = part.header.data_window;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.header.num_channels = 2;
    part.header.channels = channels;
    part.width = 2;
    part.height = 2;
    part.images = images;

    img.num_parts = 1;
    img.parts = &part;

    rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_HTJ2K32);
    if (rc == EXR_SUCCESS && buf && sz) {
        rc = exr_load_from_memory(buf, sz, NULL, &dec);
        if (rc == EXR_SUCCESS && dec.num_parts == 1 &&
            dec.parts[0].header.num_channels == 2) {
            /* channels come back sorted by name: A (half), Z (float) */
            const exr_part *dp = &dec.parts[0];
            ok = memcmp(dp->images[0], half_pixels, sizeof(half_pixels)) == 0 &&
                 memcmp(dp->images[1], float_pixels, sizeof(float_pixels)) == 0;
        }
    }
    CHECK(ok, "HTJ2K mixed HALF/FLOAT encode round-trips losslessly");
    if (ok)
        printf("  ok: HTJ2K mixed HALF/FLOAT encode round-trips losslessly\n");
    else
        printf("  FAIL: HTJ2K mixed precision round-trip rc=%s size=%zu\n",
               exr_result_string(rc), sz);
    if (EXR_OK(rc)) exr_image_free(&dec);
    free(buf);
}

/* Each pattern produces a wavelet coefficient whose magnitude exceeds 33
 * bits. Test the codec directly so the raw-chunk fallback cannot mask it. */
static void jph_encode_wide_coefficients(void) {
    static const struct {
        int width, height, channels;
        unsigned pattern_size;
        uint8_t pattern[16];
    } cases[] = {
        {4, 4, 2, 10, {0x76, 0x77, 0xed, 0xe9, 0xed, 0x78, 0x78, 0x78, 0x78, 0xff}},
        {4, 4, 1, 5, {0, 0, 0xff, 0xff, 0xff}},
        {17, 11, 2, 16, {0x76, 0x77, 0xed, 0xe9, 0xed, 0xe5, 0x03, 0x78,
                         0xff, 0xff, 0x78, 0x78, 0x78, 0x78, 0x78, 0xff}},
    };
    const exr_channel mixed[] = {
        {"A", EXR_PIXEL_HALF, 1, 1, 0}, {"Z", EXR_PIXEL_FLOAT, 1, 1, 0}
    };
    const exr_channel uint_channel = {"id", EXR_PIXEL_UINT, 1, 1, 0};
    uint8_t input[17 * 11 * 6], decoded[sizeof(input)];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const exr_codec_ctx ctx = {
            .compression = EXR_COMPRESSION_HTJ2K256,
            .channels = cases[i].channels == 2 ? mixed : &uint_channel,
            .num_channels = cases[i].channels,
            .width = cases[i].width, .num_lines = cases[i].height,
        };
        size_t size = (size_t)ctx.width * (size_t)ctx.num_lines *
                      (ctx.num_channels == 2 ? 6u : 4u);
        for (size_t j = 0; j < size; ++j)
            input[j] = cases[i].pattern[j % cases[i].pattern_size];
        exr_out_buf encoded = {0};
        exr_result rc = exr_jph_compress(&ctx, input, size, &encoded);
        CHECK(rc == EXR_SUCCESS && encoded.size > 0 &&
              exr_jph_decompress(&ctx, encoded.data, encoded.size, decoded, size) == EXR_SUCCESS &&
              memcmp(input, decoded, size) == 0,
              "HTJ2K round-trip with a 34-bit wavelet coefficient");
        free(encoded.data);
    }

    const int64_t too_wide = INT64_C(1) << 33;
    uint8_t block[512];
    uint32_t missing, lengths[2];
    size_t size = 0;
    CHECK(jph_encode_block(&too_wide, NULL, 1, 1, 0, 0, 1, 1, 33,
                          &missing, lengths, block, sizeof(block), &size) == EXR_ERROR_CORRUPT,
          "HTJ2K block encoder rejects a magnitude that overlaps the sign bit");
}

/* The AVX2 block encoder packs MagSgn and VLC bits raw and stuffs them at
 * the end; its bytes must match the scalar writer's. Random blocks of every
 * shape mix sparse, small, large and all-ones magnitudes, which drive the
 * 0xFF and 0x8F/0x7F stuffing rules and the U-VLC extension codes. */
static void jph_encode_block_avx2_matches_scalar(void) {
#if defined(EXR_X86)
    if (!(exr_cpu_caps() & EXR_SIMD_AVX2)) return;
    enum { W = 128, H = 32, STRIDE = 131 };
    static int32_t plane[STRIDE * (H + 3)];
    static uint8_t out_s[65536 + 3072 + 2], out_v[sizeof(out_s)];
    uint64_t seed = 0x243F6A8885A308D3ULL;
    int mismatches = 0, encoded = 0;
    for (int iter = 0; iter < 600; ++iter) {
        uint32_t r, kmax, w, h, x0, y0, mode;
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        r = (uint32_t)(seed >> 33);
        kmax = 2u + r % 29u;                 /* 2..30: the int32 path */
        w = 1u + (r >> 5) % W;
        h = 1u + (r >> 12) % H;
        if (iter % 4 == 0) { w = W; h = H; }
        x0 = (r >> 17) % 3u;
        y0 = (r >> 19) % 3u;
        mode = (r >> 21) % 5u;
        for (size_t i = 0; i < sizeof(plane) / sizeof(plane[0]); ++i) {
            int64_t limit = ((int64_t)1 << (kmax - 1u)) - 1;
            int64_t v;
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            r = (uint32_t)(seed >> 33);
            switch (mode) {
            case 0: v = (r % 8u) ? 0 : (int64_t)(r >> 4) % (limit + 1); break;
            case 1: v = (int64_t)(r >> 4) % (limit < 7 ? limit + 1 : 8); break;
            case 2: v = (int64_t)(r >> 4) % (limit + 1); break;
            case 3: v = (r % 3u) ? limit : (int64_t)(r >> 4) % (limit + 1); break;
            default: v = (r % 2u) ? limit >> ((r >> 8) % kmax) : 0; break;
            }
            plane[i] = (int32_t)((r & 1u) ? -v : v);
        }
        uint32_t miss_s = 0, miss_v = 0, len_s[2] = {0}, len_v[2] = {0};
        size_t size_s = 0, size_v = 0;
        exr_cpu_caps_force(0);
        exr_result rc_s = jph_encode_block(NULL, plane, sizeof(plane) / sizeof(plane[0]),
            STRIDE, x0, y0, w, h, kmax, &miss_s, len_s, out_s, sizeof(out_s), &size_s);
        exr_cpu_caps_force(-1);
        exr_result rc_v = jph_encode_block(NULL, plane, sizeof(plane) / sizeof(plane[0]),
            STRIDE, x0, y0, w, h, kmax, &miss_v, len_v, out_v, sizeof(out_v), &size_v);
        if (rc_s != rc_v || miss_s != miss_v || size_s != size_v ||
            len_s[0] != len_v[0] || len_s[1] != len_v[1] ||
            memcmp(out_s, out_v, size_s) != 0)
            ++mismatches;
        if (rc_s == EXR_SUCCESS && size_s) ++encoded;
    }
    CHECK(mismatches == 0, "HTJ2K AVX2 block encoder bytes match the scalar encoder");
    CHECK(encoded > 500, "HTJ2K block encoder comparison encoded its blocks");
#endif
}

static unsigned rd_u32le(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}

static unsigned long long rd_u64le(const unsigned char *p) {
    return (unsigned long long)rd_u32le(p) |
           ((unsigned long long)rd_u32le(p + 4) << 32);
}

static int first_scanline_payload(void *buf, size_t sz, size_t *payload,
                                  unsigned *payload_size) {
    unsigned char *p = (unsigned char *)buf;
    size_t pos = 8;
    unsigned long long chunk_off;

    while (pos < sz && p[pos] != 0) {
        int32_t attr_size;
        while (pos < sz && p[pos] != 0) pos++;
        if (pos >= sz) return 0;
        pos++;
        while (pos < sz && p[pos] != 0) pos++;
        if (pos >= sz || pos + 5 > sz) return 0;
        pos++;
        attr_size = (int32_t)rd_u32le(p + pos);
        pos += 4;
        if (attr_size < 0 || pos + (size_t)attr_size > sz) return 0;
        pos += (size_t)attr_size;
    }
    if (pos >= sz || pos + 9 > sz) return 0;
    pos++;
    chunk_off = rd_u64le(p + pos);
    if (chunk_off > sz || (size_t)chunk_off + 8 > sz) return 0;
    *payload_size = rd_u32le(p + (size_t)chunk_off + 4);
    *payload = (size_t)chunk_off + 8;
    return *payload + *payload_size <= sz;
}

/* The composed Lean Huffman parser found successful decodes with an
 * unwritten output suffix, and fast-path reads into declared padding bits. */
static void piz_huffman_budget_test(void) {
    uint16_t source[512], decoded[513];
    exr_channel channel;
    exr_codec_ctx ctx;
    memset(&channel, 0, sizeof(channel));
    channel.pixel_type = EXR_PIXEL_HALF;
    channel.x_sampling = channel.y_sampling = 1;
    memset(&ctx, 0, sizeof(ctx));
    ctx.alloc = exr_default_allocator();
    ctx.compression = EXR_COMPRESSION_PIZ;
    ctx.channels = &channel; ctx.num_channels = 1;
    ctx.width = 512; ctx.num_lines = 1;
    for (int fast = 0; fast < 2; ++fast) {
        uint8_t *packed = NULL;
        size_t size = 0, header;
        uint16_t lo, hi;
        uint32_t bits;
        exr_result rc;
        for (size_t i = 0; i < 512; ++i) source[i] = fast ? (uint16_t)(i % 16) : 0;
        ctx.width = 512;
        exr_out_buf result = {0};
        rc = exr_piz_compress(&ctx, (const uint8_t *)source, sizeof(source), &result);
        packed = result.data;
        size = result.size;
        CHECK(EXR_OK(rc) && size < sizeof(source), "PIZ budget regression creates compressed block");
        if (!EXR_OK(rc) || size >= sizeof(source)) { exr_free(ctx.alloc, packed); continue; }
        rc = exr_piz_decompress(&ctx, packed, size, (uint8_t *)decoded, sizeof(source));
        CHECK(EXR_OK(rc) && memcmp(source, decoded, sizeof(source)) == 0,
              "PIZ budget regression valid block round trips");
        ctx.width = 513;
        rc = exr_piz_decompress(&ctx, packed, size, (uint8_t *)decoded, sizeof(decoded));
        CHECK(rc == EXR_ERROR_CORRUPT, "PIZ rejects Huffman output shorter than requested");
        ctx.width = 511;
        rc = exr_piz_decompress(&ctx, packed, size, (uint8_t *)decoded, 511u * 2u);
        CHECK(rc == EXR_ERROR_CORRUPT, "PIZ rejects Huffman output longer than requested");
        ctx.width = 512;
        lo = exr_rd_u16(packed); hi = exr_rd_u16(packed + 2);
        header = 8 + (lo <= hi ? (size_t)(hi - lo + 1) : 0);
        CHECK(header + 20 <= size, "PIZ budget regression locates Huffman header");
        if (header + 20 <= size) {
            bits = exr_rd_u32(packed + header + 12);
            CHECK(fast ? bits >= 128 : bits < 128, "PIZ budget regression covers fast and fallback paths");
            exr_wr_u32(packed + header + 12, bits - 1);
            rc = exr_piz_decompress(&ctx, packed, size, (uint8_t *)decoded, sizeof(source));
            CHECK(rc == EXR_ERROR_CORRUPT, "PIZ rejects truncated declared Huffman bit count");
            exr_wr_u32(packed + header + 12, bits + 1);
            rc = exr_piz_decompress(&ctx, packed, size, (uint8_t *)decoded, sizeof(source));
            CHECK(rc == EXR_ERROR_CORRUPT, "PIZ rejects excess declared Huffman bit count");
        }
        exr_free(ctx.alloc, packed);
    }
}

static void zero_image(exr_image *img) {
    int p, c;
    for (p = 0; p < img->num_parts; ++p) {
        exr_part *part = &img->parts[p];
        for (c = 0; c < part->header.num_channels; ++c) {
            size_t ps =
                part->header.channels[c].pixel_type == EXR_PIXEL_HALF ? 2 : 4;
            memset(part->images[c], 0, (size_t)part->width * part->height * ps);
        }
    }
}

/* Load -> save (codec) -> reload -> must equal the original. */
static void roundtrip(const char *path, exr_compression comp, const char *name) {
    exr_image src, back;
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (roundtrip %s)\n", path, name);
        return;
    }
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, comp);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: save %s: %s\n", name, exr_result_string(rc));
        exr_image_free(&src);
        return;
    }
    rc = exr_load_from_memory(buf, sz, NULL, &back);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: reload %s: %s\n", name, exr_result_string(rc));
    } else {
        CHECK(back.parts[0].header.compression == comp, name);
        CHECK(images_equal(&src, &back), name);
        printf("  ok: roundtrip %s (%s, %zu bytes)\n", name, path, sz);
    }
    free(buf);
    exr_image_free(&src);
    exr_image_free(&back);
}

static void roundtrip_if_present(const char *path, exr_compression comp,
                                 const char *name) {
    if (!file_readable(path)) {
        printf("  skip: %s missing (roundtrip %s)\n", path, name);
        return;
    }
    roundtrip(path, comp, name);
}

static void context_roundtrip_tests(void) {
    exr_context *ctx = NULL;
    exr_image src, back;
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    int i;

    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));
    ctx = exr_context_create(NULL, &rc);
    CHECK(EXR_OK(rc) && ctx != NULL, "create reusable EXR context");
    if (!EXR_OK(rc) || !ctx) return;
    rc = exr_load_from_file_ctx(ctx, "data/asakusa.exr", NULL, &src);
    CHECK(EXR_OK(rc), "context load");
    if (EXR_OK(rc)) {
        for (i = 0; i < 2; ++i) {
            rc = exr_save_to_memory_ctx(ctx, &buf, &sz, NULL, &src,
                                        EXR_COMPRESSION_HTJ2K256);
            CHECK(EXR_OK(rc), "context HTJ2K save");
            if (!EXR_OK(rc)) break;
            rc = exr_load_from_memory_ctx(ctx, buf, sz, NULL, &back);
            CHECK(EXR_OK(rc) && images_equal(&src, &back),
                  "context HTJ2K load/reuse");
            exr_image_free(&back);
            free(buf);
            buf = NULL;
            sz = 0;
        }
    }
    free(buf);
    exr_image_free(&src);
    exr_image_free(&back);
    exr_context_destroy(ctx);
    printf("  ok: reusable context HTJ2K encode/decode\n");
}

/* Build a tiled image from a scanline source in-memory, save tiled, reload. */
static void tiled_roundtrip(const char *path, exr_compression comp,
                            const char *name) {
    exr_image src, back;
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (tiled rt)\n", path);
        return;
    }
    src.parts[0].header.tiled = 1;
    src.parts[0].header.part_type = EXR_PART_TILED;
    src.parts[0].header.tile_x_size = 64;
    src.parts[0].header.tile_y_size = 64;
    src.parts[0].header.level_mode = EXR_TILE_ONE_LEVEL;
    src.parts[0].header.rounding_mode = EXR_TILE_ROUND_DOWN;
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, comp);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: tiled save: %s\n", exr_result_string(rc));
        exr_image_free(&src);
        return;
    }
    rc = exr_load_from_memory(buf, sz, NULL, &back);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: tiled reload: %s\n", exr_result_string(rc));
    } else {
        CHECK(back.parts[0].header.tiled, "tiled flag preserved");
        CHECK(back.parts[0].header.compression == comp, name);
        CHECK(images_equal(&src, &back), "tiled roundtrip pixels");
        printf("  ok: tiled roundtrip (%s, %s, %zu bytes)\n", path, name, sz);
    }
    free(buf);
    exr_image_free(&src);
    exr_image_free(&back);
}

static void zstd_corruption_rejects(const char *path) {
    exr_image src, back;
    void *buf = NULL;
    size_t sz = 0, payload = 0;
    unsigned payload_size = 0;
    exr_result rc;
    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));

    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (zstd corrupt test)\n", path);
        return;
    }
    zero_image(&src);
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_ZSTD);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: zstd save for corruption test: %s\n",
               exr_result_string(rc));
        exr_image_free(&src);
        return;
    }
    if (!first_scanline_payload(buf, sz, &payload, &payload_size) ||
        payload_size == 0) {
        g_fail++;
        printf("  FAIL: could not locate zstd payload\n");
        free(buf);
        exr_image_free(&src);
        return;
    }
    ((unsigned char *)buf)[payload] ^= 0xffu;
    rc = exr_load_from_memory(buf, sz, NULL, &back);
    CHECK(!EXR_OK(rc), "corrupted zstd payload rejected");
    if (EXR_OK(rc)) exr_image_free(&back);
    printf("  ok: corrupted zstd payload rejected\n");
    free(buf);
    exr_image_free(&src);
}

/* TinyEXR 3.5.0 wrote zstd as compression 12 with its own layout; 13 is the
 * OpenEXR layout. Both fixtures hold the same pixels. */
static void zstd_layout_tests(void) {
    const char *legacy = "test/unit/regression/zstd_legacy_id12.exr";
    const char *openexr = "test/unit/regression/zstd_openexr.exr";
    exr_image a, b, c;
    void *buf = NULL;
    size_t sz = 0, payload = 0, i;
    unsigned payload_size = 0;
    int ch, same = 1;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    memset(&c, 0, sizeof(c));
    if (!EXR_OK(exr_load_from_file(legacy, NULL, &a)) ||
        !EXR_OK(exr_load_from_file(openexr, NULL, &b))) {
        g_fail++;
        printf("  FAIL: zstd layout fixtures do not load\n");
        exr_image_free(&a);
        return;
    }
    CHECK(a.parts[0].header.compression == EXR_COMPRESSION_ZSTD_LEGACY,
          "legacy zstd fixture is compression 12");
    CHECK(b.parts[0].header.compression == EXR_COMPRESSION_ZSTD,
          "OpenEXR zstd fixture is compression 13");
    for (ch = 0; ch < a.parts[0].header.num_channels; ++ch) {
        size_t n = (size_t)a.parts[0].width * (size_t)a.parts[0].height *
                   (a.parts[0].header.channels[ch].pixel_type == EXR_PIXEL_HALF
                        ? 2u : 4u);
        same &= memcmp(a.parts[0].images[ch], b.parts[0].images[ch], n) == 0;
    }
    CHECK(same, "legacy and OpenEXR zstd decode to the same pixels");

    /* A legacy part is rewritten as 13. */
    CHECK(EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &a,
                                    EXR_COMPRESSION_ZSTD_LEGACY)) &&
              EXR_OK(exr_load_from_memory(buf, sz, NULL, &c)) &&
              c.parts[0].header.compression == EXR_COMPRESSION_ZSTD,
          "legacy zstd is rewritten in the OpenEXR layout");
    exr_image_free(&c);

    /* Damaged chunk headers and truncated frames are rejected. */
    if (buf && first_scanline_payload(buf, sz, &payload, &payload_size) &&
        payload_size > 32) {
        static const size_t at[] = {0, 8, 12, 16, 25};
        for (i = 0; i < sizeof(at) / sizeof(at[0]); ++i) {
            unsigned char *q = (unsigned char *)buf + payload + at[i];
            memset(&c, 0, sizeof(c));
            *q ^= 0x5au;
            CHECK(!EXR_OK(exr_load_from_memory(buf, sz, NULL, &c)),
                  "damaged zstd chunk rejected");
            exr_image_free(&c);
            *q ^= 0x5au;
        }
    } else {
        g_fail++;
        printf("  FAIL: no compressed zstd chunk to damage\n");
    }
    printf("  ok: zstd layouts\n");
    free(buf);
    exr_image_free(&a);
    exr_image_free(&b);
}

#if defined(EXR_ENABLE_JXL_ENCODE) && defined(EXR_ENABLE_JXL_DECODE)
/* EXR_ATTR_JXL_MANTISSA_BITS: every HALF and FLOAT sample of `got` is `src`'s
 * rounded to `bits` mantissa bits. */
static int jxl_within_bound(const exr_image *src, const exr_image *got,
                            int bits) {
    const exr_part *a = &src->parts[0], *b = &got->parts[0];
    size_t n = (size_t)a->width * (size_t)a->height, i;
    int c, changed = 0;
    for (c = 0; c < a->header.num_channels; ++c) {
        int type = (int)a->header.channels[c].pixel_type;
        int half = type == EXR_PIXEL_HALF, mant = half ? 10 : 23;
        uint32_t sign = half ? 0x8000u : 0x80000000u;
        uint32_t inf = half ? 0x7c00u : 0x7f800000u;
        for (i = 0; i < n; ++i) {
            uint32_t x, y, xm, ym, step;
            if (half) {
                x = ((const uint16_t *)a->images[c])[i];
                y = ((const uint16_t *)b->images[c])[i];
            } else {
                x = ((const uint32_t *)a->images[c])[i];
                y = ((const uint32_t *)b->images[c])[i];
            }
            changed |= x != y;
            xm = x & ~sign;
            ym = y & ~sign;
            if (type == EXR_PIXEL_UINT || bits >= mant || xm >= inf) {
                if (x != y) return 0;
                continue;
            }
            step = 1u << (mant - bits);
            if ((x & sign) != (y & sign) || ym >= inf || (ym & (step - 1u)) ||
                (xm > ym ? xm - ym >= step : ym - xm > step / 2u))
                return 0;
        }
    }
    return changed;
}

/* Saves `src` losslessly and with `bits`, and checks the second is smaller and
 * within the bound. */
static void jxl_quantised(exr_image *src, int bits, const char *what) {
    void *full = NULL, *small = NULL;
    size_t full_size = 0, small_size = 0;
    exr_image got;
    memset(&got, 0, sizeof(got));
    CHECK(EXR_OK(exr_save_to_memory(&full, &full_size, NULL, src,
                                    EXR_COMPRESSION_JXL)) &&
              EXR_OK(exr_header_set_int_attribute(
                  NULL, &src->parts[0].header, EXR_ATTR_JXL_MANTISSA_BITS,
                  bits)) &&
              EXR_OK(exr_save_to_memory(&small, &small_size, NULL, src,
                                        EXR_COMPRESSION_JXL)) &&
              small_size < full_size &&
              EXR_OK(exr_load_from_memory(small, small_size, NULL, &got)) &&
              jxl_within_bound(src, &got, bits),
          what);
    printf("  %s: %zu -> %zu bytes at %d bits\n", what, full_size, small_size,
           bits);
    free(full);
    free(small);
    exr_image_free(&got);
}
#endif

#define JXL_LOSSY_W 96
#define JXL_LOSSY_H 64

/* FLOAT channels B, G, R (smooth) and Z, what jxl_lossy.exr holds. */
static int jxl_lossy_source(exr_image *img) {
    static float px[JXL_LOSSY_W * JXL_LOSSY_H * 4];
    static const float wl[4] = {450.0f, 550.0f, 650.0f, 750.0f};
    static const char *const names[4] = {"B", "G", "R", "Z"};
    size_t x, y, c;
    for (y = 0; y < JXL_LOSSY_H; ++y)
        for (x = 0; x < JXL_LOSSY_W; ++x)
            for (c = 0; c < 4; ++c)
                px[(y * JXL_LOSSY_W + x) * 4 + c] =
                    0.05f + (float)(x * (c + 1) + y * 2) / 600.0f +
                    (float)((x * 7 + y * 13 + c * 5) % 17) / 2000.0f;
    memset(img, 0, sizeof(*img));
    if (!EXR_OK(exr_spectral_setup_emissive(NULL, JXL_LOSSY_W, JXL_LOSSY_H, 4,
                                            wl, px, NULL, img)) ||
        img->parts[0].header.num_channels != 4)
        return 0;
    for (c = 0; c < 4; ++c) {
        char *to = img->parts[0].header.channels[c].name;
        memset(to, 0, EXR_MAX_NAME);
        memcpy(to, names[c], 1);
    }
    return 1;
}

/* The colour channels of `got` are close to `src`'s but not all equal, and
 * the others are equal. */
static int jxl_close(const exr_image *src, const exr_image *got) {
    const exr_part *a = &src->parts[0], *b = &got->parts[0];
    size_t n = (size_t)a->width * (size_t)a->height, i, coded = 0;
    double sum = 0.0;
    int c, changed = 0;
    if (b->width != a->width || b->height != a->height ||
        b->header.num_channels != a->header.num_channels)
        return 0;
    for (c = 0; c < a->header.num_channels; ++c) {
        const char *name = a->header.channels[c].name;
        int half = a->header.channels[c].pixel_type == EXR_PIXEL_HALF;
        if (strcmp(name, "R") && strcmp(name, "G") && strcmp(name, "B") &&
            strcmp(name, "Y")) {
            if (memcmp(a->images[c], b->images[c], n * (half ? 2u : 4u)))
                return 0;
            continue;
        }
        for (i = 0; i < n; ++i) {
            float x, y;
            double d;
            if (half) {
                exr_half_to_float((const uint16_t *)a->images[c] + i, &x, 1);
                exr_half_to_float((const uint16_t *)b->images[c] + i, &y, 1);
            } else {
                x = ((const float *)a->images[c])[i];
                y = ((const float *)b->images[c])[i];
            }
            d = x > y ? (double)x - y : (double)y - x;
            d /= (x < 0 ? -(double)x : (double)x) + 1.0;
            if (!(d < 0.25)) return 0;
            sum += d;
            changed |= x != y;
            ++coded;
        }
    }
    return coded && changed && sum / (double)coded < 0.02;
}

/* EXR_ATTR_JXL_DISTANCE */
static void jxl_lossy_tests(void) {
    const char *fixture = "test/unit/regression/jxl_lossy.exr";
    exr_image src, got;
    memset(&got, 0, sizeof(got));
    CHECK(jxl_lossy_source(&src), "lossy JXL source image");
#ifdef EXR_ENABLE_JXL_DECODE
    CHECK(EXR_OK(exr_load_from_file(fixture, NULL, &got)) &&
              jxl_close(&src, &got),
          "lossy JXL fixture decodes within tolerance");
    exr_image_free(&got);
#else
    CHECK(exr_load_from_file(fixture, NULL, &got) == EXR_ERROR_UNSUPPORTED,
          "lossy JXL read without decoder");
#endif
#ifdef EXR_ENABLE_JXL_ENCODE
    CHECK(EXR_OK(exr_header_set_float_attribute(
              NULL, &src.parts[0].header, EXR_ATTR_JXL_DISTANCE, 1.0f)),
          "set JXL distance");
#ifndef EXR_JXL_ENCODE_LIBJXL
    {
        void *buf = NULL;
        size_t sz = 0;
        CHECK(exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_JXL) ==
                  EXR_ERROR_UNSUPPORTED,
              "lossy JXL needs the libjxl backend");
        free(buf);
    }
#elif defined(EXR_ENABLE_JXL_DECODE)
    {
        void *buf = NULL, *full = NULL;
        size_t sz = 0, full_size = 0, payload = 0, i, n;
        unsigned payload_size = 0;
        exr_image plain, img;
        CHECK(jxl_lossy_source(&plain) &&
                  EXR_OK(exr_save_to_memory(&full, &full_size, NULL, &plain,
                                            EXR_COMPRESSION_JXL)) &&
                  EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &src,
                                            EXR_COMPRESSION_JXL)) &&
                  sz < full_size &&
                  EXR_OK(exr_load_from_memory(buf, sz, NULL, &got)) &&
                  jxl_close(&src, &got),
              "lossy JXL FLOAT RGB with a lossless Z");
        printf("  lossy JXL: %zu -> %zu bytes at distance 1\n", full_size, sz);
        exr_image_free(&got);
        if (getenv("EXR_TEST_WRITE_FIXTURES"))
            CHECK(EXR_OK(exr_save_to_file(fixture, &src, EXR_COMPRESSION_JXL)),
                  "write lossy JXL fixture");
        /* damaged version, channel count, channel index and stream length */
        if (buf && first_scanline_payload(buf, sz, &payload, &payload_size) &&
            payload_size > 64) {
            static const size_t at[] = {0, 4, 8, 12, 16, 20, 31};
            for (i = 0; i < sizeof(at) / sizeof(at[0]); ++i) {
                unsigned char *q = (unsigned char *)buf + payload + at[i];
                *q ^= 0x5au;
                CHECK(!EXR_OK(exr_load_from_memory(buf, sz, NULL, &got)),
                      "damaged lossy JXL chunk rejected");
                exr_image_free(&got);
                *q ^= 0x5au;
            }
        } else {
            g_fail++;
            printf("  FAIL: no lossy JXL chunk to damage\n");
        }
        /* a NaN keeps its chunk lossless */
        n = 4u * JXL_LOSSY_W;
        {
            const uint32_t nan_bits = 0x7fc00123u;
            memcpy(src.parts[0].images[2], &nan_bits, 4);
        }
        free(buf);
        buf = NULL;
        CHECK(EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &src,
                                        EXR_COMPRESSION_JXL)) &&
                  EXR_OK(exr_load_from_memory(buf, sz, NULL, &got)) &&
                  !memcmp(src.parts[0].images[2], got.parts[0].images[2], n),
              "lossy JXL keeps a NaN chunk lossless");
        exr_image_free(&got);
        free(buf);
        free(full);
        buf = full = NULL;
        exr_image_free(&plain);
        /* HALF, with alpha kept, scanline and tiled */
        memset(&img, 0, sizeof(img));
        CHECK(EXR_OK(exr_load_from_file("data/asakusa.exr", NULL, &img)) &&
                  EXR_OK(exr_header_set_float_attribute(
                      NULL, &img.parts[0].header, EXR_ATTR_JXL_DISTANCE,
                      1.0f)) &&
                  EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &img,
                                            EXR_COMPRESSION_JXL)) &&
                  EXR_OK(exr_load_from_memory(buf, sz, NULL, &got)) &&
                  jxl_close(&img, &got),
              "lossy JXL HALF");
        printf("  lossy JXL asakusa: %zu bytes\n", sz);
        exr_image_free(&got);
        exr_image_free(&img);
        free(buf);
    }
#endif
#endif
    exr_image_free(&src);
}

/* EXR_COMPRESSION_JXL: needs EXR_ENABLE_JXL_DECODE to read and
 * EXR_ENABLE_JXL_ENCODE to write. */
static void jxl_tests(void) {
    const char *fixture = "test/unit/regression/jxl_mixed.exr";
    exr_image src, back;
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));

    /* The fixture holds the same HALF/FLOAT/UINT pixels as the zstd one. */
    rc = exr_load_from_file(fixture, NULL, &back);
#ifdef EXR_ENABLE_JXL_DECODE
    CHECK(EXR_OK(rc) &&
              back.parts[0].header.compression == EXR_COMPRESSION_JXL &&
              EXR_OK(exr_load_from_file("test/unit/regression/zstd_openexr.exr",
                                        NULL, &src)) &&
              images_equal(&src, &back),
          "JXL fixture decodes bit-exactly");
    exr_image_free(&back);
    /* the same pixels as version 2 chunks, with float streams */
    CHECK(EXR_OK(exr_load_from_file("test/unit/regression/jxl_mixed_v2.exr",
                                    NULL, &back)) &&
              images_equal(&src, &back),
          "JXL version 2 fixture decodes bit-exactly");
    exr_image_free(&back);
#else
    CHECK(rc == EXR_ERROR_UNSUPPORTED, "JXL read without decoder");
    CHECK(EXR_OK(exr_load_from_file("test/unit/regression/zstd_openexr.exr",
                                    NULL, &src)),
          "load JXL test source");
#endif

#ifdef EXR_ENABLE_JXL_ENCODE
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_JXL);
    CHECK(EXR_OK(rc), "JXL save");
#else
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_JXL);
    CHECK(rc == EXR_ERROR_UNSUPPORTED, "JXL write without encoder");
#endif
#if defined(EXR_ENABLE_JXL_ENCODE) && defined(EXR_ENABLE_JXL_DECODE)
    {
        size_t payload = 0, i;
        unsigned payload_size = 0;
        roundtrip("test/unit/regression/flaga.exr", EXR_COMPRESSION_JXL,
                  "JXL-8ch");
        roundtrip("data/asakusa.exr", EXR_COMPRESSION_JXL, "JXL");
        tiled_roundtrip("data/asakusa.exr", EXR_COMPRESSION_JXL, "JXL");
        { /* quantised: HALF, then FLOAT */
            static float px[200 * 120 * 3];
            const float wl[3] = {450.0f, 550.0f, 650.0f};
            exr_image img;
            uint32_t seed = 1;
            memset(&img, 0, sizeof(img));
            CHECK(EXR_OK(exr_load_from_file("data/asakusa.exr", NULL, &img)),
                  "load asakusa");
            jxl_quantised(&img, 6, "JXL quantised HALF");
            exr_image_free(&img);
            for (i = 0; i < sizeof(px) / sizeof(px[0]); ++i) {
                seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                px[i] = (float)(i % 601) * 0.25f + (float)(seed % 97) * 1e-4f;
            }
            CHECK(EXR_OK(exr_spectral_setup_emissive(NULL, 200, 120, 3, wl, px,
                                                     NULL, &img)),
                  "float test image");
            jxl_quantised(&img, 9, "JXL quantised FLOAT");
            exr_image_free(&img);
        }
        /* Incompressible 256-wide data (random floats, 64 stacked rows):
         * libjxl's effort 1 wrote past its buffer on this. */
        {
            static float px[256 * 32];
            const float wavelength = 550.0f;
            exr_image noise, got;
            void *nbuf = NULL;
            size_t nsz = 0;
            uint32_t seed = 1;
            memset(&noise, 0, sizeof(noise));
            memset(&got, 0, sizeof(got));
            for (i = 0; i < sizeof(px) / sizeof(px[0]); ++i) {
                seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                memcpy(&px[i], &seed, sizeof(seed));
            }
            CHECK(EXR_OK(exr_spectral_setup_emissive(NULL, 256, 32, 1,
                                                     &wavelength, px, NULL,
                                                     &noise)) &&
                      EXR_OK(exr_save_to_memory(&nbuf, &nsz, NULL, &noise,
                                                EXR_COMPRESSION_JXL)) &&
                      EXR_OK(exr_load_from_memory(nbuf, nsz, NULL, &got)) &&
                      images_equal(&noise, &got),
                  "JXL noise round trip");
            free(nbuf);
            exr_image_free(&noise);
            exr_image_free(&got);
        }
        /* damaged payload header and stream length; truncated file */
        if (buf && first_scanline_payload(buf, sz, &payload, &payload_size) &&
            payload_size > 64) {
            static const size_t at[] = {0, 4, 8, 11, 12};
            for (i = 0; i < sizeof(at) / sizeof(at[0]); ++i) {
                unsigned char *q = (unsigned char *)buf + payload + at[i];
                *q ^= 0x5au;
                CHECK(!EXR_OK(exr_load_from_memory(buf, sz, NULL, &back)),
                      "damaged JXL chunk rejected");
                exr_image_free(&back);
                *q ^= 0x5au;
            }
            CHECK(!EXR_OK(exr_load_from_memory(buf, sz - 16, NULL, &back)),
                  "truncated JXL file rejected");
            exr_image_free(&back);
        } else {
            g_fail++;
            printf("  FAIL: no JXL chunk to damage\n");
        }
    }
#endif
    jxl_lossy_tests();
    printf("  ok: JXL\n");
    free(buf);
    exr_image_free(&src);
}

static int test_put_u8(uint8_t **p, uint8_t *end, uint8_t v) {
    if (*p >= end) return 0;
    *(*p)++ = v;
    return 1;
}

static int test_put_be16(uint8_t **p, uint8_t *end, uint16_t v) {
    return test_put_u8(p, end, (uint8_t)(v >> 8)) &&
           test_put_u8(p, end, (uint8_t)v);
}

static int test_put_be32(uint8_t **p, uint8_t *end, uint32_t v) {
    return test_put_u8(p, end, (uint8_t)(v >> 24)) &&
           test_put_u8(p, end, (uint8_t)(v >> 16)) &&
           test_put_u8(p, end, (uint8_t)(v >> 8)) &&
           test_put_u8(p, end, (uint8_t)v);
}

static int test_put_bytes(uint8_t **p, uint8_t *end, const uint8_t *src,
                          size_t n) {
    if ((size_t)(end - *p) < n) return 0;
    memcpy(*p, src, n);
    *p += n;
    return 1;
}

static size_t test_make_jph_profile_n(uint8_t *buf, size_t cap, uint16_t nch,
                                      uint8_t mc_trans,
                                      const uint8_t *tile_payload,
                                      size_t tile_payload_size) {
    uint8_t *p = buf;
    uint8_t *end = buf + cap;
    uint32_t psot;
    size_t i, payload_len;

    if (!buf || !tile_payload || nch == 0) return 0;
    if (tile_payload_size > UINT32_MAX - 14u) return 0;
    payload_len = 2u + (size_t)nch * 2u;
    if (payload_len > UINT32_MAX) return 0;
    psot = 14u + (uint32_t)tile_payload_size;

    if (!test_put_be16(&p, end, 0x4854u) ||
        !test_put_be32(&p, end, (uint32_t)payload_len) ||
        !test_put_be16(&p, end, nch))
        return 0;
    for (i = 0; i < nch; ++i)
        if (!test_put_be16(&p, end, (uint16_t)i)) return 0;
    if (!test_put_be16(&p, end, 0xff4fu) ||
        !test_put_be16(&p, end, 0xff51u) ||
        !test_put_be16(&p, end, (uint16_t)(38u + 3u * nch)) ||
        !test_put_be16(&p, end, 0x4000u) ||
        !test_put_be32(&p, end, 1u) || !test_put_be32(&p, end, 1u) ||
        !test_put_be32(&p, end, 0u) || !test_put_be32(&p, end, 0u) ||
        !test_put_be32(&p, end, 1u) || !test_put_be32(&p, end, 1u) ||
        !test_put_be32(&p, end, 0u) || !test_put_be32(&p, end, 0u) ||
        !test_put_be16(&p, end, nch))
        return 0;
    for (i = 0; i < nch; ++i) {
        if (!test_put_u8(&p, end, 0x8fu) ||
            !test_put_u8(&p, end, 1u) || !test_put_u8(&p, end, 1u))
            return 0;
    }
    if (!test_put_be16(&p, end, 0xff50u) ||
        !test_put_be16(&p, end, 6u) ||
        !test_put_be32(&p, end, 0x00020000u) ||
        !test_put_be16(&p, end, 0xff52u) ||
        !test_put_be16(&p, end, 12u) ||
        !test_put_u8(&p, end, 0u) || !test_put_u8(&p, end, 2u) ||
        !test_put_be16(&p, end, 1u) ||
        !test_put_u8(&p, end, mc_trans) || !test_put_u8(&p, end, 5u) ||
        !test_put_u8(&p, end, 5u) || !test_put_u8(&p, end, 3u) ||
        !test_put_u8(&p, end, 0x40u) || !test_put_u8(&p, end, 1u) ||
        !test_put_be16(&p, end, 0xff5cu) ||
        !test_put_be16(&p, end, 19u) ||
        !test_put_u8(&p, end, 0u))
        return 0;
    for (i = 0; i < 16; ++i)
        if (!test_put_u8(&p, end, 0x40u)) return 0;
    if (!test_put_be16(&p, end, 0xff76u) ||
        !test_put_be16(&p, end, 6u) ||
        !test_put_be16(&p, end, 0xffffu) ||
        !test_put_u8(&p, end, 0x8fu) || !test_put_u8(&p, end, 3u) ||
        !test_put_be16(&p, end, 0xff90u) ||
        !test_put_be16(&p, end, 10u) ||
        !test_put_be16(&p, end, 0u) ||
        !test_put_be32(&p, end, psot) ||
        !test_put_u8(&p, end, 0u) || !test_put_u8(&p, end, 1u) ||
        !test_put_be16(&p, end, 0xff93u) ||
        !test_put_bytes(&p, end, tile_payload, tile_payload_size) ||
        !test_put_be16(&p, end, 0xffd9u))
        return 0;
    return (size_t)(p - buf);
}

static size_t test_make_jph_profile(uint8_t *buf, size_t cap,
                                    const uint8_t *tile_payload,
                                    size_t tile_payload_size) {
    return test_make_jph_profile_n(buf, cap, 1u, 0u, tile_payload,
                                   tile_payload_size);
}

static void jph_frontend_rejects_malformed(void) {
    exr_channel ch;
    exr_channel ch3[3];
    exr_codec_ctx ctx;
    exr_codec_ctx ctx3;
    uint8_t dst[2] = {0, 0};
    uint8_t dst3[6] = {1, 2, 3, 4, 5, 6};
    uint8_t packet_ok[256];
    uint8_t packet_short[256];
    uint8_t packet_bad_scup[256];
    uint8_t packet_empty[256];
    uint8_t packet_empty_rct[256];
    uint8_t packet_bad_stuffing[256];
    size_t packet_ok_size, packet_short_size, packet_bad_scup_size;
    size_t packet_empty_size, packet_empty_rct_size, packet_bad_stuffing_size;
    const uint8_t bad_magic[] = {0x00, 0x00, 0x00, 0x00};
    const uint8_t no_codestream[] = {
        0x48, 0x54, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x00
    };
    const uint8_t only_soc[] = {
        0x48, 0x54, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x00,
        0xff, 0x4f
    };
    const uint8_t valid_profile_unsupported[] = {
        /* OpenEXR HT wrapper: magic, payload length, one-channel map. */
        0x48, 0x54, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x00,
        /* SOC */
        0xff, 0x4f,
        /* SIZ: HT profile, 1x1 image/tile, one signed 16-bit component. */
        0xff, 0x51, 0x00, 0x29, 0x40, 0x00,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x8f, 0x01, 0x01,
        /* CAP: Pcap bit for HTJ2K. */
        0xff, 0x50, 0x00, 0x06, 0x00, 0x02, 0x00, 0x00,
        /* COD: RPCL, one layer, no RCT, 5 decomps, 128x32 HT block, 5/3. */
        0xff, 0x52, 0x00, 0x0c, 0x00, 0x02, 0x00, 0x01,
        0x00, 0x05, 0x05, 0x03, 0x40, 0x01,
        /* QCD: reversible scalar quantization for 16 subbands. */
        0xff, 0x5c, 0x00, 0x13, 0x00,
        0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40,
        0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40,
        /* NLT: component 0, signed 16-bit, type 3. */
        0xff, 0x76, 0x00, 0x06, 0x00, 0x00, 0x8f, 0x03,
        /* SOT/SOD: one-byte tile payload, then EOC. */
        0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x0f, 0x00, 0x01, 0xff, 0x93, 0x00, 0xff, 0xd9
    };
    const uint8_t nonempty_packet_payload[] = {
        0xe2, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    const uint8_t short_packet_payload[] = {0xe2, 0x02};
    const uint8_t bad_scup_packet_payload[] = {0xe2, 0x00, 0x00};
    const uint8_t bad_stuffing_packet_payload[] = {
        0xe4, 0xff, 0x80, 0x02, 0x00
    };
    const uint8_t empty_packet_payload[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    const uint8_t empty_rct_packet_payload[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };

    memset(&ch, 0, sizeof(ch));
    strcpy(ch.name, "A");
    ch.pixel_type = EXR_PIXEL_HALF;
    ch.x_sampling = 1;
    ch.y_sampling = 1;
    memset(ch3, 0, sizeof(ch3));
    strcpy(ch3[0].name, "B");
    strcpy(ch3[1].name, "G");
    strcpy(ch3[2].name, "R");
    ch3[0].pixel_type = EXR_PIXEL_HALF;
    ch3[1].pixel_type = EXR_PIXEL_HALF;
    ch3[2].pixel_type = EXR_PIXEL_HALF;
    ch3[0].x_sampling = ch3[1].x_sampling = ch3[2].x_sampling = 1;
    ch3[0].y_sampling = ch3[1].y_sampling = ch3[2].y_sampling = 1;

    memset(&ctx, 0, sizeof(ctx));
    ctx.compression = EXR_COMPRESSION_HTJ2K32;
    ctx.channels = &ch;
    ctx.num_channels = 1;
    ctx.width = 1;
    ctx.num_lines = 1;
    memset(&ctx3, 0, sizeof(ctx3));
    ctx3.compression = EXR_COMPRESSION_HTJ2K32;
    ctx3.channels = ch3;
    ctx3.num_channels = 3;
    ctx3.width = 1;
    ctx3.num_lines = 1;

    packet_ok_size = test_make_jph_profile(packet_ok, sizeof(packet_ok),
                                           nonempty_packet_payload,
                                           sizeof(nonempty_packet_payload));
    packet_short_size = test_make_jph_profile(packet_short,
                                              sizeof(packet_short),
                                              short_packet_payload,
                                              sizeof(short_packet_payload));
    packet_bad_scup_size = test_make_jph_profile(packet_bad_scup,
                                                 sizeof(packet_bad_scup),
                                                 bad_scup_packet_payload,
                                                 sizeof(bad_scup_packet_payload));
    packet_empty_size = test_make_jph_profile(packet_empty,
                                              sizeof(packet_empty),
                                              empty_packet_payload,
                                              sizeof(empty_packet_payload));
    packet_empty_rct_size =
        test_make_jph_profile_n(packet_empty_rct, sizeof(packet_empty_rct),
                                3u, 1u, empty_rct_packet_payload,
                                sizeof(empty_rct_packet_payload));
    packet_bad_stuffing_size =
        test_make_jph_profile(packet_bad_stuffing,
                              sizeof(packet_bad_stuffing),
                              bad_stuffing_packet_payload,
                              sizeof(bad_stuffing_packet_payload));

    CHECK(exr_lines_per_block(EXR_COMPRESSION_HTJ2K32) == 32,
          "HTJ2K32 line count");
    CHECK(exr_lines_per_block(EXR_COMPRESSION_HTJ2K256) == 256,
          "HTJ2K256 line count");
    CHECK(exr_jph_decompress(&ctx, bad_magic, sizeof(bad_magic), dst,
                             sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH bad magic rejected");
    CHECK(exr_jph_decompress(&ctx, no_codestream, sizeof(no_codestream), dst,
                             sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH empty codestream rejected");
    CHECK(exr_jph_decompress(&ctx, only_soc, sizeof(only_soc), dst,
                             sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH truncated codestream rejected");
    CHECK(exr_jph_decompress(&ctx, valid_profile_unsupported,
                             sizeof(valid_profile_unsupported), dst,
                             sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH incomplete RPCL packet sequence rejected");
    dst[0] = 0x7a;
    dst[1] = 0x55;
    CHECK(packet_empty_size != 0 &&
              exr_jph_decompress(&ctx, packet_empty, packet_empty_size, dst,
                                 sizeof(dst)) == EXR_SUCCESS &&
              dst[0] == 0 && dst[1] == 0,
          "JPH complete all-empty packet sequence decodes zero block");
    CHECK(packet_empty_rct_size != 0 &&
              exr_jph_decompress(&ctx3, packet_empty_rct,
                                 packet_empty_rct_size, dst3,
                                 sizeof(dst3)) == EXR_SUCCESS &&
              memcmp(dst3, "\0\0\0\0\0\0", sizeof(dst3)) == 0,
          "JPH all-empty RCT packet sequence decodes zero RGB block");
    {
        test_alloc_stats stats;
        exr_allocator counting_alloc;
        memset(&stats, 0, sizeof(stats));
        counting_alloc.user = &stats;
        counting_alloc.alloc = test_counting_alloc;
        counting_alloc.free = test_counting_free;
        ctx.alloc = &counting_alloc;
        dst[0] = 0x11;
        dst[1] = 0x22;
        CHECK(exr_jph_decompress(&ctx, packet_empty, packet_empty_size, dst,
                                 sizeof(dst)) == EXR_SUCCESS &&
                  stats.allocs == stats.frees &&
                  dst[0] == 0 && dst[1] == 0,
              "JPH decode balances custom allocator allocations");
        ctx.alloc = NULL;
    }
    CHECK(packet_ok_size != 0 &&
              exr_jph_decompress(&ctx, packet_ok, packet_ok_size, dst,
                                 sizeof(dst)) == EXR_SUCCESS,
          "JPH non-empty packet entropy decode completes");
    CHECK(packet_short_size != 0 &&
              exr_jph_decompress(&ctx, packet_short, packet_short_size, dst,
                                 sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH packet codeblock byte overrun rejected");
    CHECK(packet_bad_scup_size != 0 &&
              exr_jph_decompress(&ctx, packet_bad_scup,
                                 packet_bad_scup_size, dst,
                                 sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH packet cleanup segment footer rejected");
    CHECK(packet_bad_stuffing_size != 0 &&
              exr_jph_decompress(&ctx, packet_bad_stuffing,
                                 packet_bad_stuffing_size, dst,
                                 sizeof(dst)) == EXR_ERROR_CORRUPT,
          "JPH packet stuffed MagSgn byte rejected");
    printf("  ok: HTJ2K/JPH front end rejects malformed payloads\n");
}

static int64_t test_floor_div_pow2(int64_t v, unsigned shift) {
    int64_t d = (int64_t)1 << shift;
    if (v >= 0) return v / d;
    return -(((-v) + d - 1) / d);
}

static void test_forward_53(const int32_t *src, size_t n, int32_t *low,
                            int32_t *high) {
    size_t nl = (n + 1u) / 2u;
    size_t nh = n / 2u;
    size_t i;
    for (i = 0; i < nh; ++i) {
        int64_t e0 = src[2u * i];
        int64_t e1 = (i + 1u < nl) ? src[2u * (i + 1u)] : e0;
        high[i] = (int32_t)((int64_t)src[2u * i + 1u] -
                            test_floor_div_pow2(e0 + e1, 1));
    }
    for (i = 0; i < nl; ++i) {
        int64_t dl = high[i > 0 ? i - 1u : 0u];
        int64_t dr = high[i < nh ? i : nh - 1u];
        low[i] = (int32_t)((int64_t)src[2u * i] +
                           test_floor_div_pow2(dl + dr + 2, 2));
    }
}

static size_t test_ceil_div_pow2_size(size_t v, unsigned shift) {
    while (shift--) v = (v + 1u) / 2u;
    return v;
}

static void test_forward_53_2d(int32_t *data, size_t width, size_t height,
                               unsigned levels) {
    unsigned level;
    for (level = 1; level <= levels; ++level) {
        size_t rw = test_ceil_div_pow2_size(width, level - 1u);
        size_t rh = test_ceil_div_pow2_size(height, level - 1u);
        size_t lw = (rw + 1u) / 2u, hw = rw / 2u;
        size_t lh = (rh + 1u) / 2u, hh = rh / 2u;
        int32_t temp[32], line[8], low[8], high[8];
        size_t x, y;

        memset(temp, 0, sizeof(temp));
        for (x = 0; x < rw; ++x) {
            for (y = 0; y < rh; ++y) line[y] = data[y * width + x];
            test_forward_53(line, rh, low, high);
            for (y = 0; y < lh; ++y) temp[y * rw + x] = low[y];
            for (y = 0; y < hh; ++y) temp[(lh + y) * rw + x] = high[y];
        }
        for (y = 0; y < rh; ++y) {
            test_forward_53(temp + y * rw, rw, low, high);
            for (x = 0; x < lw; ++x) data[y * width + x] = low[x];
            for (x = 0; x < hw; ++x) data[y * width + lw + x] = high[x];
        }
    }
}

static void jph_transforms_roundtrip(void) {
    const int32_t signal[] = {7, -3, 12, 19, -8, 5, 4, -11, 2};
    const int32_t tile_src[20] = {
        5, -1, 7,  9, -4,
        2, 11, 0, -3,  8,
       -6,  4, 3, 12, -9,
        1, -8, 6, 10,  2
    };
    int32_t tile[20];
    int32_t low[5], high[4], recon[9];
    int32_t r[] = {10, -20, 300, -400};
    int32_t g[] = {3, 8, -30, 100};
    int32_t b[] = {-5, 40, 7, -9};
    int32_t y[4], db[4], dr[4];
    int32_t nlt16[] = {-32768, -123, -1, 0, 1, 32767};
    const int32_t nlt16_orig[] = {-32768, -123, -1, 0, 1, 32767};
    int32_t nlt32[] = {INT32_MIN, -1000000, -1, 0, 1, INT32_MAX};
    const int32_t nlt32_orig[] = {INT32_MIN, -1000000, -1, 0, 1, INT32_MAX};
    size_t i;

    test_forward_53(signal, 9, low, high);
    memset(recon, 0, sizeof(recon));
    CHECK(exr_jph_inverse_53_i32(low, 5, high, 4, recon, 9) == EXR_SUCCESS &&
              memcmp(signal, recon, sizeof(signal)) == 0,
          "JPH inverse 5/3 roundtrip");
    memcpy(tile, tile_src, sizeof(tile));
    test_forward_53_2d(tile, 5, 4, 2);
    CHECK(exr_jph_inverse_53_2d_i32(NULL, tile, 5, 4, 2) == EXR_SUCCESS &&
              memcmp(tile, tile_src, sizeof(tile)) == 0,
          "JPH inverse 2D 5/3 roundtrip");

    for (i = 0; i < 4; ++i) {
        y[i] = (int32_t)test_floor_div_pow2((int64_t)r[i] + 2 * (int64_t)g[i] +
                                                (int64_t)b[i],
                                            2);
        db[i] = b[i] - g[i];
        dr[i] = r[i] - g[i];
    }
    CHECK(exr_jph_inverse_rct_i32(y, db, dr, 4) == EXR_SUCCESS,
          "JPH inverse RCT returns success");
    CHECK(memcmp(y, r, sizeof(r)) == 0 && memcmp(db, g, sizeof(g)) == 0 &&
              memcmp(dr, b, sizeof(b)) == 0,
          "JPH inverse RCT roundtrip");
    CHECK(exr_jph_apply_nlt_type3_i32(nlt16, 6, 16) == EXR_SUCCESS &&
              exr_jph_apply_nlt_type3_i32(nlt16, 6, 16) == EXR_SUCCESS &&
              memcmp(nlt16, nlt16_orig, sizeof(nlt16)) == 0,
          "JPH NLT type 3 16-bit involution");
    CHECK(exr_jph_apply_nlt_type3_i32(nlt32, 6, 32) == EXR_SUCCESS &&
              exr_jph_apply_nlt_type3_i32(nlt32, 6, 32) == EXR_SUCCESS &&
              memcmp(nlt32, nlt32_orig, sizeof(nlt32)) == 0,
          "JPH NLT type 3 32-bit involution");
    {
        const int64_t low = INT64_MIN, high = 4;
        int64_t decoded[2];
        CHECK(jph_inverse_53_i64(&low, 1, &high, 1, decoded, 2) == EXR_ERROR_CORRUPT,
              "JPH 64-bit inverse lifting rejects coefficient overflow");
    }
    {
        int32_t pixel = 7;
        CHECK(exr_jph_inverse_53_2d_i32(NULL, &pixel, SIZE_MAX / 2 + 1, 2, 1) ==
                  EXR_ERROR_CORRUPT && pixel == 7,
              "JPH inverse wavelet rejects overflowing plane size before accessing data");
        CHECK(exr_jph_forward_53_2d_i32(NULL, &pixel, SIZE_MAX / 2 + 1, 2, 1) ==
                  EXR_ERROR_CORRUPT && pixel == 7,
              "JPH forward wavelet rejects overflowing plane size before accessing data");
    }
    printf("  ok: HTJ2K/JPH reversible transforms round-trip\n");
}

static void jph_packet_helpers(void) {
    const exr_allocator *a = exr_default_allocator();
    exr_jph_bitreader br;
    exr_jph_ht_forward_reader fr;
    exr_jph_ht_reverse_reader rr;
    exr_jph_mel_reader mr;
    exr_jph_tag_tree tree = {0};
    uint32_t v = 0;
    int has_one = 0;
    const uint8_t bits_a5[] = {0xa5};
    const uint8_t stuffed[] = {0xff, 0x00};
    const uint8_t marker[] = {0xff, 0x90};
    const uint8_t ht_forward[] = {0x0d, 0xff, 0x7f};
    const uint8_t ht_forward_bad[] = {0xff, 0x80};
    const uint8_t ht_reverse[] = {0x12, 0x34};
    const uint8_t ht_reverse_stuffed[] = {0x7f, 0x90};
    const uint8_t ht_reverse_bad[] = {0xff, 0x90};
    const uint8_t mel_term[] = {0x00};
    const uint8_t mel_progress[] = {0xe0};
    const uint8_t mel_stuffed[] = {0xff, 0x8f};
    const uint8_t mel_bad[] = {0xff, 0x90};
    const uint8_t tag_known_zero[] = {0x80};
    const uint8_t tag_value_one[] = {0x40};
    const uint8_t pass_one[] = {0x00};
    const uint8_t pass_two[] = {0x80};
    const uint8_t pass_three[] = {0xc0};
    const uint8_t pass_four[] = {0xd0};
    const uint8_t len_one[] = {0x50};
    const uint8_t len_two[] = {0x68};
    const uint8_t len_three[] = {0x79};
    const uint8_t len_extended[] = {0xd4};
    const uint8_t len_placeholder[] = {0x28};
    const uint8_t len_bad_cleanup[] = {0x10};
    uint32_t raw = 0, active = 0, groups = 0, lengths[2] = {0, 0};

    {
        const uint8_t data[] = {0xff, 0, 1};
        uint64_t words[3] = {UINT64_MAX, UINT64_MAX, UINT64_MAX};
        JphMagSgn packed = jph_forward_bits_make(words, 3, data, sizeof(data), 0);
        JphFrwd64 lazy = jph_frwd64_make(data, sizeof(data), 0);
        CHECK(packed.real_bits == 23 && jph_magsgn_fetch64(&packed) == 0x80ffu &&
                  jph_frwd64_fetch64(&lazy, 0) == 0x80ffu,
              "JPH forward readers agree on stuffing and zero-filled lookahead");
        packed = jph_forward_bits_make(words, 3, data, sizeof(data), 0xff);
        jph_magsgn_advance(&packed, 23);
        CHECK(jph_magsgn_fetch64(&packed) == UINT64_MAX,
              "JPH MagSgn lookahead fills with ones after the segment");
    }

    {
        const uint8_t data[] = {0x70, 0};
        JphVlcRev reverse = jph_vlc_rev_make(data, sizeof(data), sizeof(data), 0);
        CHECK(jph_vlc_rev_fetch(&reverse) == 7u && reverse.pos == 0 &&
                  jph_vlc_rev_advance(&reverse, 3) == 0,
              "JPH reverse reader handles a trailer-only cleanup span");
    }

#ifdef EXR_X86
    if (exr_cpu_caps() & EXR_SIMD_AVX2) {
        const uint8_t data[] = {
            0x12, 0x7f, 0x90, 0x34, 0x7f, 0xb0, 0x56, 0x78,
            0x7f, 0xd0, 0x9a, 0x7f, 0xf0, 0xbc, 0x7f, 0xe0
        };
        int same = 1;
        for (size_t size = 13; size <= sizeof(data); ++size) {
            JphVlcRev scalar = jph_mrp_rev_make(data, size, 0);
            JphVlcRev avx2 = jph_mrp_rev_make(data, size, 1);
            for (unsigned i = 0; i < 15; ++i) {
                uint32_t expected = jph_mrp_rev_fetch(&scalar);
                same &= jph_mrp_rev_fetch(&avx2) == expected;
                jph_vlc_rev_advance(&scalar, 11);
                jph_vlc_rev_advance(&avx2, 11);
            }
        }
        CHECK(same, "JPH reverse reader AVX2 matches scalar at all alignments");
    }
#endif

    {
        uint8_t bytes[2] = {0, 0xa5};
        JphWriter writer = jph_writer_make(bytes, 1);
        JphPacketBits bits = {0};
        exr_result rc = EXR_SUCCESS;
        for (int i = 0; i < 8 && rc == EXR_SUCCESS; ++i)
            rc = jph_packet_put_bit(&writer, &bits, 1);
        CHECK(rc == EXR_SUCCESS && bytes[0] == 0xff &&
                  jph_packet_writer_finish(&writer, &bits) == EXR_ERROR_CORRUPT &&
                  writer.pos == 1 && bytes[1] == 0xa5,
              "JPH packet writer checks space for trailing stuffing");
    }

    br = exr_jph_bitreader_make(bits_a5, sizeof(bits_a5));
    CHECK(exr_jph_bitreader_read(&br, 4, &v) == EXR_SUCCESS && v == 0xau,
          "JPH packet bitreader high nibble");
    CHECK(exr_jph_bitreader_read(&br, 4, &v) == EXR_SUCCESS && v == 0x5u,
          "JPH packet bitreader low nibble");

    br = exr_jph_bitreader_make(stuffed, sizeof(stuffed));
    CHECK(exr_jph_bitreader_read(&br, 15, &v) == EXR_SUCCESS && v == 0x7f80u,
          "JPH packet bitreader byte stuffing");
    br = exr_jph_bitreader_make(marker, sizeof(marker));
    CHECK(exr_jph_bitreader_read(&br, 9, &v) == EXR_ERROR_CORRUPT,
          "JPH packet bitreader marker guard");

    fr = exr_jph_ht_forward_make(ht_forward, sizeof(ht_forward), 0xff);
    CHECK(exr_jph_ht_forward_read(&fr, 4, &v) == EXR_SUCCESS && v == 0xdu,
          "JPH HT forward reader low nibble first");
    CHECK(exr_jph_ht_forward_read(&fr, 4, &v) == EXR_SUCCESS && v == 0,
          "JPH HT forward reader high nibble second");
    CHECK(exr_jph_ht_forward_read(&fr, 15, &v) == EXR_SUCCESS && v == 0x7fffu,
          "JPH HT forward reader byte unstuffing");
    fr = exr_jph_ht_forward_make(ht_forward_bad, sizeof(ht_forward_bad), 0);
    CHECK(exr_jph_ht_forward_read(&fr, 9, &v) == EXR_ERROR_CORRUPT,
          "JPH HT forward reader rejects stuffed high bit");

    rr = exr_jph_ht_reverse_make(ht_reverse, sizeof(ht_reverse), 0, 0);
    CHECK(exr_jph_ht_reverse_read(&rr, 8, &v) == EXR_SUCCESS && v == 0x34u,
          "JPH HT reverse reader starts at end");
    CHECK(exr_jph_ht_reverse_read(&rr, 8, &v) == EXR_SUCCESS && v == 0x12u,
          "JPH HT reverse reader moves backward");
    rr = exr_jph_ht_reverse_make(ht_reverse_stuffed,
                            sizeof(ht_reverse_stuffed), 0, 0);
    CHECK(exr_jph_ht_reverse_read(&rr, 15, &v) == EXR_SUCCESS &&
              v == 0x7f90u,
          "JPH HT reverse reader byte unstuffing");
    rr = exr_jph_ht_reverse_make(ht_reverse_bad, sizeof(ht_reverse_bad), 0, 0);
    CHECK(exr_jph_ht_reverse_read(&rr, 15, &v) == EXR_ERROR_CORRUPT,
          "JPH HT reverse reader rejects stuffed high bit");

    mr = exr_jph_mel_make(mel_term, sizeof(mel_term));
    CHECK(exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              v == 0 && has_one == 1,
          "JPH MEL terminating zero run");
    mr = exr_jph_mel_make(mel_progress, sizeof(mel_progress));
    CHECK(exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              v == 0 && has_one == 0 &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              v == 0 && has_one == 0 &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              v == 0 && has_one == 0 &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              v == 1 && has_one == 1,
          "JPH MEL state progression");
    mr = exr_jph_mel_make(mel_stuffed, sizeof(mel_stuffed));
    CHECK(exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS,
          "JPH MEL accepts 0x8f stuffed byte");
    mr = exr_jph_mel_make(mel_bad, sizeof(mel_bad));
    CHECK(exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_SUCCESS &&
              exr_jph_mel_get_run(&mr, &v, &has_one) == EXR_ERROR_CORRUPT,
          "JPH MEL rejects overlarge stuffed byte");

    CHECK(exr_jph_tag_tree_init(a, &tree, 1, 1) == EXR_SUCCESS,
          "JPH tag tree init 1x1");
    br = exr_jph_bitreader_make(tag_known_zero, sizeof(tag_known_zero));
    CHECK(exr_jph_tag_tree_decode(&tree, &br, 0, 0, 1, &v) == EXR_SUCCESS &&
              v == 0,
          "JPH tag tree value zero");
    exr_jph_tag_tree_free(a, &tree);

    CHECK(exr_jph_tag_tree_init(a, &tree, 1, 1) == EXR_SUCCESS,
          "JPH tag tree init 1x1 second");
    br = exr_jph_bitreader_make(tag_value_one, sizeof(tag_value_one));
    CHECK(exr_jph_tag_tree_decode(&tree, &br, 0, 0, 2, &v) == EXR_SUCCESS &&
              v == 1,
          "JPH tag tree value one");
    exr_jph_tag_tree_free(a, &tree);

    br = exr_jph_bitreader_make(pass_one, sizeof(pass_one));
    CHECK(exr_jph_packet_read_pass_count(&br, &raw, &active, &groups) ==
              EXR_SUCCESS &&
              raw == 1 && active == 1 && groups == 0,
          "JPH packet one pass");
    br = exr_jph_bitreader_make(pass_two, sizeof(pass_two));
    CHECK(exr_jph_packet_read_pass_count(&br, &raw, &active, &groups) ==
              EXR_SUCCESS &&
              raw == 2 && active == 2 && groups == 0,
          "JPH packet two passes");
    br = exr_jph_bitreader_make(pass_three, sizeof(pass_three));
    CHECK(exr_jph_packet_read_pass_count(&br, &raw, &active, &groups) ==
              EXR_SUCCESS &&
              raw == 3 && active == 3 && groups == 0,
          "JPH packet three passes");
    br = exr_jph_bitreader_make(pass_four, sizeof(pass_four));
    CHECK(exr_jph_packet_read_pass_count(&br, &raw, &active, &groups) ==
              EXR_SUCCESS &&
              raw == 4 && active == 1 && groups == 1,
          "JPH packet placeholder pass group");

    br = exr_jph_bitreader_make(len_one, sizeof(len_one));
    CHECK(exr_jph_packet_read_pass_lengths(&br, 1, 0, lengths) ==
              EXR_SUCCESS &&
              lengths[0] == 5 && lengths[1] == 0,
          "JPH packet one pass length");
    br = exr_jph_bitreader_make(len_two, sizeof(len_two));
    CHECK(exr_jph_packet_read_pass_lengths(&br, 2, 0, lengths) ==
              EXR_SUCCESS &&
              lengths[0] == 6 && lengths[1] == 4,
          "JPH packet two pass lengths");
    br = exr_jph_bitreader_make(len_three, sizeof(len_three));
    CHECK(exr_jph_packet_read_pass_lengths(&br, 3, 0, lengths) ==
              EXR_SUCCESS &&
              lengths[0] == 7 && lengths[1] == 9,
          "JPH packet three pass lengths");
    br = exr_jph_bitreader_make(len_extended, sizeof(len_extended));
    CHECK(exr_jph_packet_read_pass_lengths(&br, 1, 0, lengths) ==
              EXR_SUCCESS &&
              lengths[0] == 20 && lengths[1] == 0,
          "JPH packet extended Lblock length");
    br = exr_jph_bitreader_make(len_placeholder, sizeof(len_placeholder));
    CHECK(exr_jph_packet_read_pass_lengths(&br, 1, 1, lengths) ==
              EXR_SUCCESS &&
              lengths[0] == 5 && lengths[1] == 0,
          "JPH packet placeholder length bits");
    br = exr_jph_bitreader_make(len_bad_cleanup, sizeof(len_bad_cleanup));
    CHECK(exr_jph_packet_read_pass_lengths(&br, 1, 0, lengths) ==
              EXR_ERROR_CORRUPT,
          "JPH packet rejects short cleanup segment");
    printf("  ok: HTJ2K/JPH packet bitreader and tag tree\n");
}

static void jph_decode_block64_bounds(void) {
    enum { width = 5, height = 3, stride = 8 };
    const int32_t coefficients[width * height] = {
        0, -1, 2, 3, -4,
        16, -32, 0, 128, -256,
        9, 0, -7, 0, 512
    };
    const exr_jph_enc_record record = {.width = width, .height = height, .kmax = 15};
    JphCodeblockSeg segment = {.width = width, .height = height, .active_passes = 1};
    uint8_t coded[512];
    size_t coded_size = 0;
    exr_result rc = exr_jph_encode_one_block_i32(&record, coefficients, width * height, coded, sizeof(coded),
        &segment.missing_msbs, &segment.length0, &coded_size);
    CHECK(rc == EXR_SUCCESS && coded_size > 0, "JPH encode an odd-sized cleanup block");
    if (rc != EXR_SUCCESS || coded_size == 0) return;

    const exr_allocator *a = exr_default_allocator();
    const JphHtTables *tables = jph_ht_tables();
    int64_t out[(height - 1) * stride + width];
    const size_t count = sizeof(out) / sizeof(out[0]);
    for (size_t i = 0; i < count; ++i) out[i] = 123456;
    rc = jph_decode_block64_cleanup(&segment, coded, coded_size, tables,
        out, count - 1, stride, record.kmax, a, NULL);
    CHECK(rc == EXR_ERROR_CORRUPT && out[0] == 123456 && out[count - 1] == 123456,
          "JPH 64-bit block rejects a short destination before writing");

    rc = jph_decode_block64_cleanup(&segment, coded, coded_size, tables,
        out, count, stride, record.kmax, a, NULL);
    int same = rc == EXR_SUCCESS;
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x)
            same &= out[y * stride + x] == coefficients[y * width + x];
        if (y + 1 < height) {
            for (size_t x = width; x < stride; ++x) same &= out[y * stride + x] == 123456;
        }
    }
    CHECK(same, "JPH 64-bit block decodes into an exact strided destination");

    uint16_t sigma[48] = {0};
    for (size_t row = 0; row < 2; ++row) {
        for (size_t x = 0; x < 8; x += 2) sigma[row * 16 + x] = 0xf0;
        sigma[row * 16 + 8] = 0x30;
    }
    uint16_t scalar_sigma[48];
    memcpy(scalar_sigma, sigma, sizeof(sigma));
    rc = jph_build_sigma_map(scalar_sigma, 48, 16, 8, 9, 3, 0);
    CHECK(rc == EXR_SUCCESS && scalar_sigma[0] == UINT16_MAX &&
              scalar_sigma[1] == UINT16_MAX && scalar_sigma[2] == 0xf &&
              scalar_sigma[3] == 0 && scalar_sigma[8] == 0,
          "JPH significance map handles odd-width and trailing rows");
#ifdef EXR_X86
    if (exr_cpu_caps() & EXR_SIMD_AVX2) {
        rc = jph_build_sigma_map(sigma, 48, 16, 8, 9, 3, 1);
        CHECK(rc == EXR_SUCCESS && memcmp(scalar_sigma, sigma, 4 * sizeof(uint16_t)) == 0,
              "JPH significance map AVX2 matches the scalar odd-width tail");
    }
#endif
}

static void jph_decode_block32_refinement(void) {
    enum { width = 5, height = 5, count = width * height };
    int32_t coefficients[count];
    for (size_t i = 0; i < count; ++i)
        coefficients[i] = (i % 3 == 0) ? -(int32_t)(i + 1) : 0;

    const exr_allocator *a = exr_default_allocator();
    const JphHtTables *tables = jph_ht_tables();
    for (uint32_t kmax = 12; kmax <= 19; kmax += 7) {
        exr_jph_enc_record record = {.width = width, .height = height, .kmax = kmax};
        JphCodeblockSeg segment = {.width = width, .height = height, .active_passes = 3};
        uint8_t code[512];
        size_t coded_size = 0;
        exr_result rc = exr_jph_encode_one_block_i32(&record, coefficients, count, code,
            sizeof(code) - 1u, &segment.missing_msbs, &segment.length0, &coded_size);
        CHECK(rc == EXR_SUCCESS && coded_size > 0, "JPH encodes the cleanup for a partial refinement row");
        if (rc != EXR_SUCCESS || !coded_size) continue;

        /* Refinement contributes only bits below the integer coefficient's
         * normalization shift in this synthetic cleanup stream. */
        code[coded_size++] = 0x55;
        segment.length1 = 1;
        int32_t scalar[count];
        rc = jph_decode_block_coefficients(&segment, code, coded_size, tables,
            NULL, scalar, count, width, kmax, a, NULL, 0);
        CHECK(rc == EXR_SUCCESS && memcmp(scalar, coefficients, sizeof(scalar)) == 0,
              "JPH 32-bit refinement preserves the integer coefficients");
#ifdef EXR_X86
        if (exr_cpu_caps() & EXR_SIMD_AVX2) {
            int32_t vector[count];
            rc = jph_decode_block_coefficients(&segment, code, coded_size, tables,
                NULL, vector, count, width, kmax, a, NULL, 1);
            CHECK(rc == EXR_SUCCESS && memcmp(vector, scalar, sizeof(vector)) == 0,
                  "JPH AVX2 refinement matches scalar on the partial row");
        }
#endif
    }
}

/* fpnge PSHUFB literal encoder: SIMD output must equal scalar, and both must
 * round-trip through the inflater. */
static void fpnge_check(void) {
    const exr_allocator *a = exr_default_allocator();
    static const size_t sizes[] = {0, 1, 16, 17, 1000, 50000};
    size_t s;
    for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        size_t n = sizes[s], i;
        uint8_t *src = (uint8_t *)malloc(n ? n : 1);
        uint8_t *c0 = NULL, *c1 = NULL, *dec = NULL;
        size_t l0 = 0, l1 = 0, got = 0;
        unsigned rng = 1234567u;
        for (i = 0; i < n; ++i) {
            rng = rng * 1664525u + 1013904223u;
            src[i] = (uint8_t)((i % 40 < 6) ? (rng >> 9) : (i / 11));
        }
        exr_out_buf o0 = {0}, o1 = {0};
        int ok0 = EXR_OK(exr_fpnge_deflate(a, src, n, &o0, 0));
        int ok1 = EXR_OK(exr_fpnge_deflate(a, src, n, &o1, 1));
        c0 = o0.data; l0 = o0.size;
        c1 = o1.data; l1 = o1.size;
        if (ok0 && ok1) {
            CHECK(l0 == l1 && (l0 == 0 || memcmp(c0, c1, l0) == 0),
                  "fpnge simd==scalar");
            dec = (uint8_t *)malloc(n ? n : 1);
            CHECK(EXR_OK(exr_inflate_zlib(c1, l1, dec, n, &got)) && got == n &&
                      (n == 0 || memcmp(src, dec, n) == 0),
                  "fpnge round-trip");
        } else {
            g_fail++;
        }
        free(src);
        free(c0);
        free(c1);
        free(dec);
    }
    printf("  ok: fpnge PSHUFB encoder (scalar==simd, round-trip)\n");

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
    /* SSE4.1 and AVX2 lookup kernels must match the scalar reference exactly. */
    {
        size_t n = 100000, i;
        uint8_t *buf = (uint8_t *)malloc(n);
        uint8_t *ns = (uint8_t *)malloc(n), *ls = (uint8_t *)malloc(n),
                *hs = (uint8_t *)malloc(n);
        uint8_t *nx = (uint8_t *)malloc(n), *lx = (uint8_t *)malloc(n),
                *hx = (uint8_t *)malloc(n);
        uint64_t freqs[286];
        exr_fpnge_table tbl;
        unsigned rng = 42;
        uint32_t caps = exr_simd_capabilities();
        memset(freqs, 0, sizeof(freqs));
        for (i = 0; i < n; ++i) {
            rng = rng * 1664525u + 1013904223u;
            buf[i] = (uint8_t)(rng >> 8);
            freqs[buf[i]]++;
        }
        if (exr_fpnge_build_table(exr_default_allocator(), freqs, &tbl)) {
            exr_fpnge_lookup_scalar(&tbl, buf, n, ns, ls, hs);
            if (caps & EXR_SIMD_SSE41) {
                exr_fpnge_lookup_sse41(&tbl, buf, n, nx, lx, hx);
                CHECK(!memcmp(ns, nx, n) && !memcmp(ls, lx, n) && !memcmp(hs, hx, n),
                      "fpnge sse4.1 lookup == scalar");
            }
            if (caps & EXR_SIMD_AVX2) {
                exr_fpnge_lookup_avx2(&tbl, buf, n, nx, lx, hx);
                CHECK(!memcmp(ns, nx, n) && !memcmp(ls, lx, n) && !memcmp(hs, hx, n),
                      "fpnge avx2 lookup == scalar");
            }
            printf("  ok: fpnge lookup kernels match scalar\n");
        }
        free(buf); free(ns); free(ls); free(hs); free(nx); free(lx); free(hx);
    }
#endif
}

/* ============================================================================
 * B44 perceptual-table correctness (runtime tables == libm reference)
 * ========================================================================== */

static float b44t_h2f(uint16_t h) {
    union { uint32_t i; float f; } u;
    int s = (h >> 15) & 1, e = (h >> 10) & 0x1f, m = h & 0x3ff;
    if (e == 0) {
        if (m == 0) { u.i = (uint32_t)s << 31; return u.f; }
        { float f = (float)m / 1024.0f * (1.0f / 16384.0f); return s ? -f : f; }
    } else if (e == 31) {
        u.i = ((uint32_t)s << 31) | 0x7f800000u | ((uint32_t)m << 13); return u.f;
    }
    u.i = ((uint32_t)s << 31) | ((uint32_t)(e + 112) << 23) | ((uint32_t)m << 13);
    return u.f;
}
static uint16_t b44t_f2h(float f) {
    union { uint32_t i; float f; } u; int s, e, m;
    u.f = f; s = (int)((u.i >> 31) & 1); e = (int)((u.i >> 23) & 0xff);
    m = (int)(u.i & 0x7fffff);
    if (e == 0) return (uint16_t)(s << 15);
    if (e == 255) return (uint16_t)((s << 15) | 0x7c00 | (m >> 13));
    if (e < 113) { if (e < 103) return (uint16_t)(s << 15);
        m = (m | 0x800000) >> (114 - e); return (uint16_t)((s << 15) | (m >> 13)); }
    if (e > 142) return (uint16_t)((s << 15) | 0x7c00);
    return (uint16_t)((s << 15) | ((e - 112) << 10) | (m >> 13));
}

/* The B44 tables are now computed at runtime with a freestanding exp/log. Verify
 * they reproduce the libm-built tables bit-for-bit over the whole half domain. */
static void b44_table_check(void) {
    const uint16_t *exp_t = NULL, *log_t = NULL;
    int i, exp_mis = 0, log_mis = 0;
    exr_b44_debug_tables(&exp_t, &log_t);
    for (i = 0; i < 65536; ++i) {
        uint16_t x = (uint16_t)i, ref;
        if ((x & 0x7c00) == 0x7c00) ref = 0;
        else if (x >= 0x558c && x < 0x8000) ref = 0x7bff;
        else ref = b44t_f2h((float)exp((double)b44t_h2f(x) / 8.0));
        if (ref != exp_t[i]) exp_mis++;
        if ((x & 0x7c00) == 0x7c00) ref = 0;
        else if (x > 0x8000) ref = 0;
        else { float ff = b44t_h2f(x); ref = (ff <= 0.0f) ? 0
                   : b44t_f2h((float)(8.0 * log((double)ff))); }
        if (ref != log_t[i]) log_mis++;
    }
    CHECK(exp_mis == 0, "B44 exp table matches libm reference");
    CHECK(log_mis == 0, "B44 log table matches libm reference");
    if (!exp_mis && !log_mis)
        printf("  ok: B44 runtime tables == libm reference (131072 entries)\n");
    else
        printf("  FAIL: B44 table mismatches exp=%d log=%d\n", exp_mis, log_mis);
}

/* ============================================================================
 * Streaming block API tests
 * ========================================================================== */

/* Decode a part block-by-block, reassemble per channel, and compare to a full
 * read. Assumes x/y sampling == 1 (true for the corpus). Only level-0 blocks
 * are reconstructed (read_part materializes level 0). */
static void stream_decode_check(const char *path, exr_compression comp,
                                int tiled, exr_tile_level_mode lvl,
                                const char *name) {
    exr_image src;
    void *buf = NULL;
    size_t sz = 0;
    exr_reader *r = NULL;
    exr_part ref;
    const exr_header *h;
    uint32_t nb = 0, i;
    int c, ok = 1, xmin, ymin, fullw;
    uint8_t **recon = NULL;
    exr_result rc;

    memset(&src, 0, sizeof(src));
    memset(&ref, 0, sizeof(ref));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (stream decode %s)\n", path, name);
        return;
    }
    if (tiled) {
        src.parts[0].header.tiled = 1;
        src.parts[0].header.part_type = EXR_PART_TILED;
        src.parts[0].header.tile_x_size = 64;
        src.parts[0].header.tile_y_size = 64;
        src.parts[0].header.level_mode = lvl;
        src.parts[0].header.rounding_mode = EXR_TILE_ROUND_DOWN;
    }
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, comp);
    exr_image_free(&src);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: save (stream decode %s)\n", name);
        return;
    }
    if (!EXR_OK(exr_reader_open_memory(buf, sz, NULL, &r)) ||
        !EXR_OK(exr_reader_read_part(r, 0, &ref))) {
        g_fail++;
        printf("  FAIL: open/read (stream decode %s)\n", name);
        if (r) exr_reader_close(r);
        free(buf);
        return;
    }
    h = exr_reader_part_header(r, 0);
    xmin = h->data_window.min_x;
    ymin = h->data_window.min_y;
    fullw = ref.width;

    recon = (uint8_t **)calloc((size_t)h->num_channels, sizeof(uint8_t *));
    for (c = 0; c < h->num_channels; ++c) {
        size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
        recon[c] = (uint8_t *)calloc((size_t)ref.width * ref.height, ps);
    }

    if (!EXR_OK(exr_reader_num_blocks(r, 0, &nb))) ok = 0;
    for (i = 0; ok && i < nb; ++i) {
        exr_block_info bi;
        void *dst;
        uint8_t *tmp;
        if (!EXR_OK(exr_reader_block_info(r, 0, i, &bi))) { ok = 0; break; }
        if (bi.level_x != 0 || bi.level_y != 0) continue; /* level 0 only */
        dst = malloc(bi.uncompressed_size ? bi.uncompressed_size : 1);
        if (!EXR_OK(exr_reader_decode_block(r, 0, i, dst, bi.uncompressed_size))) {
            free(dst);
            ok = 0;
            break;
        }
        tmp = (uint8_t *)malloc((size_t)bi.width * bi.height * 4 + 1);
        for (c = 0; c < h->num_channels; ++c) {
            size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
            int row0 = bi.y0 - ymin, col0 = bi.x0 - xmin, rr;
            if (!EXR_OK(exr_block_extract_channel(h, &bi, dst,
                                                  bi.uncompressed_size, c, tmp,
                                                  (size_t)bi.width * bi.height * 4 + 1))) {
                ok = 0;
                break;
            }
            for (rr = 0; rr < bi.height; ++rr)
                memcpy(recon[c] + ((size_t)(row0 + rr) * fullw + col0) * ps,
                       tmp + (size_t)rr * bi.width * ps, (size_t)bi.width * ps);
        }
        free(tmp);
        free(dst);
    }
    if (ok)
        for (c = 0; c < h->num_channels; ++c) {
            size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
            if (memcmp(recon[c], ref.images[c],
                       (size_t)ref.width * ref.height * ps) != 0)
                ok = 0;
        }
    CHECK(ok, name);
    if (ok) printf("  ok: stream decode %s (%u blocks)\n", name, nb);

    for (c = 0; c < h->num_channels; ++c) free(recon[c]);
    free(recon);
    exr_part_free(NULL, &ref);
    exr_reader_close(r);
    free(buf);
}

/* Encode a part block-by-block via the streaming writer, reload, compare. */
static void stream_encode_check(const char *path, exr_compression comp,
                                int tiled, const char *name) {
    exr_image src, back;
    exr_writer *w = NULL;
    const char *tmp = "build/_stream_enc.exr";
    const exr_header *h;
    int c, ok = 1;

    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (stream encode %s)\n", path, name);
        return;
    }
    if (tiled) {
        src.parts[0].header.tiled = 1;
        src.parts[0].header.part_type = EXR_PART_TILED;
        src.parts[0].header.tile_x_size = 64;
        src.parts[0].header.tile_y_size = 64;
        src.parts[0].header.level_mode = EXR_TILE_ONE_LEVEL;
        src.parts[0].header.rounding_mode = EXR_TILE_ROUND_DOWN;
    }
    h = &src.parts[0].header;
    if (!EXR_OK(exr_writer_create(NULL, &w)) ||
        !EXR_OK(exr_writer_add_part(w, h, NULL)) ||
        !EXR_OK(exr_writer_begin_stream_file(w, tmp, comp))) {
        g_fail++;
        printf("  FAIL: begin (stream encode %s)\n", name);
        if (w) exr_writer_destroy(w);
        exr_image_free(&src);
        return;
    }

    if (tiled) {
        int W = src.parts[0].width, H = src.parts[0].height;
        int tsx = 64, tsy = 64;
        int nxt = (W + tsx - 1) / tsx, nyt = (H + tsy - 1) / tsy, txi, tyi;
        exr_const_buffer *cd = (exr_const_buffer *)malloc((size_t)h->num_channels * sizeof(*cd));
        uint8_t **tb = (uint8_t **)malloc((size_t)h->num_channels * sizeof(void *));
        for (tyi = 0; ok && tyi < nyt; ++tyi)
            for (txi = 0; ok && txi < nxt; ++txi) {
                int x0 = txi * tsx, y0 = tyi * tsy;
                int tw = (tsx < W - x0) ? tsx : (W - x0);
                int th = (tsy < H - y0) ? tsy : (H - y0), rr;
                for (c = 0; c < h->num_channels; ++c) {
                    size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
                    tb[c] = (uint8_t *)malloc((size_t)tw * th * ps);
                    for (rr = 0; rr < th; ++rr)
                        memcpy(tb[c] + (size_t)rr * tw * ps,
                               (uint8_t *)src.parts[0].images[c] +
                                   ((size_t)(y0 + rr) * W + x0) * ps,
                               (size_t)tw * ps);
                    cd[c].data = tb[c];
                    cd[c].size = (size_t)tw * th * ps;
                }
                if (!EXR_OK(exr_writer_write_tile(w, 0, txi, tyi, 0, 0,
                                                  cd, (size_t)h->num_channels)))
                    ok = 0;
                for (c = 0; c < h->num_channels; ++c) free(tb[c]);
            }
        free(cd);
        free(tb);
    } else {
        int W = src.parts[0].width;
        int ymin = h->data_window.min_y, ymax = h->data_window.max_y;
        int lpb = exr_lines_per_block(comp), y0;
        exr_const_buffer *cd = (exr_const_buffer *)malloc((size_t)h->num_channels * sizeof(*cd));
        for (y0 = ymin; ok && y0 <= ymax; y0 += lpb) {
            for (c = 0; c < h->num_channels; ++c) {
                size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
                int nl = lpb < ymax - y0 + 1 ? lpb : ymax - y0 + 1;
                cd[c].data = (uint8_t *)src.parts[0].images[c] +
                             (size_t)(y0 - ymin) * W * ps;
                cd[c].size = (size_t)nl * W * ps;
            }
            if (!EXR_OK(exr_writer_write_scanline_block(w, 0, y0,
                                                        cd, (size_t)h->num_channels)))
                ok = 0;
        }
        free(cd);
    }

    if (ok && !EXR_OK(exr_writer_end_stream(w))) ok = 0;
    exr_writer_destroy(w);
    if (ok && !EXR_OK(exr_load_from_file(tmp, NULL, &back))) ok = 0;
    if (ok) CHECK(images_equal(&src, &back), name);
    else CHECK(0, name);
    if (ok) printf("  ok: stream encode %s\n", name);
    exr_image_free(&src);
    exr_image_free(&back);
}

/* Closed-loop check of streaming-encode tile ordering across all levels:
 * read every tile of a serialize-written mip/ripmap file, re-stream them via
 * exr_writer_write_tile, then verify the result decodes block-for-block
 * identically. Exercises w_tile_index / w_chunk_count for every level mode.
 * Assumes x/y sampling == 1. */
static void stream_tiled_levels_check(const char *path, exr_tile_level_mode lvl,
                                      const char *name) {
    exr_image src;
    void *buf = NULL;
    size_t sz = 0;
    exr_reader *R = NULL, *S = NULL;
    exr_writer *w = NULL;
    const char *tmp = "build/_stream_lvl.exr";
    const exr_header *h;
    exr_block_info *bis = NULL;
    uint8_t ***chan = NULL;
    uint32_t nb = 0, ns = 0, i;
    int c, nch, ok = 1;
    exr_result rc;

    memset(&src, 0, sizeof(src));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (stream levels %s)\n", path, name);
        return;
    }
    src.parts[0].header.tiled = 1;
    src.parts[0].header.part_type = EXR_PART_TILED;
    src.parts[0].header.tile_x_size = 32;
    src.parts[0].header.tile_y_size = 32;
    src.parts[0].header.level_mode = lvl;
    src.parts[0].header.rounding_mode = EXR_TILE_ROUND_DOWN;
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_ZIP);
    exr_image_free(&src);
    if (!EXR_OK(rc)) { g_fail++; printf("  FAIL: save (stream levels %s)\n", name); return; }

    if (!EXR_OK(exr_reader_open_memory(buf, sz, NULL, &R)) ||
        !EXR_OK(exr_reader_num_blocks(R, 0, &nb))) {
        g_fail++; printf("  FAIL: open (stream levels %s)\n", name);
        if (R) exr_reader_close(R);
        free(buf); return;
    }
    h = exr_reader_part_header(R, 0);
    nch = h->num_channels;
    bis = (exr_block_info *)calloc(nb ? nb : 1, sizeof(exr_block_info));
    chan = (uint8_t ***)calloc(nb ? nb : 1, sizeof(uint8_t **));

    /* gather every tile's per-channel planar data */
    for (i = 0; ok && i < nb; ++i) {
        void *blk;
        if (!EXR_OK(exr_reader_block_info(R, 0, i, &bis[i]))) { ok = 0; break; }
        blk = malloc(bis[i].uncompressed_size ? bis[i].uncompressed_size : 1);
        if (!EXR_OK(exr_reader_decode_block(R, 0, i, blk, bis[i].uncompressed_size))) {
            free(blk); ok = 0; break;
        }
        chan[i] = (uint8_t **)calloc(nch ? (size_t)nch : 1, sizeof(uint8_t *));
        for (c = 0; c < nch; ++c) {
            size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
            chan[i][c] = (uint8_t *)malloc((size_t)bis[i].width * bis[i].height * ps);
            if (!EXR_OK(exr_block_extract_channel(h, &bis[i], blk,
                                                  bis[i].uncompressed_size, c,
                                                  chan[i][c],
                                                  (size_t)bis[i].width *
                                                      bis[i].height * ps)))
                ok = 0;
        }
        free(blk);
    }

    /* re-stream every tile */
    if (ok && EXR_OK(exr_writer_create(NULL, &w)) &&
        EXR_OK(exr_writer_add_part(w, h, NULL)) &&
        EXR_OK(exr_writer_begin_stream_file(w, tmp, EXR_COMPRESSION_ZIP))) {
        for (i = 0; ok && i < nb; ++i) {
            exr_const_buffer *cb = (exr_const_buffer *)calloc((size_t)nch,
                                                               sizeof(*cb));
            for (c = 0; c < nch; ++c) {
                size_t ps = h->channels[c].pixel_type == EXR_PIXEL_HALF ? 2u : 4u;
                cb[c].data = chan[i][c];
                cb[c].size = (size_t)bis[i].width * bis[i].height * ps;
            }
            if (!EXR_OK(exr_writer_write_tile(w, 0, bis[i].tile_x, bis[i].tile_y,
                                              bis[i].level_x, bis[i].level_y,
                                              cb, (size_t)nch)))
                ok = 0;
            free(cb);
        }
        if (ok && !EXR_OK(exr_writer_end_stream(w))) ok = 0;
        exr_writer_destroy(w);
    } else {
        ok = 0;
        if (w) exr_writer_destroy(w);
    }

    /* verify the streamed file decodes block-for-block identically */
    if (ok) {
        /* reopen from file via a fresh reader */
        {
            void *fb = NULL;
            size_t fsz = 0;
            FILE *fp = fopen(tmp, "rb");
            if (fp) {
                fseek(fp, 0, SEEK_END); fsz = (size_t)ftell(fp); fseek(fp, 0, SEEK_SET);
                fb = malloc(fsz ? fsz : 1);
                if (fb && fread(fb, 1, fsz, fp) != fsz) ok = 0;
                fclose(fp);
            } else ok = 0;
            if (ok && EXR_OK(exr_reader_open_memory(fb, fsz, NULL, &S)) &&
                EXR_OK(exr_reader_num_blocks(S, 0, &ns)) && ns == nb) {
                for (i = 0; ok && i < nb; ++i) {
                    exr_block_info bs;
                    void *ds, *dr;
                    if (!EXR_OK(exr_reader_block_info(S, 0, i, &bs))) { ok = 0; break; }
                    if (bs.uncompressed_size != bis[i].uncompressed_size) { ok = 0; break; }
                    ds = malloc(bs.uncompressed_size ? bs.uncompressed_size : 1);
                    dr = malloc(bis[i].uncompressed_size ? bis[i].uncompressed_size : 1);
                    if (!EXR_OK(exr_reader_decode_block(S, 0, i, ds, bs.uncompressed_size)) ||
                        !EXR_OK(exr_reader_decode_block(R, 0, i, dr, bis[i].uncompressed_size)) ||
                        memcmp(ds, dr, bs.uncompressed_size) != 0)
                        ok = 0;
                    free(ds); free(dr);
                }
            } else ok = 0;
            if (S) exr_reader_close(S);
            free(fb);
        }
    }

    CHECK(ok, name);
    if (ok) printf("  ok: stream tiled levels %s (%u blocks)\n", name, nb);

    for (i = 0; i < nb; ++i)
        if (chan && chan[i]) {
            for (c = 0; c < nch; ++c) free(chan[i][c]);
            free(chan[i]);
        }
    free(chan);
    free(bis);
    exr_reader_close(R);
    free(buf);
}

/* Regression: a deep-tiled file with a non-monotonic (attacker-controlled)
 * per-pixel offset table must be rejected, not crash with a heap OOB. Builds a
 * tiny deep-tiled image, saves it uncompressed (so the offset table is stored
 * verbatim), corrupts the cumulative table to be decreasing, and reloads. */
static void deep_tiled_oob_rejects(void) {
    exr_channel ch;
    exr_part part;
    exr_image img, back;
    int32_t counts[4] = {1, 1, 1, 1};
    float samples[4] = {1.0f, 2.0f, 3.0f, 4.0f};
    void *zimg[1];
    void *buf = NULL;
    size_t sz = 0, i;
    uint8_t pat[16], rep[16];
    int found = 0;
    exr_result rc;

    memset(&ch, 0, sizeof(ch));
    strcpy(ch.name, "Z");
    ch.pixel_type = EXR_PIXEL_FLOAT;
    ch.x_sampling = 1;
    ch.y_sampling = 1;
    memset(&part, 0, sizeof(part));
    part.header.part_type = EXR_PART_DEEP_TILED;
    part.header.compression = EXR_COMPRESSION_NONE;
    part.header.data_window.max_x = 1;
    part.header.data_window.max_y = 1;
    part.header.display_window = part.header.data_window;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.header.num_channels = 1;
    part.header.channels = &ch;
    part.header.tiled = 1;
    part.header.tile_x_size = 2;
    part.header.tile_y_size = 2;
    part.header.level_mode = EXR_TILE_ONE_LEVEL;
    part.header.rounding_mode = EXR_TILE_ROUND_DOWN;
    part.width = 2;
    part.height = 2;
    part.is_deep = 1;
    part.deep_sample_counts = counts;
    zimg[0] = samples;
    part.deep_images = zimg;
    part.deep_total_samples = 4;
    memset(&img, 0, sizeof(img));
    img.num_parts = 1;
    img.parts = &part;

    rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_NONE);
    if (!EXR_OK(rc)) {
        g_fail++;
        printf("  FAIL: deep-tiled OOB test save: %s\n", exr_result_string(rc));
        return;
    }
    /* positive control: the well-formed file loads */
    memset(&back, 0, sizeof(back));
    if (EXR_OK(exr_load_from_memory(buf, sz, NULL, &back))) exr_image_free(&back);

    /* offset table stored verbatim = cumulative-per-row int32 LE [1,2,1,2]
     * (each tile row restarts); corrupt row 0 to decreasing [2,1,2,1] so pixel
     * (0,1) yields a negative count. */
    {
        static const uint8_t patv[4] = {1, 2, 1, 2};
        static const uint8_t repv[4] = {2, 1, 2, 1};
        for (i = 0; i < 4; ++i) {
            pat[i * 4 + 0] = patv[i]; pat[i * 4 + 1] = 0;
            pat[i * 4 + 2] = 0; pat[i * 4 + 3] = 0;
            rep[i * 4 + 0] = repv[i]; rep[i * 4 + 1] = 0;
            rep[i * 4 + 2] = 0; rep[i * 4 + 3] = 0;
        }
    }
    for (i = 0; sz >= 16 && i + 16 <= sz; ++i) {
        if (memcmp((uint8_t *)buf + i, pat, 16) == 0) {
            memcpy((uint8_t *)buf + i, rep, 16);
            found = 1;
            break;
        }
    }
    CHECK(found, "deep-tiled OOB: located offset table");
    memset(&back, 0, sizeof(back));
    rc = exr_load_from_memory(buf, sz, NULL, &back);
    CHECK(!EXR_OK(rc), "deep-tiled non-monotonic offset table rejected");
    if (EXR_OK(rc)) exr_image_free(&back);
    if (found && !EXR_OK(rc))
        printf("  ok: deep-tiled OOB rejected (%s)\n", exr_result_string(rc));
    free(buf);
}

/* Raw count tables on partial deep tiles are padded to the nominal tile size
 * for OpenEXR compatibility. Exercise both full-image and block API paths. */
static void deep_tiled_edge_padding(void) {
    static const exr_compression codecs[] = {
        EXR_COMPRESSION_NONE, EXR_COMPRESSION_RLE, EXR_COMPRESSION_ZIPS
    };
    exr_image image;
    size_t codec;
    exr_result rc;
    int pass = 1;
    memset(&image, 0, sizeof(image));
    rc = exr_load_from_file("test/unit/regression/leangen-deeptiled-edge.exr", NULL, &image);
    CHECK(EXR_OK(rc), "deep edge fixture loads");
    if (!EXR_OK(rc)) return;
    if (image.num_parts != 1 || image.parts[0].width != 14 || image.parts[0].height != 19 ||
        image.parts[0].header.num_channels != 3 || image.parts[0].deep_total_samples != 266) {
        CHECK(0, "deep edge fixture shape");
        exr_image_free(&image);
        return;
    }
    for (codec = 0; codec < sizeof(codecs) / sizeof(codecs[0]); ++codec) {
        void *encoded = NULL;
        size_t encoded_size = 0;
        exr_reader *reader = NULL;
        uint32_t blocks = 0, i;
#if defined(EXR_USE_THREADS)
        exr_set_num_threads(1);
#endif
        rc = exr_save_to_memory(&encoded, &encoded_size, NULL, &image, codecs[codec]);
#if defined(EXR_USE_THREADS)
        if (EXR_OK(rc)) {
            void *parallel = NULL;
            size_t parallel_size = 0;
            exr_result prc;
            exr_set_num_threads(4);
            prc = exr_save_to_memory(&parallel, &parallel_size, NULL, &image, codecs[codec]);
            exr_set_num_threads(1);
            if (!EXR_OK(prc) || parallel_size != encoded_size ||
                memcmp(encoded, parallel, encoded_size) != 0) pass = 0;
            free(parallel);
        }
#endif
        if (EXR_OK(rc)) rc = exr_reader_open_memory(encoded, encoded_size, NULL, &reader);
        if (EXR_OK(rc)) rc = exr_reader_parse_header(reader);
        if (EXR_OK(rc)) rc = exr_reader_num_blocks(reader, 0, &blocks);
        if (!EXR_OK(rc) || blocks != 6) pass = 0;
        for (i = 0; EXR_OK(rc) && i < blocks; ++i) {
            exr_block_info info;
            int32_t counts[64];
            uint16_t samples[3][64];
            exr_buffer channels[3];
            uint64_t total = 0;
            size_t n, j;
            int c;
            rc = exr_reader_block_info(reader, 0, i, &info);
            if (!EXR_OK(rc)) { pass = 0; break; }
            if (info.width <= 0 || info.height <= 0 ||
                exr_mul_ovf((size_t)info.width, (size_t)info.height, &n) || n > 64) {
                pass = 0; break;
            }
            rc = exr_reader_decode_deep_counts(reader, 0, i, counts, 64, &total);
            if (!EXR_OK(rc) || total != n) { pass = 0; break; }
            for (j = 0; j < n; ++j) if (counts[j] != 1) pass = 0;
            memset(samples, 0xff, sizeof(samples));
            for (c = 0; c < 3; ++c) {
                channels[c].data = samples[c];
                channels[c].size = n * sizeof(uint16_t);
            }
            rc = exr_reader_decode_deep_samples(reader, 0, i, channels, 3);
            if (!EXR_OK(rc)) { pass = 0; break; }
            for (c = 0; c < 3; ++c)
                for (j = 0; j < n; ++j) if (samples[c][j] != 0) pass = 0;
            if (codecs[codec] == EXR_COMPRESSION_NONE) {
                uint64_t offset = reader->parts[0].offsets[i];
                size_t prefix = reader->is_multipart ? 4u : 0u;
                if (offset > encoded_size || encoded_size - (size_t)offset < prefix + 40u ||
                    exr_rd_u64((const uint8_t *)encoded + (size_t)offset + prefix + 16u) != 256)
                    pass = 0;
            }
        }
        if (reader) exr_reader_close(reader);
        free(encoded);
    }
    exr_image_free(&image);
    CHECK(pass, "deep edge padding: NONE/RLE/ZIPS block counts and samples");
}

/* Stream a deep scanline part out block-by-block and verify it round-trips. */
static void stream_deep_check(const char *path, exr_compression comp,
                              const char *name) {
    exr_image src, back;
    exr_writer *w = NULL;
    const char *tmp = "build/_stream_deep.exr";
    const exr_header *h;
    int c, ok = 1, ymin, ymax, lpb, W, y0;
    uint64_t *prefix = NULL;
    size_t npix, i;

    memset(&src, 0, sizeof(src));
    memset(&back, 0, sizeof(back));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        printf("  skip: %s missing (stream deep %s)\n", path, name);
        return;
    }
    if (!src.parts[0].is_deep) {
        printf("  skip: %s not deep\n", path);
        exr_image_free(&src);
        return;
    }
    h = &src.parts[0].header;
    W = src.parts[0].width;
    ymin = h->data_window.min_y;
    ymax = h->data_window.max_y;
    npix = (size_t)W * src.parts[0].height;
    prefix = (uint64_t *)malloc(npix * sizeof(uint64_t));
    {
        uint64_t acc = 0;
        for (i = 0; i < npix; ++i) {
            prefix[i] = acc;
            acc += (uint64_t)src.parts[0].deep_sample_counts[i];
        }
    }
    if (!EXR_OK(exr_writer_create(NULL, &w)) ||
        !EXR_OK(exr_writer_add_part(w, h, NULL)) ||
        !EXR_OK(exr_writer_begin_stream_file(w, tmp, comp))) {
        g_fail++;
        printf("  FAIL: begin (stream deep %s)\n", name);
        if (w) exr_writer_destroy(w);
        free(prefix);
        exr_image_free(&src);
        return;
    }
    lpb = exr_lines_per_block(comp);
    {
        exr_const_buffer *cs = (exr_const_buffer *)malloc((size_t)h->num_channels * sizeof(*cs));
        for (y0 = ymin; ok && y0 <= ymax; y0 += lpb) {
            size_t fp = (size_t)(y0 - ymin) * W;
            size_t rows = (size_t)((lpb < ymax - y0 + 1) ? lpb : ymax - y0 + 1);
            size_t count_n = (size_t)W * rows, kk;
            uint64_t block_total = 0;
            const int32_t *counts = src.parts[0].deep_sample_counts + fp;
            for (kk = 0; kk < count_n; ++kk) block_total += (uint64_t)counts[kk];
            for (c = 0; c < h->num_channels; ++c) {
                size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
                cs[c].data = (uint8_t *)src.parts[0].deep_images[c] + prefix[fp] * ps;
                cs[c].size = (size_t)block_total * ps;
            }
            if (!EXR_OK(exr_writer_write_deep_scanline_block(
                    w, 0, y0, counts, count_n, cs,
                    (size_t)h->num_channels)))
                ok = 0;
        }
        free(cs);
    }
    if (ok && !EXR_OK(exr_writer_end_stream(w))) ok = 0;
    exr_writer_destroy(w);
    free(prefix);
    if (ok && !EXR_OK(exr_load_from_file(tmp, NULL, &back))) ok = 0;
    if (ok) {
        ok = back.parts[0].is_deep &&
             back.parts[0].deep_total_samples ==
                 src.parts[0].deep_total_samples &&
             memcmp(back.parts[0].deep_sample_counts,
                    src.parts[0].deep_sample_counts,
                    npix * sizeof(int32_t)) == 0;
        for (c = 0; ok && c < h->num_channels; ++c) {
            size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
            if (memcmp(back.parts[0].deep_images[c], src.parts[0].deep_images[c],
                       (size_t)src.parts[0].deep_total_samples * ps) != 0)
                ok = 0;
        }
    }
#if defined(EXR_USE_THREADS)
    /* Re-decode the (1-line-per-block) deep image with 4 workers: the parallel
     * pass-2 scatter must reproduce the single-threaded decode bit-for-bit. */
    if (ok) {
        exr_image b4;
        memset(&b4, 0, sizeof(b4));
        exr_set_num_threads(4);
        if (!EXR_OK(exr_load_from_file(tmp, NULL, &b4))) ok = 0;
        else {
            ok = b4.parts[0].deep_total_samples ==
                     back.parts[0].deep_total_samples &&
                 memcmp(b4.parts[0].deep_sample_counts,
                        back.parts[0].deep_sample_counts,
                        npix * sizeof(int32_t)) == 0;
            for (c = 0; ok && c < h->num_channels; ++c) {
                size_t ps = (h->channels[c].pixel_type == EXR_PIXEL_HALF) ? 2 : 4;
                if (memcmp(b4.parts[0].deep_images[c],
                           back.parts[0].deep_images[c],
                           (size_t)back.parts[0].deep_total_samples * ps) != 0)
                    ok = 0;
            }
        }
        exr_set_num_threads(1);
        exr_image_free(&b4);
    }
#endif
    CHECK(ok, name);
    if (ok) printf("  ok: stream deep %s\n", name);
    exr_image_free(&src);
    exr_image_free(&back);
}

static exr_result blocking_read(void *user, uint64_t off, uint64_t len,
                                void *dst) {
    (void)user; (void)off; (void)len; (void)dst;
    return EXR_WOULD_BLOCK; /* force the suspend/resume path */
}

/* Re-issue exr_reader_decode_block while it suspends, feeding the pending range
 * in 64K steps; *fed counts how many supply cycles happened. */
static exr_result stream_drive_decode(exr_reader *rs, const uint8_t *file,
                                      uint32_t blk, void *dst, size_t dst_size,
                                      int *fed) {
    int guard = 0;
    for (;;) {
        exr_result rc = exr_reader_decode_block(rs, 0, blk, dst, dst_size);
        exr_pending_read pr;
        size_t step;
        if (rc != EXR_WOULD_BLOCK) return rc;
        if (!EXR_OK(exr_reader_pending(rs, &pr))) return EXR_ERROR_CORRUPT;
        step = pr.size < 65536u ? (size_t)pr.size : 65536u;
        if (!EXR_OK(exr_reader_supply(rs, pr.offset, file + pr.offset, step)))
            return EXR_ERROR_CORRUPT;
        *fed += 1;
        if (++guard > 2000000) return EXR_ERROR_CORRUPT;
    }
}

/* Decode EVERY block over a streaming source that always blocks, driving the
 * suspend/resume loop through decode_block itself; each block must match the
 * memory-path decode, and the suspend path must actually fire (fed > 0). */
static void stream_would_block_check(const char *path, exr_compression comp,
                                     const char *name) {
    exr_image tmpimg;
    void *buf = NULL;
    size_t sz = 0;
    exr_reader *rm = NULL, *rs = NULL;
    void *ref = NULL, *got = NULL;
    uint32_t nb = 0, b;
    int ok = 1, fed = 0;
    exr_data_source dsrc;

    memset(&tmpimg, 0, sizeof(tmpimg));
    if (!EXR_OK(exr_load_from_file(path, NULL, &tmpimg))) {
        g_fail++;
        printf("  FAIL: %s load (would-block %s)\n", path, name);
        return;
    }
    if (!EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &tmpimg, comp))) {
        g_fail++;
        exr_image_free(&tmpimg);
        return;
    }
    exr_image_free(&tmpimg);

    if (!EXR_OK(exr_reader_open_memory(buf, sz, NULL, &rm)) ||
        !EXR_OK(exr_reader_num_blocks(rm, 0, &nb))) {
        g_fail++; printf("  FAIL: mem setup (would-block %s)\n", name);
        if (rm) exr_reader_close(rm);
        free(buf); return;
    }

    dsrc.user = NULL;
    dsrc.read = blocking_read;
    dsrc.total_size = sz;
    if (!EXR_OK(exr_reader_open_source(&dsrc, NULL, &rs))) {
        g_fail++; exr_reader_close(rm); free(buf); return;
    }
    {
        exr_pending_read pr;
        exr_result rc = exr_reader_parse_header(rs);
        ok = rc == EXR_WOULD_BLOCK &&
             EXR_OK(exr_reader_pending(rs, &pr)) &&
             exr_reader_supply(rs, pr.offset + 1u, buf + pr.offset,
                               pr.size ? 1u : 0u) == EXR_ERROR_INVALID_ARGUMENT;
    }
    for (b = 0; b < nb && ok; ++b) {
        exr_block_info bi;
        if (!EXR_OK(exr_reader_block_info(rm, 0, b, &bi))) { ok = 0; break; }
        ref = realloc(ref, bi.uncompressed_size ? bi.uncompressed_size : 1);
        got = realloc(got, bi.uncompressed_size ? bi.uncompressed_size : 1);
        if (!EXR_OK(exr_reader_decode_block(rm, 0, b, ref, bi.uncompressed_size)))
            ok = 0;
        else if (!EXR_OK(stream_drive_decode(rs, (uint8_t *)buf, b, got,
                                             bi.uncompressed_size, &fed)))
            ok = 0;
        else if (memcmp(ref, got, bi.uncompressed_size) != 0)
            ok = 0;
    }
    if (fed == 0) ok = 0; /* the suspend/resume path must have actually run */
    exr_reader_close(rm);
    exr_reader_close(rs);
    CHECK(ok, name);
    if (ok) printf("  ok: stream WOULD_BLOCK %s (%u blocks, %d supplies)\n",
                   name, nb, fed);
    free(ref);
    free(got);
    free(buf);
}

/* Peak-tracking allocator to confirm block streaming bounds working memory. */
typedef struct { size_t live, peak; } memstat;
static void *ms_alloc(void *u, size_t n) {
    memstat *m = (memstat *)u;
    size_t *p = (size_t *)malloc(n + sizeof(size_t));
    if (!p) return NULL;
    p[0] = n;
    m->live += n;
    if (m->live > m->peak) m->peak = m->live;
    return p + 1;
}
static void ms_free(void *u, void *ptr) {
    memstat *m = (memstat *)u;
    size_t *p;
    if (!ptr) return;
    p = (size_t *)ptr - 1;
    m->live -= p[0];
    free(p);
}

static void stream_memory_bound_check(const char *path, exr_compression comp,
                                      const char *name) {
    exr_image tmpimg;
    void *buf = NULL;
    size_t sz = 0, full_peak, stream_peak;
    memstat fm = {0, 0}, sm = {0, 0};
    exr_allocator fa, sa;
    exr_reader *rf = NULL, *rs = NULL;
    exr_part ref;
    uint32_t nb = 0, i;

    memset(&tmpimg, 0, sizeof(tmpimg));
    memset(&ref, 0, sizeof(ref));
    if (!EXR_OK(exr_load_from_file(path, NULL, &tmpimg)) ||
        !EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &tmpimg, comp))) {
        g_fail++;
        printf("  FAIL: setup (memory-bound %s)\n", name);
        if (tmpimg.parts) exr_image_free(&tmpimg);
        return;
    }
    exr_image_free(&tmpimg);

    fa.user = &fm; fa.alloc = ms_alloc; fa.free = ms_free;
    exr_reader_open_memory(buf, sz, &fa, &rf);
    exr_reader_read_part(rf, 0, &ref);
    full_peak = fm.peak;
    exr_part_free(&fa, &ref);
    exr_reader_close(rf);

    sa.user = &sm; sa.alloc = ms_alloc; sa.free = ms_free;
    exr_reader_open_memory(buf, sz, &sa, &rs);
    exr_reader_num_blocks(rs, 0, &nb);
    for (i = 0; i < nb; ++i) {
        exr_block_info bi;
        void *dst;
        if (!EXR_OK(exr_reader_block_info(rs, 0, i, &bi))) break;
        dst = malloc(bi.uncompressed_size ? bi.uncompressed_size : 1); /* caller buffer */
        exr_reader_decode_block(rs, 0, i, dst, bi.uncompressed_size);
        free(dst);
    }
    stream_peak = sm.peak;
    exr_reader_close(rs);

    CHECK(stream_peak * 2 < full_peak, name);
    printf("  %s: full peak=%zu B, stream peak=%zu B\n", name, full_peak,
           stream_peak);
    free(buf);
}

/* Scalar floor-division by 2^s, mirroring jph_floor_div_pow2 exactly (truncating
 * divide with a floor correction for negatives) — independent of the platform's
 * signed-shift behaviour, so it is a faithful reference for the RCT kernels. */
static int64_t rct_fdp2(int64_t v, unsigned s) {
    int64_t d = (int64_t)1 << s;
    return v >= 0 ? v / d : -(((-v) + d - 1) / d);
}
/* Pure-scalar inverse RCT (Y/Cb/Cr -> R/G/B) mirroring exr_jph_inverse_rct_i32's
 * tail: transform the in-range prefix, then stop on the first int32 overflow
 * (leaving the remaining elements untouched) and report failure. */
static int rct_inv_scalar(int32_t *c0, int32_t *c1, int32_t *c2, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) {
        int64_t g = (int64_t)c0[i] - rct_fdp2((int64_t)c1[i] + c2[i], 2);
        int64_t r = (int64_t)c2[i] + g, b = (int64_t)c1[i] + g;
        if (r < INT32_MIN || r > INT32_MAX || g < INT32_MIN || g > INT32_MAX ||
            b < INT32_MIN || b > INT32_MAX)
            return 0;
        c0[i] = (int32_t)r; c1[i] = (int32_t)g; c2[i] = (int32_t)b;
    }
    return 1;
}
/* Pure-scalar forward RCT (R/G/B -> Y/Cb/Cr) mirroring exr_jph_forward_rct_i32. */
static int rct_fwd_scalar(int32_t *c0, int32_t *c1, int32_t *c2, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) {
        int64_t y = rct_fdp2((int64_t)c0[i] + c2[i] + 2 * (int64_t)c1[i], 2);
        int64_t db = (int64_t)c2[i] - c1[i], dr = (int64_t)c0[i] - c1[i];
        if (y < INT32_MIN || y > INT32_MAX || db < INT32_MIN || db > INT32_MAX ||
            dr < INT32_MIN || dr > INT32_MAX)
            return 0;
        c0[i] = (int32_t)y; c1[i] = (int32_t)db; c2[i] = (int32_t)dr;
    }
    return 1;
}

/* JPH SIMD kernels must be bit-identical to their scalar reference. */
static void jph_simd_check(void) {
#if defined(EXR_X86)
    uint32_t caps = exr_simd_capabilities();
    const size_t n = 1003; /* not a multiple of 4 -> exercises SIMD tails */
    int64_t *orig = (int64_t *)malloc(n * sizeof(int64_t));
    int64_t *ref = (int64_t *)malloc(n * sizeof(int64_t));
    int64_t *got = (int64_t *)malloc(n * sizeof(int64_t));
    uint32_t rng = 0xC0FFEEu;
    int bds[2] = {16, 32};
    int ok = 1, k;
    if (!orig || !ref || !got) { free(orig); free(ref); free(got); return; }
    for (k = 0; k < 2; ++k) {
        uint32_t bd = (uint32_t)bds[k];
        int64_t bias = ((int64_t)1 << (bd - 1)) + 1;
        size_t i;
        for (i = 0; i < n; ++i) {
            int64_t v;
            rng = rng * 1664525u + 1013904223u;
            v = (int64_t)(int32_t)rng;                  /* full int32 range */
            if (bd == 32u && (rng & 7u) == 0u) v *= 41; /* widen beyond int32 */
            orig[i] = v;
        }
        memcpy(ref, orig, n * sizeof(int64_t));
        jph_nlt_type3_i64_scalar(ref, n, bias);
        if (caps & EXR_SIMD_SSE2) {
            memcpy(got, orig, n * sizeof(int64_t));
            jph_nlt_type3_i64_sse2(got, n, bias);
            if (memcmp(ref, got, n * sizeof(int64_t)) != 0) ok = 0;
        }
        if (caps & EXR_SIMD_AVX2) {
            memcpy(got, orig, n * sizeof(int64_t));
            jph_nlt_type3_i64_avx2(got, n, bias);
            if (memcmp(ref, got, n * sizeof(int64_t)) != 0) ok = 0;
        }
    }
    CHECK(ok, "JPH NLT type3 SIMD == scalar");
    if (ok) printf("  ok: JPH NLT type3 SIMD == scalar\n");
    free(orig); free(ref); free(got);

    /* int32 -> uint16 pack (all-HALF store): truncation must match scalar even
     * for out-of-int16 values. */
    {
        const size_t pn = 1003;
        int32_t *ps = (int32_t *)malloc(pn * sizeof(int32_t));
        uint8_t *pr = (uint8_t *)malloc(pn * 2);
        uint8_t *px = (uint8_t *)malloc(pn * 2);
        int pok = 1;
        if (ps && pr && px) {
            size_t i;
            uint32_t r2 = 0x12345u;
            for (i = 0; i < pn; ++i) {
                r2 = r2 * 1664525u + 1013904223u;
                ps[i] = (int32_t)r2; /* full int32 range incl. out-of-int16 */
            }
            jph_pack_i32_to_half_scalar(pr, ps, pn);
            if (caps & EXR_SIMD_SSE41) {
                jph_pack_i32_to_half_sse41(px, ps, pn);
                if (memcmp(pr, px, pn * 2) != 0) pok = 0;
            }
            if (caps & EXR_SIMD_AVX2) {
                jph_pack_i32_to_half_avx2(px, ps, pn);
                if (memcmp(pr, px, pn * 2) != 0) pok = 0;
            }
            CHECK(pok, "JPH pack i32->half SIMD == scalar");
            if (pok) printf("  ok: JPH pack i32->half SIMD == scalar\n");
        }
        free(ps); free(pr); free(px);
    }

    /* int32 NLT type3: SIMD must match scalar over several bit depths. */
    {
        const size_t nn = 1003;
        int32_t *ref = (int32_t *)malloc(nn * sizeof(int32_t));
        int32_t *got = (int32_t *)malloc(nn * sizeof(int32_t));
        int32_t *src = (int32_t *)malloc(nn * sizeof(int32_t));
        int bds[3] = {16, 24, 31};
        int nok = 1, k;
        uint32_t rng = 0x9e3779b9u;
        if (ref && got && src) {
            for (k = 0; k < 3 && nok; ++k) {
                int32_t biasm1 = (int32_t)((int64_t)1 << (bds[k] - 1));
                size_t i;
                for (i = 0; i < nn; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    /* mix of small and large, positive and negative */
                    src[i] = (int32_t)rng >> (int)(rng % 24u);
                }
                memcpy(ref, src, nn * sizeof(int32_t));
                jph_nlt_type3_i32_scalar(ref, nn, biasm1);
                if (caps & EXR_SIMD_SSE2) {
                    memcpy(got, src, nn * sizeof(int32_t));
                    jph_nlt_type3_i32_sse2(got, nn, biasm1);
                    if (memcmp(ref, got, nn * sizeof(int32_t)) != 0) nok = 0;
                }
                if (caps & EXR_SIMD_AVX2) {
                    memcpy(got, src, nn * sizeof(int32_t));
                    jph_nlt_type3_i32_avx2(got, nn, biasm1);
                    if (memcmp(ref, got, nn * sizeof(int32_t)) != 0) nok = 0;
                }
            }
            CHECK(nok, "JPH NLT type3 i32 SIMD == scalar");
            if (nok) printf("  ok: JPH NLT type3 i32 SIMD == scalar\n");
        }
        free(ref); free(got); free(src);
    }

    /* HT encode quad prepare: the SSE2 int64- and int32-plane kernels must
     * compute rho / e_q / e_qmax / s / max_val identically to the scalar
     * reference for every quad (full int32 range, incl. zero/insignificant
     * lanes and the float-CLZ boundaries). This guards the prepare against the
     * horizontal-max and sample-order regressions found during development. */
    {
        uint32_t rng = 0x5eed1234u;
        int qok = 1;
        long it;
        for (it = 0; it < 100000 && qok; ++it) {
            int32_t q[4]; /* [s0,s1,s2,s3] = (x,y),(x,y+1),(x+1,y),(x+1,y+1) */
            int kk;
            uint32_t shift, p;
            int rrho = 0, reqmax = 0, req[4] = {0,0,0,0};
            uint64_t rs[4] = {0,0,0,0}, rmax = 0;
            for (kk = 0; kk < 4; ++kk) {
                int32_t v;
                rng = rng * 1664525u + 1013904223u;
                v = (int32_t)((rng >> 9) & 0x3ffffu); /* HALF coeff range */
                rng = rng * 1664525u + 1013904223u;
                if (rng & 0x10000u) v = -v;
                if ((rng & 0xe0000u) == 0u) v = 0; /* exercise insignificant */
                q[kk] = v;
            }
            shift = 11u; p = 11u; /* kmax=20 (all-HALF) */
            /* scalar reference (mirrors jph_encode_block_prepare_sample32) */
            for (kk = 0; kk < 4; ++kk) {
                int bit = 1 << kk;
                int32_t sv = q[kk];
                uint32_t mag = (uint32_t)(sv < 0 ? -(int64_t)sv : sv);
                uint32_t t, val;
                if ((uint64_t)mag > rmax) rmax = mag;
                t = (sv < 0 ? 0x80000000u : 0u) | (mag << shift);
                val = t + t; val >>= p; val &= ~1u;
                if (val) {
                    int eq = 32 - (val - 1 ? __builtin_clz(val - 1) : 32);
                    rrho |= bit; req[kk] = eq;
                    if (eq > reqmax) reqmax = eq;
                    rs[kk] = (uint64_t)((val - 2) + (t >> 31));
                } else { req[kk] = 0; rs[kk] = 0; }
            }
            /* int32-plane (from32) kernel: plane[y*2+x] = (0,0)=s0,(1,0)=s2,
             * (0,1)=s1,(1,1)=s3. */
            if (caps & EXR_SIMD_SSE2) {
                int32_t pl32[4] = { q[0], q[2], q[1], q[3] };
                int64_t pl64[4] = { q[0], q[2], q[1], q[3] };
                int e0 = 0, em0 = 0, eq0[4] = {0,0,0,0};
                uint64_t s0[4] = {0,0,0,0}, mx0 = 0;
                int e1 = 0, em1 = 0, eq1[4] = {0,0,0,0};
                uint64_t s1[4] = {0,0,0,0}, mx1 = 0;
                jph_encode_prepare_quad_from32_sse2(pl32, 2,0,0,0,0, shift, p,
                                                    &e0, &em0, eq0, s0, &mx0);
                jph_encode_prepare_quad_i32_sse2(pl64, 2,0,0,0,0, shift, p,
                                                 &e1, &em1, eq1, s1, &mx1);
                if (e0 != rrho || em0 != reqmax || mx0 != rmax) qok = 0;
                if (e1 != rrho || em1 != reqmax) qok = 0;
                for (kk = 0; kk < 4; ++kk) {
                    if (eq0[kk] != req[kk] || s0[kk] != rs[kk]) qok = 0;
                    if (eq1[kk] != req[kk] || s1[kk] != rs[kk]) qok = 0;
                }
            }
        }
        CHECK(qok, "JPH HT encode prepare quad SIMD == scalar");
        if (qok) printf("  ok: JPH HT encode prepare quad SIMD == scalar\n");
    }

    /* inverse + forward RCT: the SSE2/AVX2 kernels transform a bounded in-range
     * prefix and the scalar tail finishes the rest; the full path (kernel prefix
     * + scalar tail, mirroring the production wiring) must be byte-identical to a
     * pure-scalar run AND agree on success/failure — including the out-of-range
     * fallback boundary, where a sparse huge spike forces a mid-array kernel stop
     * and the tail then hits (or clears) the real int32 overflow. */
    {
        const size_t rn = 1031; /* not a multiple of 8 -> exercises SIMD tail */
        int32_t *src0 = (int32_t *)malloc(rn * sizeof(int32_t));
        int32_t *src1 = (int32_t *)malloc(rn * sizeof(int32_t));
        int32_t *src2 = (int32_t *)malloc(rn * sizeof(int32_t));
        int32_t *e0 = (int32_t *)malloc(rn * sizeof(int32_t)); /* reference */
        int32_t *e1 = (int32_t *)malloc(rn * sizeof(int32_t));
        int32_t *e2 = (int32_t *)malloc(rn * sizeof(int32_t));
        int32_t *g0 = (int32_t *)malloc(rn * sizeof(int32_t)); /* one tier's path */
        int32_t *g1 = (int32_t *)malloc(rn * sizeof(int32_t));
        int32_t *g2 = (int32_t *)malloc(rn * sizeof(int32_t));
        int rok = 1;
        uint32_t rng = 0x09c7e5a1u;
        if (src0 && src1 && src2 && e0 && e1 && e2 && g0 && g1 && g2) {
            long it;
            for (it = 0; it < 2000 && rok; ++it) {
                int huge = (it % 7) == 0; /* sometimes inject overflow spikes */
                int dir, tier;
                size_t i;
                for (i = 0; i < rn; ++i) {
                    int32_t v;
                    rng = rng * 1664525u + 1013904223u;
                    v = (int32_t)rng >> (int)(12 + (rng % 14u)); src0[i] = v;
                    rng = rng * 1664525u + 1013904223u;
                    v = (int32_t)rng >> (int)(12 + (rng % 14u)); src1[i] = v;
                    rng = rng * 1664525u + 1013904223u;
                    v = (int32_t)rng >> (int)(12 + (rng % 14u)); src2[i] = v;
                    if (huge) { /* ~1/64 full-range spike -> mid-array fallback */
                        rng = rng * 1664525u + 1013904223u;
                        if ((rng % 64u) == 0u) {
                            src0[i] = (int32_t)rng;
                            rng = rng * 1664525u + 1013904223u;
                            src1[i] = (int32_t)rng;
                            rng = rng * 1664525u + 1013904223u;
                            src2[i] = (int32_t)rng;
                        }
                    }
                }
                for (dir = 0; dir < 2 && rok; ++dir) {
                    int rref;
                    memcpy(e0, src0, rn * sizeof(int32_t));
                    memcpy(e1, src1, rn * sizeof(int32_t));
                    memcpy(e2, src2, rn * sizeof(int32_t));
                    rref = dir ? rct_fwd_scalar(e0, e1, e2, rn)
                               : rct_inv_scalar(e0, e1, e2, rn);
                    for (tier = 1; tier <= 2 && rok; ++tier) {
                        size_t m = 0;
                        int rgot;
                        if (tier == 1 && !(caps & EXR_SIMD_SSE2)) continue;
                        if (tier == 2 && !(caps & EXR_SIMD_AVX2)) continue;
                        memcpy(g0, src0, rn * sizeof(int32_t));
                        memcpy(g1, src1, rn * sizeof(int32_t));
                        memcpy(g2, src2, rn * sizeof(int32_t));
                        if (dir == 0)
                            m = (tier == 2)
                                    ? jph_inverse_rct_i32_avx2(g0, g1, g2, rn)
                                    : jph_inverse_rct_i32_sse2(g0, g1, g2, rn);
                        else
                            m = (tier == 2)
                                    ? jph_forward_rct_i32_avx2(g0, g1, g2, rn)
                                    : jph_forward_rct_i32_sse2(g0, g1, g2, rn);
                        /* scalar tail over [m, rn) mirrors the production wiring */
                        rgot = dir ? rct_fwd_scalar(g0 + m, g1 + m, g2 + m, rn - m)
                                   : rct_inv_scalar(g0 + m, g1 + m, g2 + m, rn - m);
                        if (rgot != rref) rok = 0;
                        if (memcmp(e0, g0, rn * sizeof(int32_t)) ||
                            memcmp(e1, g1, rn * sizeof(int32_t)) ||
                            memcmp(e2, g2, rn * sizeof(int32_t)))
                            rok = 0;
                    }
                }
            }
            CHECK(rok, "JPH inverse/forward RCT SIMD == scalar");
            if (rok) printf("  ok: JPH inverse/forward RCT SIMD == scalar\n");
        }
        free(src0); free(src1); free(src2);
        free(e0); free(e1); free(e2);
        free(g0); free(g1); free(g2);
    }

    /* inverse 5/3 1D wavelet: AVX2 must match scalar (output AND return code,
     * incl. CORRUPT on out-of-int32 reconstruction) over many sizes/magnitudes. */
    if (caps & EXR_SIMD_AVX2) {
        uint32_t rng = 0xABCDEFu;
        int wok = 1;
        size_t trial;
        int32_t *low = (int32_t *)malloc(2048 * sizeof(int32_t));
        int32_t *high = (int32_t *)malloc(2048 * sizeof(int32_t));
        int32_t *o0 = (int32_t *)malloc(4096 * sizeof(int32_t));
        int32_t *o1 = (int32_t *)malloc(4096 * sizeof(int32_t));
        int64_t *ev = (int64_t *)malloc(2048 * sizeof(int64_t));
        int64_t *od = (int64_t *)malloc(2048 * sizeof(int64_t));
        if (low && high && o0 && o1 && ev && od) {
            for (trial = 0; trial < 4000 && wok; ++trial) {
                size_t oc, lc, hc, i;
                exr_result r0, r1;
                int shiftbits;
                rng = rng * 1664525u + 1013904223u;
                oc = (trial < 130) ? trial : (rng % 2000u);
                lc = (oc + 1u) / 2u;
                hc = oc / 2u;
                /* vary magnitude: small (no overflow) ... up to full int32 */
                shiftbits = (int)(trial % 32u);
                for (i = 0; i < lc; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    low[i] = (int32_t)((int32_t)rng >> shiftbits);
                }
                for (i = 0; i < hc; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    high[i] = (int32_t)((int32_t)rng >> shiftbits);
                }
                memset(o0, 0x5a, 4096 * sizeof(int32_t));
                memset(o1, 0x5a, 4096 * sizeof(int32_t));
                r0 = exr_jph_inverse_53_i32(low, lc, high, hc, o0, oc);
                r1 = jph_inverse_53_i32_avx2(low, lc, high, hc, o1, oc, ev, od);
                if (r0 != r1) { wok = 0; break; }
                if (r0 == EXR_SUCCESS &&
                    memcmp(o0, o1, oc * sizeof(int32_t)) != 0) { wok = 0; break; }
            }
            CHECK(wok, "JPH inverse 5/3 1D AVX2 == scalar");
            if (wok) printf("  ok: JPH inverse 5/3 1D AVX2 == scalar\n");
        }
        free(low); free(high); free(o0); free(o1); free(ev); free(od);
    }

    /* vertical (column) inverse 5/3: the row-wise scalar must equal the trusted
     * per-column 1D path, and the AVX2 variant must match the scalar -- output
     * AND return code (incl. CORRUPT on out-of-int32 reconstruction). Covers
     * hh==0 (rh==1), even rh (lh==hh), odd rh (lh==hh+1), non-mult-of-4 rw. */
    {
        const size_t RWMAX = 300u, RHMAX = 64u;
        uint32_t rng = 0x13572468u;
        int vok = 1, has_avx2 = (caps & EXR_SIMD_AVX2) != 0;
        size_t trial;
        int32_t *temp = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *ds = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *da = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *ref = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *cl = (int32_t *)malloc(RHMAX * sizeof(int32_t));
        int32_t *ch = (int32_t *)malloc(RHMAX * sizeof(int32_t));
        int32_t *co = (int32_t *)malloc(RHMAX * sizeof(int32_t));
        if (temp && ds && da && ref && cl && ch && co) {
            for (trial = 0; trial < 6000 && vok; ++trial) {
                size_t rw, rh, lh, hh, x, y, i, n;
                int shiftbits, ref_corrupt = 0;
                exr_result rs, ra;
                rng = rng * 1664525u + 1013904223u;
                rw = 1u + (rng % RWMAX);
                rng = rng * 1664525u + 1013904223u;
                rh = 1u + (rng % RHMAX);
                lh = (rh + 1u) / 2u;
                hh = rh / 2u;
                shiftbits = (int)(trial % 32u); /* magnitude: small ... full */
                n = (lh + hh) * rw;
                for (i = 0; i < n; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    temp[i] = (int32_t)((int32_t)rng >> shiftbits);
                }
                /* trusted reference: per-column gather -> 1D scalar -> scatter */
                for (x = 0; x < rw && !ref_corrupt; ++x) {
                    for (y = 0; y < lh; ++y) cl[y] = temp[y * rw + x];
                    for (y = 0; y < hh; ++y) ch[y] = temp[(lh + y) * rw + x];
                    if (exr_jph_inverse_53_i32(cl, lh, ch, hh, co, rh) !=
                        EXR_SUCCESS) { ref_corrupt = 1; break; }
                    for (y = 0; y < rh; ++y) ref[y * rw + x] = co[y];
                }
                memset(ds, 0x5a, RWMAX * RHMAX * sizeof(int32_t));
                memset(da, 0x5a, RWMAX * RHMAX * sizeof(int32_t));
                rs = exr_jph_inverse_53_vert_i32(temp, rw, lh, hh, ds, rw);
                /* scalar-vert return code matches the per-column reference */
                if ((rs == EXR_SUCCESS) == ref_corrupt) { vok = 0; break; }
                if (rs == EXR_SUCCESS) {
                    for (y = 0; y < rh && vok; ++y)
                        if (memcmp(ds + y * rw, ref + y * rw,
                                   rw * sizeof(int32_t)) != 0) vok = 0;
                    if (!vok) break;
                }
                if (has_avx2) {
                    ra = jph_inverse_53_vert_i32_avx2(temp, rw, lh, hh, da, rw);
                    if (ra != rs) { vok = 0; break; }
                    if (ra == EXR_SUCCESS &&
                        memcmp(da, ds, (lh + hh) * rw * sizeof(int32_t)) != 0) {
                        vok = 0; break;
                    }
                }
            }
            CHECK(vok, "JPH inverse 5/3 vertical == per-column (+AVX2)");
            if (vok) printf("  ok: JPH inverse 5/3 vertical == per-column (+AVX2)\n");
        }
        free(temp); free(ds); free(da); free(ref); free(cl); free(ch); free(co);
    }

    /* sign-magnitude codeblock word -> signed int64: AVX2 == scalar over all
     * shifts and the full uint32 range (incl. sign bit and max magnitude). */
    if (caps & EXR_SIMD_AVX2) {
        const size_t en = 1027u;
        uint32_t *src = (uint32_t *)malloc(en * sizeof(uint32_t));
        int64_t *r0 = (int64_t *)malloc(en * sizeof(int64_t));
        int64_t *r1 = (int64_t *)malloc(en * sizeof(int64_t));
        int32_t *r2 = (int32_t *)malloc(en * sizeof(int32_t));
        int32_t *r3 = (int32_t *)malloc(en * sizeof(int32_t));
        int eok = 1;
        uint32_t rng = 0x2468aceu;
        if (src && r0 && r1 && r2 && r3) {
            unsigned shift;
            for (shift = 0u; shift <= 30u && eok; ++shift) {
                size_t i;
                for (i = 0; i < en; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    src[i] = rng; /* full 32-bit incl. sign bit */
                }
                for (i = 0; i < en; ++i) {
                    uint32_t v = src[i];
                    int32_t mag = (int32_t)((v & 0x7fffffffu) >> shift);
                    r0[i] = (v & 0x80000000u) ? -mag : mag;
                    r2[i] = (int32_t)r0[i];
                }
                memset(r1, 0x5a, en * sizeof(int64_t));
                memset(r3, 0x5a, en * sizeof(int32_t));
                jph_extract_signmag_i32_to_i64_avx2(r1, src, en, shift);
                jph_extract_signmag_i32_to_i32_avx2(r3, src, en, shift);
                if (memcmp(r0, r1, en * sizeof(int64_t)) != 0) eok = 0;
                if (memcmp(r2, r3, en * sizeof(int32_t)) != 0) eok = 0;
            }
            CHECK(eok, "JPH sign-mag extract AVX2 == scalar");
            if (eok) printf("  ok: JPH sign-mag extract AVX2 == scalar\n");
        }
        free(src); free(r0); free(r1); free(r2); free(r3);
    }

    /* vertical (column) forward 5/3 (int64, encode): AVX2 must match the scalar
     * source of truth over random sizes incl. hh==0 (rh==1), even/odd rh, and
     * non-mult-of-4 rw. (Codestream-level bit-exactness vs the prior per-column
     * forward is additionally covered by the asakusa HTJ2K round-trip tests.) */
    if (caps & EXR_SIMD_AVX2) {
        const size_t RWMAX = 300u, RHMAX = 64u;
        uint32_t rng = 0x0badf00du;
        int fok = 1;
        size_t trial;
        int64_t *data = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        int64_t *ts = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        int64_t *ta = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        if (data && ts && ta) {
            for (trial = 0; trial < 4000 && fok; ++trial) {
                size_t rw, rh, lh, hh, i, n;
                int shiftbits;
                rng = rng * 1664525u + 1013904223u;
                rw = 1u + (rng % RWMAX);
                rng = rng * 1664525u + 1013904223u;
                rh = 1u + (rng % RHMAX);
                lh = (rh + 1u) / 2u;
                hh = rh / 2u;
                shiftbits = (int)(trial % 40u); /* up to ~full int64 range */
                n = rh * rw; /* data uses stride rw here (width == rw) */
                for (i = 0; i < n; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    data[i] = (int64_t)(((uint64_t)rng << 32) | (rng * 2654435761u));
                    data[i] >>= shiftbits;
                }
                memset(ts, 0x5a, RWMAX * RHMAX * sizeof(int64_t));
                memset(ta, 0x5a, RWMAX * RHMAX * sizeof(int64_t));
                jph_forward_53_vert_i64(data, rw, rw, lh, hh, ts);
                jph_forward_53_vert_i64_avx2(data, rw, rw, lh, hh, ta);
                if (memcmp(ts, ta, rh * rw * sizeof(int64_t)) != 0) { fok = 0; break; }
            }
            CHECK(fok, "JPH forward 5/3 vertical AVX2 == scalar");
            if (fok) printf("  ok: JPH forward 5/3 vertical AVX2 == scalar\n");
        }
        free(data); free(ts); free(ta);
    }

    /* De-stuffed MagSgn (64-bit cleanup decoder): every fetch at a bit
     * position must equal JphFrwd64's, as long as the reader holds the bits
     * asked for, including byte runs of 0xFF that no valid stream has. */
    {
        uint8_t src[200], dbuf[200 + 65];
        uint32_t rng = 0x0ddba11u;
        int ok = 1;
        for (int trial = 0; trial < 3000 && ok; ++trial) {
            uint32_t size, limit;
            size_t pos = 0u;
            JphFrwd64 r;
            rng = rng * 1664525u + 1013904223u;
            size = rng % 200u;
            for (uint32_t i = 0; i < size; ++i) {
                rng = rng * 1664525u + 1013904223u;
                src[i] = (uint8_t)((rng >> 28) < 6u ? 0xffu : (rng >> 20));
            }
            limit = jph_destuff_frwd64(src, size, dbuf, sizeof(dbuf));
            r = jph_frwd64_make(src, size, 0xffu);
            for (int k = 0; k < 400 && ok; ++k) {
                uint64_t want = jph_frwd64_fetch64(&r, 0xffu);
                uint64_t got = jph_dfetch64(dbuf, sizeof(dbuf), limit, pos);
                uint32_t n;
                rng = rng * 1664525u + 1013904223u;
                n = (rng >> 8) % 58u; /* the reader holds >= 57 bits */
                if ((want ^ got) & jph_mask64(r.bits)) ok = 0;
                jph_frwd64_advance(&r, n);
                pos += n;
            }
        }
        CHECK(ok, "JPH de-stuffed MagSgn == JphFrwd64 reader");
        if (ok) printf("  ok: JPH de-stuffed MagSgn == JphFrwd64 reader\n");
    }

    /* bounded int32 forward 5/3 (all-HALF encode): with inputs whose lifting
     * sums fit in int32, the int32-lane AVX2 row and column kernels must
     * equal the int64 scalar sources of truth. Covers n == 1, odd/even
     * lengths and the vector/scalar tail boundaries. */
    if (caps & EXR_SIMD_AVX2) {
        const size_t RWMAX = 300u, RHMAX = 64u;
        uint32_t rng = 0x5eed5a1du;
        int hok = 1, vok = 1;
        size_t trial;
        int32_t *data = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *ts = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *ta = (int32_t *)malloc(RWMAX * RHMAX * sizeof(int32_t));
        int32_t *l0 = (int32_t *)malloc(RWMAX * sizeof(int32_t));
        int32_t *h0 = (int32_t *)malloc(RWMAX * sizeof(int32_t));
        int32_t *l1 = (int32_t *)malloc(RWMAX * sizeof(int32_t));
        int32_t *h1 = (int32_t *)malloc(RWMAX * sizeof(int32_t));
        if (data && ts && ta && l0 && h0 && l1 && h1) {
            for (trial = 0; trial < 4000 && hok && vok; ++trial) {
                size_t rw, rh, lh, hh, i, n, nl, nh;
                int bits = 2 + (int)(trial % 27u); /* |x| < 2^28 */
                rng = rng * 1664525u + 1013904223u;
                rw = 1u + (rng % RWMAX);
                rng = rng * 1664525u + 1013904223u;
                rh = 1u + (rng % RHMAX);
                lh = (rh + 1u) / 2u;
                hh = rh / 2u;
                n = rh * rw;
                for (i = 0; i < n; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    data[i] = (int32_t)((int64_t)(int32_t)rng >> (32 - bits));
                }
                memset(ts, 0x5a, RWMAX * RHMAX * sizeof(int32_t));
                memset(ta, 0x5a, RWMAX * RHMAX * sizeof(int32_t));
                jph_forward_53_vert_i32(data, rw, rw, lh, hh, ts);
                jph_forward_53_vert_i32_bounded_avx2(data, rw, rw, lh, hh, ta);
                if (memcmp(ts, ta, n * sizeof(int32_t)) != 0) { vok = 0; break; }
                nl = (rw + 1u) / 2u;
                nh = rw / 2u;
                memset(h0, 0x5a, RWMAX * sizeof(int32_t));
                memset(h1, 0x5a, RWMAX * sizeof(int32_t));
                jph_forward_53_i32(data, rw, l0, nl, h0, nh);
                jph_forward_53_i32_bounded_avx2(data, rw, l1, nl, h1, nh);
                if (memcmp(l0, l1, nl * sizeof(int32_t)) != 0 ||
                    memcmp(h0, h1, (nh ? nh : 1u) * sizeof(int32_t)) != 0) {
                    hok = 0;
                    break;
                }
            }
            CHECK(hok, "JPH bounded forward 5/3 row AVX2 == scalar");
            CHECK(vok, "JPH bounded forward 5/3 vertical AVX2 == scalar");
            if (hok && vok) printf("  ok: JPH bounded forward 5/3 AVX2 == scalar\n");
        }
        free(data); free(ts); free(ta); free(l0); free(h0); free(l1); free(h1);
    }

    /* int64 inverse 5/3 (float/32-bit decode): AVX2 1D and AVX2 vertical must
     * match their scalar sources of truth, and the row-wise vertical must equal
     * the per-column 1D path. Covers hh==0, even/odd rh, non-mult-of-4 rw. */
    if (caps & EXR_SIMD_AVX2) {
        const size_t RWMAX = 300u, RHMAX = 64u;
        uint32_t rng = 0xfeed1234u;
        int iok = 1, vok = 1;
        size_t trial;
        int64_t *low = (int64_t *)malloc(RWMAX * sizeof(int64_t));
        int64_t *high = (int64_t *)malloc(RWMAX * sizeof(int64_t));
        int64_t *o0 = (int64_t *)malloc(2u * RWMAX * sizeof(int64_t));
        int64_t *o1 = (int64_t *)malloc(2u * RWMAX * sizeof(int64_t));
        int64_t *ev = (int64_t *)malloc(RWMAX * sizeof(int64_t));
        int64_t *od = (int64_t *)malloc(RWMAX * sizeof(int64_t));
        int64_t *temp = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        int64_t *ds = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        int64_t *da = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        int64_t *ref = (int64_t *)malloc(RWMAX * RHMAX * sizeof(int64_t));
        int64_t *cl = (int64_t *)malloc(RHMAX * sizeof(int64_t));
        int64_t *ch = (int64_t *)malloc(RHMAX * sizeof(int64_t));
        int64_t *co = (int64_t *)malloc(RHMAX * sizeof(int64_t));
        if (low && high && o0 && o1 && ev && od && temp && ds && da && ref &&
            cl && ch && co) {
            for (trial = 0; trial < 4000 && (iok && vok); ++trial) {
                size_t rw, rh, lh, hh, x, y, i, oc, lc, hc;
                int shiftbits;
                rng = rng * 1664525u + 1013904223u;
                rw = 1u + (rng % RWMAX);
                rng = rng * 1664525u + 1013904223u;
                rh = 1u + (rng % RHMAX);
                lh = (rh + 1u) / 2u; hh = rh / 2u;
                /* Keep the reference lifting arithmetic defined: the scalar
                 * path adds neighboring int64 values before dividing, so
                 * full-width random values would invoke signed overflow while
                 * the AVX2 path wraps in two's-complement lanes. Four spare
                 * high bits still exercise a broad signed int64 domain. */
                shiftbits = 4 + (int)(trial % 36u);
                /* --- 1D AVX2 == scalar --- */
                oc = rw; lc = (oc + 1u) / 2u; hc = oc / 2u;
                for (i = 0; i < lc; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    low[i] = (int64_t)(((uint64_t)rng << 32) | rng*2654435761u) >> shiftbits;
                }
                for (i = 0; i < hc; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    high[i] = (int64_t)(((uint64_t)rng << 32) | rng*2654435761u) >> shiftbits;
                }
                jph_inverse_53_i64(low, lc, high, hc, o0, oc);
                jph_inverse_53_i64_avx2(low, lc, high, hc, o1, oc, ev, od);
                if (memcmp(o0, o1, oc * sizeof(int64_t)) != 0) { iok = 0; break; }
                /* --- vertical AVX2 == scalar == per-column --- */
                for (i = 0; i < (lh + hh) * rw; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    temp[i] = (int64_t)(((uint64_t)rng << 32) | rng*2654435761u) >> shiftbits;
                }
                for (x = 0; x < rw; ++x) {
                    for (y = 0; y < lh; ++y) cl[y] = temp[y * rw + x];
                    for (y = 0; y < hh; ++y) ch[y] = temp[(lh + y) * rw + x];
                    jph_inverse_53_i64(cl, lh, ch, hh, co, rh);
                    for (y = 0; y < rh; ++y) ref[y * rw + x] = co[y];
                }
                jph_inverse_53_vert_i64(temp, rw, lh, hh, ds, rw);
                jph_inverse_53_vert_i64_avx2(temp, rw, lh, hh, da, rw);
                if (memcmp(ds, ref, rh * rw * sizeof(int64_t)) != 0) { vok = 0; break; }
                if (memcmp(da, ds, rh * rw * sizeof(int64_t)) != 0) { vok = 0; break; }
            }
            CHECK(iok, "JPH inverse 5/3 1D i64 AVX2 == scalar");
            if (iok) printf("  ok: JPH inverse 5/3 1D i64 AVX2 == scalar\n");
            CHECK(vok, "JPH inverse 5/3 vertical i64 == per-column (+AVX2)");
            if (vok) printf("  ok: JPH inverse 5/3 vertical i64 == per-column (+AVX2)\n");
        }
        free(low); free(high); free(o0); free(o1); free(ev); free(od);
        free(temp); free(ds); free(da); free(ref); free(cl); free(ch); free(co);
    }
#elif defined(EXR_NEON)
    /* NEON JPH kernels vs scalar (compile-time selected on aarch64). */
    {
        const size_t n = 1003; /* not a multiple of 4 -> exercises SIMD tails */
        int64_t *orig = (int64_t *)malloc(n * sizeof(int64_t));
        int64_t *ref = (int64_t *)malloc(n * sizeof(int64_t));
        int64_t *got = (int64_t *)malloc(n * sizeof(int64_t));
        uint32_t rng = 0xC0FFEEu;
        int bds[2] = {16, 32};
        int ok = 1, k;
        if (!orig || !ref || !got) { free(orig); free(ref); free(got); return; }
        for (k = 0; k < 2; ++k) {
            uint32_t bd = (uint32_t)bds[k];
            int64_t bias = ((int64_t)1 << (bd - 1)) + 1;
            size_t i;
            for (i = 0; i < n; ++i) {
                int64_t v;
                rng = rng * 1664525u + 1013904223u;
                v = (int64_t)(int32_t)rng;
                if (bd == 32u && (rng & 7u) == 0u) v *= 41;
                orig[i] = v;
            }
            memcpy(ref, orig, n * sizeof(int64_t));
            jph_nlt_type3_i64_scalar(ref, n, bias);
            memcpy(got, orig, n * sizeof(int64_t));
            jph_nlt_type3_i64_neon(got, n, bias);
            if (memcmp(ref, got, n * sizeof(int64_t)) != 0) ok = 0;
        }
        CHECK(ok, "JPH NLT type3 i64 NEON == scalar");
        if (ok) printf("  ok: JPH NLT type3 i64 NEON == scalar\n");
        free(orig); free(ref); free(got);
    }
    {   /* int32 NLT */
        const size_t n = 1003;
        int32_t *orig = (int32_t *)malloc(n * 4), *ref = (int32_t *)malloc(n * 4);
        int32_t *got = (int32_t *)malloc(n * 4);
        uint32_t rng = 0x5151u;
        int ok = 1;
        if (orig && ref && got) {
            size_t i;
            int32_t biasm1 = (int32_t)((((int64_t)1 << 15) + 1) - 1);
            for (i = 0; i < n; ++i) { rng = rng * 1664525u + 1013904223u;
                orig[i] = (int32_t)(rng & 0x7fffffffu) - 0x40000000; }
            memcpy(ref, orig, n * 4); jph_nlt_type3_i32_scalar(ref, n, biasm1);
            memcpy(got, orig, n * 4); jph_nlt_type3_i32_neon(got, n, biasm1);
            if (memcmp(ref, got, n * 4) != 0) ok = 0;
        }
        CHECK(ok, "JPH NLT type3 i32 NEON == scalar");
        free(orig); free(ref); free(got);
    }
    {   /* int32 -> uint16 pack: truncation, incl. out-of-int16 values. */
        const size_t pn = 1003;
        int32_t *ps = (int32_t *)malloc(pn * 4);
        uint8_t *pr = (uint8_t *)malloc(pn * 2), *px = (uint8_t *)malloc(pn * 2);
        int pok = 1;
        if (ps && pr && px) {
            size_t i; uint32_t r2 = 0x12345u;
            for (i = 0; i < pn; ++i) { r2 = r2 * 1664525u + 1013904223u;
                ps[i] = (int32_t)r2; }
            jph_pack_i32_to_half_scalar(pr, ps, pn);
            jph_pack_i32_to_half_neon(px, ps, pn);
            if (memcmp(pr, px, pn * 2) != 0) pok = 0;
        }
        CHECK(pok, "JPH pack i32->half NEON == scalar");
        free(ps); free(pr); free(px);
    }
    {   /* sign-magnitude extraction over several shifts. */
        const size_t en = 1003;
        uint32_t *src = (uint32_t *)malloc(en * 4);
        int64_t *r0 = (int64_t *)malloc(en * 8), *r1 = (int64_t *)malloc(en * 8);
        int ok = 1; unsigned shifts[3] = {0u, 7u, 30u}; int s;
        if (src && r0 && r1) {
            size_t i; uint32_t rr = 0x9e37u;
            for (i = 0; i < en; ++i) { rr = rr * 1664525u + 1013904223u; src[i] = rr; }
            for (s = 0; s < 3; ++s) {
                size_t x; unsigned shift = shifts[s];
                for (x = 0; x < en; ++x) { uint32_t v = src[x];
                    int32_t mag = (int32_t)((v & 0x7fffffffu) >> shift);
                    r0[x] = (v & 0x80000000u) ? -mag : mag; }
                jph_extract_signmag_i32_to_i64_neon(r1, src, en, shift);
                if (memcmp(r0, r1, en * 8) != 0) ok = 0;
            }
        }
        CHECK(ok, "JPH extract signmag NEON == scalar");
        free(src); free(r0); free(r1);
    }
    {   /* full-width sign-magnitude extraction used by mixed FLOAT HTJ2K. */
        const size_t en = 1003;
        uint64_t *src = (uint64_t *)malloc(en * 8);
        int64_t *r0 = (int64_t *)malloc(en * 8), *r1 = (int64_t *)malloc(en * 8);
        int ok = 1; unsigned shifts[4] = {0u, 7u, 31u, 62u}; int s;
        if (src && r0 && r1) {
            size_t i; uint64_t rr = UINT64_C(0x9e3779b97f4a7c15);
            for (i = 0; i < en; ++i) {
                rr = rr * UINT64_C(6364136223846793005) + 1u;
                src[i] = rr;
            }
            for (s = 0; s < 4; ++s) {
                size_t x; unsigned shift = shifts[s];
                for (x = 0; x < en; ++x) {
                    uint64_t v = src[x];
                    int64_t mag = (int64_t)((v & UINT64_C(0x7fffffffffffffff)) >> shift);
                    r0[x] = (v & UINT64_C(0x8000000000000000)) ? -mag : mag;
                }
                jph_extract_signmag_i64_to_i64_neon(r1, src, en, shift);
                if (memcmp(r0, r1, en * 8) != 0) ok = 0;
            }
        }
        CHECK(ok, "JPH extract signmag i64 NEON == scalar");
        free(src); free(r0); free(r1);
    }
    {   /* inverse 5/3 1D: i32 (range-checked) and i64, NEON == scalar. */
        int32_t *low = (int32_t *)malloc(2048 * 4), *high = (int32_t *)malloc(2048 * 4);
        int32_t *o0 = (int32_t *)malloc(4096 * 4), *o1 = (int32_t *)malloc(4096 * 4);
        int64_t *L = (int64_t *)malloc(2048 * 8), *H = (int64_t *)malloc(2048 * 8);
        int64_t *q0 = (int64_t *)malloc(4096 * 8), *q1 = (int64_t *)malloc(4096 * 8);
        int64_t *ev = (int64_t *)malloc(2048 * 8), *od = (int64_t *)malloc(2048 * 8);
        uint32_t rng = 0xBEEF01u;
        int wok = 1, w64 = 1, trial;
        if (low && high && o0 && o1 && L && H && q0 && q1 && ev && od) {
            for (trial = 0; trial < 3000 && wok && w64; ++trial) {
                size_t oc, lc, hc, i; exr_result r0, r1; int sb;
                rng = rng * 1664525u + 1013904223u;
                oc = (trial < 100) ? (size_t)trial : (rng % 2000u);
                lc = (oc + 1u) / 2u; hc = oc / 2u; sb = (int)(trial % 32u);
                for (i = 0; i < lc; ++i) { rng = rng * 1664525u + 1013904223u;
                    low[i] = (int32_t)((int32_t)rng >> sb); L[i] = low[i]; }
                for (i = 0; i < hc; ++i) { rng = rng * 1664525u + 1013904223u;
                    high[i] = (int32_t)((int32_t)rng >> sb); H[i] = high[i]; }
                memset(o0, 0x5a, 4096 * 4); memset(o1, 0x5a, 4096 * 4);
                r0 = exr_jph_inverse_53_i32(low, lc, high, hc, o0, oc);
                r1 = jph_inverse_53_i32_neon(low, lc, high, hc, o1, oc, ev, od);
                if (r0 != r1) wok = 0;
                else if (r0 == EXR_SUCCESS && memcmp(o0, o1, oc * 4) != 0) wok = 0;
                jph_inverse_53_i64(L, lc, H, hc, q0, oc);
                jph_inverse_53_i64_neon(L, lc, H, hc, q1, oc, ev, od);
                if (memcmp(q0, q1, oc * 8) != 0) w64 = 0;
            }
        }
        CHECK(wok, "JPH inverse 5/3 1D i32 NEON == scalar");
        CHECK(w64, "JPH inverse 5/3 1D i64 NEON == scalar");
        free(low); free(high); free(o0); free(o1);
        free(L); free(H); free(q0); free(q1); free(ev); free(od);
    }
    {   /* vertical inverse 5/3 (i32 + i64) and forward 5/3 (i64) NEON==scalar. */
        const size_t RWMAX = 130u, RHMAX = 40u, N = 130u * 40u;
        int32_t *t32 = (int32_t *)malloc(N * 4), *ds = (int32_t *)malloc(N * 4);
        int32_t *da = (int32_t *)malloc(N * 4);
        int64_t *t64 = (int64_t *)malloc(N * 8), *vs = (int64_t *)malloc(N * 8);
        int64_t *va = (int64_t *)malloc(N * 8);
        int64_t *fd = (int64_t *)malloc(N * 8), *fs = (int64_t *)malloc(N * 8);
        int64_t *fa = (int64_t *)malloc(N * 8);
        int vi32 = 1, vi64 = 1, ff = 1;
        uint32_t rng = 0x1357abcu;
        size_t trial;
        if (t32 && ds && da && t64 && vs && va && fd && fs && fa) {
            for (trial = 0; trial < 3000 && vi32 && vi64 && ff; ++trial) {
                size_t rw, rh, lh, hh, i, n; int sb; exr_result rs, ra;
                rng = rng * 1664525u + 1013904223u; rw = 1u + (rng % RWMAX);
                rng = rng * 1664525u + 1013904223u; rh = 1u + (rng % RHMAX);
                lh = (rh + 1u) / 2u; hh = rh / 2u; sb = (int)(trial % 32u);
                n = (lh + hh) * rw;
                for (i = 0; i < n; ++i) { rng = rng * 1664525u + 1013904223u;
                    t32[i] = (int32_t)((int32_t)rng >> sb); t64[i] = t32[i]; }
                /* inverse vertical i32 */
                memset(ds, 0x5a, N * 4); memset(da, 0x5a, N * 4);
                rs = exr_jph_inverse_53_vert_i32(t32, rw, lh, hh, ds, rw);
                ra = jph_inverse_53_vert_i32_neon(t32, rw, lh, hh, da, rw);
                if (rs != ra) vi32 = 0;
                else if (rs == EXR_SUCCESS && memcmp(ds, da, n * 4) != 0) vi32 = 0;
                /* inverse vertical i64 */
                memset(vs, 0x5a, N * 8); memset(va, 0x5a, N * 8);
                jph_inverse_53_vert_i64(t64, rw, lh, hh, vs, rw);
                jph_inverse_53_vert_i64_neon(t64, rw, lh, hh, va, rw);
                if (memcmp(vs, va, n * 8) != 0) vi64 = 0;
                /* forward vertical i64 (data interleaved rh rows -> subbands) */
                for (i = 0; i < rh * rw; ++i) { rng = rng * 1664525u + 1013904223u;
                    fd[i] = (int32_t)((int32_t)rng >> sb); }
                jph_forward_53_vert_i64(fd, rw, rw, lh, hh, fs);
                jph_forward_53_vert_i64_neon(fd, rw, rw, lh, hh, fa);
                if (memcmp(fs, fa, n * 8) != 0) ff = 0;
            }
        }
        CHECK(vi32, "JPH inverse 5/3 vertical i32 NEON == scalar");
        CHECK(vi64, "JPH inverse 5/3 vertical i64 NEON == scalar");
        CHECK(ff, "JPH forward 5/3 vertical i64 NEON == scalar");
        free(t32); free(ds); free(da); free(t64); free(vs); free(va);
        free(fd); free(fs); free(fa);
    }
    {   /* forward 5/3 1D i64 NEON: round-trips losslessly through the (already
         * scalar-verified) inverse 1D i64 NEON kernel -> reconstructs the input.
         * (The scalar forward 1D is static; the forward arithmetic is also
         * directly checked scalar-vs-NEON by the vertical test above.) */
        int64_t *src = (int64_t *)malloc(4096 * 8), *rec = (int64_t *)malloc(4096 * 8);
        int64_t *lo = (int64_t *)malloc(2048 * 8), *hi = (int64_t *)malloc(2048 * 8);
        int64_t *ev = (int64_t *)malloc(2048 * 8), *od = (int64_t *)malloc(2048 * 8);
        uint32_t rng = 0x9a7f3u;
        int fok = 1, trial;
        if (src && rec && lo && hi && ev && od) {
            for (trial = 0; trial < 3000 && fok; ++trial) {
                size_t n, nl, nh, i; int sb;
                rng = rng * 1664525u + 1013904223u;
                n = (trial < 100) ? (size_t)trial : (rng % 4000u);
                nl = (n + 1u) / 2u; nh = n / 2u; sb = (int)(trial % 16u);
                for (i = 0; i < n; ++i) { rng = rng * 1664525u + 1013904223u;
                    src[i] = (int32_t)((int32_t)rng >> sb); }
                jph_forward_53_i64_neon(src, n, lo, nl, hi, nh, ev, od);
                jph_inverse_53_i64_neon(lo, nl, hi, nh, rec, n, ev, od);
                if (n && memcmp(src, rec, n * 8) != 0) fok = 0;
            }
        }
        CHECK(fok, "JPH forward 5/3 1D i64 NEON round-trips (fwd->inv)");
        free(src); free(rec); free(lo); free(hi); free(ev); free(od);
    }
#endif
}

/* HTJ2K widths of the form 8k-1: the forward wavelet's vector deinterleave
 * once read one sample past the last row. ASan checks the bounds. */
static void htj2k_odd_width_check(void) {
    static const int widths[] = {7, 15, 23, 31, 63};
    size_t k;
    int ok = 1;
    for (k = 0; k < sizeof(widths) / sizeof(widths[0]); ++k) {
        enum { H = 3 };
        uint16_t plane[63 * H];
        static char name[] = "Y";
        void *images[1];
        exr_channel ch;
        exr_part part;
        exr_image img, got;
        void *buf = NULL;
        size_t n = 0;
        int w = widths[k], i;

        for (i = 0; i < w * H; ++i) plane[i] = (uint16_t)(0x3c00 + i);
        memset(&ch, 0, sizeof(ch));
        memcpy(ch.name, name, sizeof(name));
        ch.pixel_type = EXR_PIXEL_HALF;
        ch.x_sampling = ch.y_sampling = 1;
        images[0] = plane;
        memset(&part, 0, sizeof(part));
        part.header.data_window.max_x = part.header.display_window.max_x = w - 1;
        part.header.data_window.max_y = part.header.display_window.max_y = H - 1;
        part.header.channels = &ch;
        part.header.num_channels = 1;
        part.header.pixel_aspect_ratio = 1.0f;
        part.header.screen_window_width = 1.0f;
        part.width = w;
        part.height = H;
        part.images = images;
        memset(&img, 0, sizeof(img));
        img.parts = &part;
        img.num_parts = 1;
        memset(&got, 0, sizeof(got));
        ok = ok &&
             EXR_OK(exr_save_to_memory(&buf, &n, NULL, &img,
                                       EXR_COMPRESSION_HTJ2K32)) &&
             EXR_OK(exr_load_from_memory(buf, n, NULL, &got)) &&
             images_equal(&img, &got);
        exr_image_free(&got);
        free(buf);
    }
    CHECK(ok, "htj2k odd widths round-trip");
}

#if defined(EXR_USE_THREADS)
/* Multithreading: encode must be byte-deterministic and decode bit-identical
 * regardless of thread count. Exercises scanline (all codecs) + single-level
 * tiled, on the in-memory load/save paths the parallel code targets. */
static void thread_save(exr_image *img, exr_compression comp, int nthreads,
                        void **buf, size_t *sz) {
    exr_set_num_threads(nthreads);
    *buf = NULL;
    *sz = 0;
    (void)exr_save_to_memory(buf, sz, NULL, img, comp);
}

/* HTJ2K through one shared exr_context: the codec keeps scratch buffers on the
 * context, which chunk workers must not share. Many small chunks (256 of
 * 128x32) make the workers hit that cache often. */
static void thread_shared_context_check(void) {
    enum { W = 128, H = 8192 };
    static uint16_t plane[(size_t)W * H];
    static char name[] = "Y";
    void *images[1];
    exr_channel ch;
    exr_part part;
    exr_image img, want;
    exr_context *ctx = exr_context_create(NULL, NULL);
    void *ref = NULL;
    size_t nref = 0, i;
    uint32_t rng = 1;
    int round, same;

    for (i = 0; i < (size_t)W * H; ++i) {
        rng = rng * 1664525u + 1013904223u;
        plane[i] = (uint16_t)((rng >> 24) + i % W);
    }
    memset(&ch, 0, sizeof(ch));
    memcpy(ch.name, name, sizeof(name));
    ch.pixel_type = EXR_PIXEL_HALF;
    ch.x_sampling = ch.y_sampling = 1;
    images[0] = plane;
    memset(&part, 0, sizeof(part));
    part.header.data_window.max_x = part.header.display_window.max_x = W - 1;
    part.header.data_window.max_y = part.header.display_window.max_y = H - 1;
    part.header.channels = &ch;
    part.header.num_channels = 1;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.width = W;
    part.height = H;
    part.images = images;
    memset(&img, 0, sizeof(img));
    img.parts = &part;
    img.num_parts = 1;
    memset(&want, 0, sizeof(want));

    thread_save(&img, EXR_COMPRESSION_HTJ2K32, 1, &ref, &nref);
    same = ctx && ref && EXR_OK(exr_load_from_memory(ref, nref, NULL, &want));
    exr_set_num_threads(16);
    for (round = 0; round < 24 && same; ++round) {
        void *b = NULL;
        size_t nb = 0;
        exr_image got;
        memset(&got, 0, sizeof(got));
        same = EXR_OK(exr_save_to_memory_ctx(ctx, &b, &nb, NULL, &img,
                                             EXR_COMPRESSION_HTJ2K32)) &&
               nb == nref && memcmp(b, ref, nb) == 0 &&
               EXR_OK(exr_load_from_memory_ctx(ctx, b, nb, NULL, &got)) &&
               images_equal(&want, &got);
        exr_image_free(&got);
        free(b);
    }
    CHECK(same, "htj2k threads with a shared context");
    if (same) printf("  ok: htj2k32  shared context, 16 threads\n");
    exr_set_num_threads(1);
    exr_image_free(&want);
    free(ref);
    exr_context_destroy(ctx);
}

/* Outputs over 1 MiB take the writer's parallel chunk assembly. Its bytes must
 * match the serial writer's for scanline (both line orders), tiled and
 * multipart files, and the output size limit must still apply. */
static void thread_assembly_check(void) {
    enum { W = 1024, H = 768 };
    static const exr_compression codecs[] = {EXR_COMPRESSION_NONE,
                                             EXR_COMPRESSION_ZIP};
    static uint16_t plane[(size_t)W * H];
    static char name[] = "Y", left[] = "left", right[] = "right";
    void *images[1];
    exr_channel ch;
    exr_part parts[2];
    exr_image img;
    uint32_t rng = 7;
    size_t i, k;
    int layout, same = 1;

    for (i = 0; i < (size_t)W * H; ++i) {
        rng = rng * 1664525u + 1013904223u;
        plane[i] = (uint16_t)(rng >> 16); /* noise: stays over 1 MiB */
    }
    memset(&ch, 0, sizeof(ch));
    memcpy(ch.name, name, sizeof(name));
    ch.pixel_type = EXR_PIXEL_HALF;
    ch.x_sampling = ch.y_sampling = 1;
    images[0] = plane;
    memset(parts, 0, sizeof(parts));
    for (k = 0; k < 2; ++k) {
        exr_header *h = &parts[k].header;
        h->data_window.max_x = h->display_window.max_x = W - 1;
        h->data_window.max_y = h->display_window.max_y = H - 1;
        h->channels = &ch;
        h->num_channels = 1;
        h->pixel_aspect_ratio = 1.0f;
        h->screen_window_width = 1.0f;
        parts[k].width = W;
        parts[k].height = H;
        parts[k].images = images;
    }
    memcpy(parts[0].header.name, left, sizeof(left));
    memcpy(parts[1].header.name, right, sizeof(right));

    /* 0 increasing Y, 1 decreasing Y, 2 tiled, 3 two parts */
    for (layout = 0; layout < 4 && same; ++layout) {
        exr_header *h = &parts[0].header;
        h->line_order = layout == 1 ? EXR_LINEORDER_DECREASING_Y
                                    : EXR_LINEORDER_INCREASING_Y;
        h->tiled = layout == 2;
        h->part_type = layout == 2 ? EXR_PART_TILED : EXR_PART_SCANLINE;
        h->tile_x_size = h->tile_y_size = layout == 2 ? 64 : 0;
        memset(&img, 0, sizeof(img));
        img.parts = parts;
        img.num_parts = layout == 3 ? 2 : 1;
        for (k = 0; k < sizeof(codecs) / sizeof(codecs[0]) && same; ++k) {
            void *one = NULL, *many = NULL;
            size_t none = 0, nmany = 0;
            thread_save(&img, codecs[k], 1, &one, &none);
            thread_save(&img, codecs[k], 16, &many, &nmany);
            same = one && many && none == nmany && none > (1u << 20) &&
                   memcmp(one, many, none) == 0;
            free(one);
            free(many);
        }
    }
    CHECK(same, "threaded assembly matches the serial writer");

    {
        exr_context *ctx = exr_context_create(NULL, NULL);
        void *b = NULL;
        size_t nb = 0;
        img.num_parts = 1;
        exr_set_num_threads(16);
        CHECK(ctx && EXR_OK(exr_context_set_max_file_bytes(ctx, 1u << 20)) &&
              exr_save_to_memory_ctx(ctx, &b, &nb, NULL, &img,
                                     EXR_COMPRESSION_NONE) ==
                  EXR_ERROR_LIMIT_EXCEEDED && !b,
              "threaded assembly honours the file size limit");
        CHECK(ctx && EXR_OK(exr_context_set_max_file_bytes(ctx, 1u << 20)) &&
              exr_save_to_memory_ctx(ctx, &b, &nb, NULL, &img,
                                     EXR_COMPRESSION_ZIP) ==
                  EXR_ERROR_LIMIT_EXCEEDED && !b,
              "threaded assembly honours the limit for compressed chunks");
        exr_context_destroy(ctx);
    }
    if (same) printf("  ok: assembly  scanline/decreasing/tiled/multipart\n");
    exr_set_num_threads(1);
}

#if defined(__unix__)
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    exr_image *img;
    const void *ref;
    size_t nref;
    int ok;
} pool_caller;

static void *pool_caller_run(void *arg) {
    pool_caller *c = (pool_caller *)arg;
    int i;
    c->ok = 1;
    for (i = 0; i < 25 && c->ok; ++i) {
        void *b = NULL;
        size_t n = 0;
        exr_image got;
        memset(&got, 0, sizeof(got));
        c->ok = EXR_OK(exr_save_to_memory(&b, &n, NULL, c->img,
                                          EXR_COMPRESSION_ZIP)) &&
                n == c->nref && memcmp(b, c->ref, n) == 0 &&
                EXR_OK(exr_load_from_memory(b, n, NULL, &got)) &&
                images_equal(c->img, &got);
        exr_image_free(&got);
        free(b);
    }
    return NULL;
}

/* The persistent pool: calls from several user threads at once (all but one find
 * it busy), release and restart, and use in a forked child. */
static void thread_pool_check(void) {
    enum { W = 256, H = 256, N = 4 };
    static uint16_t plane[(size_t)W * H];
    static char name[] = "Y";
    void *images[1];
    exr_channel ch;
    exr_part part;
    exr_image img;
    pool_caller callers[N];
    pthread_t threads[N];
    void *ref = NULL;
    size_t nref = 0, i;
    int k, started = 0, ok;

    for (i = 0; i < (size_t)W * H; ++i) plane[i] = (uint16_t)(i * 7u);
    memset(&ch, 0, sizeof(ch));
    memcpy(ch.name, name, sizeof(name));
    ch.pixel_type = EXR_PIXEL_HALF;
    ch.x_sampling = ch.y_sampling = 1;
    images[0] = plane;
    memset(&part, 0, sizeof(part));
    part.header.data_window.max_x = part.header.display_window.max_x = W - 1;
    part.header.data_window.max_y = part.header.display_window.max_y = H - 1;
    part.header.channels = &ch;
    part.header.num_channels = 1;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.width = W;
    part.height = H;
    part.images = images;
    memset(&img, 0, sizeof(img));
    img.parts = &part;
    img.num_parts = 1;

    thread_save(&img, EXR_COMPRESSION_ZIP, 1, &ref, &nref);
    exr_set_num_threads(8);
    for (k = 0; k < N; ++k) {
        callers[k].img = &img;
        callers[k].ref = ref;
        callers[k].nref = nref;
        callers[k].ok = 0;
        if (pthread_create(&threads[k], NULL, pool_caller_run, &callers[k]))
            break;
        ++started;
    }
    ok = ref && started == N;
    for (k = 0; k < started; ++k) {
        pthread_join(threads[k], NULL);
        ok = ok && callers[k].ok;
    }
    CHECK(ok, "thread pool with concurrent callers");

    for (k = 0, ok = 1; k < 5 && ok; ++k) {
        exr_set_num_threads(1); /* releases the workers */
        exr_set_num_threads(2 + k * 3);
        callers[0].ok = 0;
        pool_caller_run(&callers[0]);
        ok = callers[0].ok;
    }
    CHECK(ok, "thread pool release and restart");

#if !defined(__SANITIZE_THREAD__) /* TSan refuses threads after fork */
    {
        int status = 0;
        pid_t pid;
        fflush(NULL);
        pid = fork();
        if (pid == 0) {
            pool_caller_run(&callers[0]);
            _exit(callers[0].ok ? 0 : 1);
        }
        CHECK(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
              WEXITSTATUS(status) == 0, "thread pool in a forked child");
    }
#endif
    if (ok) printf("  ok: pool      concurrent callers, restart, fork\n");
    exr_set_num_threads(1);
    free(ref);
}
#endif /* __unix__ */

/* Large zeroed blocks are cleared by the workers: every byte must still be
 * zero, including the last partial piece. */
void *exr_calloc(const exr_allocator *a, size_t count, size_t size);

static void *poison_alloc(void *user, size_t size) {
    void *p = malloc(size);
    (void)user;
    if (p) memset(p, 0xAA, size);
    return p;
}

static void poison_free(void *user, void *ptr) {
    (void)user;
    free(ptr);
}

static void thread_zeroing_check(void) {
    const exr_allocator a = {NULL, poison_alloc, poison_free};
    static const size_t sizes[] = {(size_t)4u << 20, ((size_t)9u << 20) + 12345u};
    size_t k, i;
    int ok = 1;
    exr_set_num_threads(16);
    for (k = 0; k < sizeof(sizes) / sizeof(sizes[0]) && ok; ++k) {
        uint8_t *p = (uint8_t *)exr_calloc(&a, sizes[k], 1);
        ok = p != NULL;
        for (i = 0; ok && i < sizes[k]; ++i) ok = p[i] == 0;
        free(p);
    }
    CHECK(ok, "threaded zeroing covers the whole block");
    exr_set_num_threads(1);
}

static void thread_tests(const char *path) {
    static const exr_compression codecs[] = {
        EXR_COMPRESSION_NONE, EXR_COMPRESSION_RLE, EXR_COMPRESSION_ZIPS,
        EXR_COMPRESSION_ZIP,  EXR_COMPRESSION_PIZ, EXR_COMPRESSION_PXR24,
        EXR_COMPRESSION_B44};
    static const char *names[] = {"none", "rle", "zips", "zip",
                                  "piz",  "pxr24", "b44"};
    exr_image src;
    size_t i;

    memset(&src, 0, sizeof(src));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        g_fail++;
        printf("  FAIL: %s load (threads)\n", path);
        return;
    }

    for (i = 0; i < sizeof(codecs) / sizeof(codecs[0]); ++i) {
        void *a = NULL, *b = NULL;
        size_t na = 0, nb = 0;
        exr_image d1, d4;
        thread_save(&src, codecs[i], 1, &a, &na);
        thread_save(&src, codecs[i], 4, &b, &nb);
        CHECK(a && b && na == nb && memcmp(a, b, na) == 0, names[i]);
        /* decode the (serial-encoded) bytes serially and with 4 workers */
        memset(&d1, 0, sizeof(d1));
        memset(&d4, 0, sizeof(d4));
        exr_set_num_threads(1);
        (void)exr_load_from_memory(a, na, NULL, &d1);
        exr_set_num_threads(4);
        (void)exr_load_from_memory(a, na, NULL, &d4);
        CHECK(images_equal(&d1, &d4), names[i]);
        printf("  ok: scanline %s  enc-deterministic + decode parity\n",
               names[i]);
        exr_image_free(&d1);
        exr_image_free(&d4);
        free(a);
        free(b);
    }

    /* single-level tiled (77 tiles for 660x440 @ 64) */
    src.parts[0].header.tiled = 1;
    src.parts[0].header.part_type = EXR_PART_TILED;
    src.parts[0].header.tile_x_size = 64;
    src.parts[0].header.tile_y_size = 64;
    src.parts[0].header.level_mode = EXR_TILE_ONE_LEVEL;
    src.parts[0].header.rounding_mode = EXR_TILE_ROUND_DOWN;
    {
        void *a = NULL, *b = NULL;
        size_t na = 0, nb = 0;
        exr_image t1, t4;
        thread_save(&src, EXR_COMPRESSION_ZIP, 1, &a, &na);
        thread_save(&src, EXR_COMPRESSION_ZIP, 4, &b, &nb);
        CHECK(a && b && na == nb && memcmp(a, b, na) == 0, "tiled zip enc");
        memset(&t1, 0, sizeof(t1));
        memset(&t4, 0, sizeof(t4));
        exr_set_num_threads(1);
        (void)exr_load_from_memory(a, na, NULL, &t1);
        exr_set_num_threads(4);
        (void)exr_load_from_memory(a, na, NULL, &t4);
        CHECK(images_equal(&t1, &t4), "tiled zip decode parity");
        printf("  ok: tiled zip  enc-deterministic + decode parity\n");
        exr_image_free(&t1);
        exr_image_free(&t4);
        free(a);
        free(b);
    }

    /* mipmap + ripmap level generation: the parallel downsample must be
     * bit-deterministic, so a 1-thread and a 4-thread save produce identical
     * bytes (asakusa's level 1+ rows clear the dh>=64 parallel threshold). */
    {
        int modes[2] = {EXR_TILE_MIPMAP_LEVELS, EXR_TILE_RIPMAP_LEVELS};
        const char *mn[2] = {"mipmap", "ripmap"};
        int m;
        for (m = 0; m < 2; ++m) {
            void *a = NULL, *b = NULL;
            size_t na = 0, nb = 0;
            src.parts[0].header.level_mode = modes[m];
            thread_save(&src, EXR_COMPRESSION_ZIP, 1, &a, &na);
            thread_save(&src, EXR_COMPRESSION_ZIP, 4, &b, &nb);
            CHECK(a && b && na == nb && na > 0 && memcmp(a, b, na) == 0, mn[m]);
            printf("  ok: %s level gen  enc-deterministic (parallel downsample)\n",
                   mn[m]);
            free(a);
            free(b);
        }
    }

    exr_set_num_threads(1);
    exr_image_free(&src);
    thread_shared_context_check();
    thread_assembly_check();
    thread_zeroing_check();
#if defined(__unix__)
    thread_pool_check();
#endif
}

/* Deep encode: the parallel per-block compress must be byte-deterministic, so a
 * 1-thread and a 4-thread save produce identical bytes, for both the scanline
 * (emit_deep_scanlines) and tiled (emit_deep_tile_level) writers. */
static void deep_encode_thread_check(const char *path) {
    exr_image src;
    void *a1 = NULL, *a4 = NULL;
    size_t n1 = 0, n4 = 0;
    int pass = 1;
    memset(&src, 0, sizeof(src));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src)) || !src.parts[0].is_deep) {
        printf("  skip: %s (deep encode threads)\n", path);
        exr_image_free(&src);
        return;
    }
    exr_set_num_threads(1);
    (void)exr_save_to_memory(&a1, &n1, NULL, &src, EXR_COMPRESSION_ZIPS);
    exr_set_num_threads(4);
    (void)exr_save_to_memory(&a4, &n4, NULL, &src, EXR_COMPRESSION_ZIPS);
    pass = a1 && a4 && n1 == n4 && n1 > 0 && memcmp(a1, a4, n1) == 0;
    CHECK(pass, "deep scanline encode deterministic (1 vs 4 threads)");
    free(a1); free(a4); a1 = a4 = NULL; n1 = n4 = 0;

    /* deep tiled (one level, 32x32 tiles) */
    src.parts[0].header.tiled = 1;
    src.parts[0].header.part_type = EXR_PART_DEEP_TILED;
    src.parts[0].header.tile_x_size = 32;
    src.parts[0].header.tile_y_size = 32;
    src.parts[0].header.level_mode = EXR_TILE_ONE_LEVEL;
    src.parts[0].header.rounding_mode = EXR_TILE_ROUND_DOWN;
    exr_set_num_threads(1);
    (void)exr_save_to_memory(&a1, &n1, NULL, &src, EXR_COMPRESSION_ZIPS);
    exr_set_num_threads(4);
    (void)exr_save_to_memory(&a4, &n4, NULL, &src, EXR_COMPRESSION_ZIPS);
    pass = a1 && a4 && n1 == n4 && n1 > 0 && memcmp(a1, a4, n1) == 0;
    CHECK(pass, "deep tiled encode deterministic (1 vs 4 threads)");
    if (pass)
        printf("  ok: deep encode 1-vs-4 deterministic (scanline + tiled)\n");
    free(a1); free(a4);
    exr_set_num_threads(1);
    exr_image_free(&src);
}
#endif /* EXR_USE_THREADS */

/* Spectral: channel-name helpers, emissive cube round-trip, custom-attribute
 * round-trip through the writer. */
static void spectral_tests(void) {
    char nm[64];
    float wl;

    /* name format + parse (comma decimal, 6 fractional digits) */
    exr_spectral_channel_name(nm, sizeof(nm), EXR_SPECTRUM_EMISSIVE, 0, 550.0f);
    CHECK(strcmp(nm, "S0.550,000000nm") == 0, "spectral emissive name format");
    exr_spectral_channel_name(nm, sizeof(nm), EXR_SPECTRUM_REFLECTIVE, 0, 700.0f);
    CHECK(strcmp(nm, "T.700,000000nm") == 0, "spectral reflective name format");
    wl = exr_spectral_channel_wavelength("S0.550,000000nm");
    CHECK(wl > 549.9f && wl < 550.1f, "spectral wavelength parse");
    CHECK(exr_spectral_channel_stokes("S2.480,000000nm") == 2, "stokes parse");
    CHECK(exr_spectral_channel_stokes("T.480,000000nm") == -1, "reflective stokes -1");
    CHECK(exr_is_spectral_channel("S0.480,000000nm") == 1, "is-spectral-channel");
    CHECK(exr_is_spectral_channel("R") == 0, "non-spectral channel");

    /* build a 3x2 emissive image with 4 wavelengths, save, reload, compare */
    {
        const int W = 3, H = 2, NWL = 4;
        float wls[4] = {480.0f, 550.0f, 620.0f, 700.0f};
        float *samples = (float *)malloc((size_t)NWL * W * H * sizeof(float));
        exr_image img;
        void *blob = NULL;
        size_t blob_size = 0;
        exr_spectral_image spec;
        int k, p, ok = 1;

        for (k = 0; k < NWL; ++k)
            for (p = 0; p < W * H; ++p)
                samples[(size_t)k * W * H + p] = (float)(k * 100 + p) * 0.5f;

        memset(&img, 0, sizeof(img));
        CHECK(EXR_OK(exr_spectral_setup_emissive(NULL, W, H, NWL, wls, samples,
                                                 "W.m^-2.sr^-1", &img)),
              "spectral setup emissive");
        CHECK(EXR_OK(exr_save_to_memory(&blob, &blob_size, NULL, &img,
                                        EXR_COMPRESSION_ZIP)),
              "spectral save to memory");
        exr_image_free(&img);

        memset(&spec, 0, sizeof(spec));
        CHECK(EXR_OK(exr_spectral_load_from_memory(blob, blob_size, NULL, &spec)),
              "spectral load from memory");
        CHECK(spec.type == EXR_SPECTRUM_EMISSIVE, "reloaded spectrum type emissive");
        CHECK(spec.num_wavelengths == NWL && spec.width == W && spec.height == H,
              "reloaded spectral dimensions");
        CHECK(strcmp(spec.units, "W.m^-2.sr^-1") == 0, "reloaded spectral units");
        for (k = 0; k < spec.num_wavelengths; ++k)
            if (spec.wavelengths[k] < wls[k] - 0.5f ||
                spec.wavelengths[k] > wls[k] + 0.5f)
                ok = 0;
        CHECK(ok, "reloaded wavelengths sorted + correct");
        ok = 1;
        for (k = 0; k < NWL; ++k)
            for (p = 0; p < W * H; ++p) {
                float got = exr_spectral_sample(&spec, 0, k, p % W, p / W);
                float want = (float)(k * 100 + p) * 0.5f;
                if (got < want - 0.01f || got > want + 0.01f) ok = 0;
            }
        CHECK(ok, "reloaded spectral samples match");
        {
            float ps[4];
            int n = exr_spectral_pixel(&spec, 0, 1, 0, ps); /* pixel index p=1 */
            CHECK(n == NWL && ps[0] == 0.5f && ps[1] == 50.5f,
                  "per-pixel spectrum extract");
        }
        exr_spectral_image_free(&spec);
        free(samples);
        free(blob);
    }

    /* Subsampled spectral channel: make the 550nm plane 2x2-subsampled, save,
     * reload, and confirm it point-expands to full resolution. */
    {
        const int W = 4, H = 4, NWL = 4;
        float wls[4] = {480.0f, 550.0f, 620.0f, 700.0f};
        float *samples = (float *)malloc((size_t)NWL * W * H * sizeof(float));
        exr_image img;
        void *blob = NULL;
        size_t blob_size = 0;
        exr_spectral_image spec;
        float grid[4]; /* 2x2 subsampled plane for the 550nm channel */
        int x, y, ok = 1;
        size_t i;

        for (i = 0; i < (size_t)NWL * W * H; ++i) samples[i] = (float)i;
        memset(&img, 0, sizeof(img));
        if (EXR_OK(exr_spectral_setup_emissive(NULL, W, H, NWL, wls, samples,
                                               "W.m^-2.sr^-1", &img))) {
            /* channel 1 == 550nm: replace its full plane with a 2x2 grid. */
            grid[0] = 10.0f; grid[1] = 20.0f; grid[2] = 30.0f; grid[3] = 40.0f;
            free(img.parts[0].images[1]);
            img.parts[0].images[1] = malloc(sizeof(grid));
            memcpy(img.parts[0].images[1], grid, sizeof(grid));
            img.parts[0].header.channels[1].x_sampling = 2;
            img.parts[0].header.channels[1].y_sampling = 2;

            CHECK(EXR_OK(exr_save_to_memory(&blob, &blob_size, NULL, &img,
                                            EXR_COMPRESSION_ZIP)),
                  "subsampled spectral save");
            exr_image_free(&img);

            memset(&spec, 0, sizeof(spec));
            CHECK(EXR_OK(exr_spectral_load_from_memory(blob, blob_size, NULL,
                                                       &spec)),
                  "subsampled spectral load (no longer rejected)");
            for (y = 0; y < H; ++y)
                for (x = 0; x < W; ++x) {
                    float got = exr_spectral_sample(&spec, 0, 1, x, y);
                    float want = grid[(y / 2) * 2 + (x / 2)];
                    if (got < want - 0.01f || got > want + 0.01f) ok = 0;
                }
            CHECK(ok, "subsampled 550nm plane point-expanded to full res");
            exr_spectral_image_free(&spec);
            free(blob);
        } else {
            CHECK(0, "subsampled spectral setup");
            exr_image_free(&img);
        }
        free(samples);
    }

    /* Hostile amplification: a 16384^2 polarised image whose channels are
     * 64x64-subsampled is tiny on disk and as decoded planes, but its four
     * full-resolution float cubes would be 4 GiB. The load must refuse it
     * against the image limit instead of allocating. */
    {
        enum { BW = 2, BH = 2, BNWL = 2, BIG = 16384, SS = 64 };
        float bwls[BNWL] = {450.0f, 550.0f};
        float bsamples[BNWL * BW * BH];
        exr_image img;
        exr_spectral_image spec;
        void *blob = NULL;
        size_t blob_size = 0, plane = (size_t)(BIG / SS) * (BIG / SS);
        int c, ok = 1;
        memset(bsamples, 0, sizeof(bsamples));
        memset(&img, 0, sizeof(img));
        if (EXR_OK(exr_spectral_setup_emissive(NULL, BW, BH, BNWL, bwls, bsamples,
                                               "W.m^-2.sr^-1", &img))) {
            exr_part *pt = &img.parts[0];
            pt->width = pt->height = BIG;
            pt->header.data_window.max_x = pt->header.data_window.max_y = BIG - 1;
            pt->header.display_window = pt->header.data_window;
            pt->header.channels[1].name[1] = '1'; /* S1.* => polarised */
            for (c = 0; c < pt->header.num_channels; ++c) {
                pt->header.channels[c].x_sampling = SS;
                pt->header.channels[c].y_sampling = SS;
                free(pt->images[c]);
                pt->images[c] = calloc(plane, pt->header.channels[c].pixel_type ==
                                                      EXR_PIXEL_HALF ? 2 : 4);
                if (!pt->images[c]) ok = 0;
            }
            ok = ok && EXR_OK(exr_save_to_memory(&blob, &blob_size, NULL, &img,
                                                 EXR_COMPRESSION_ZIP));
            CHECK(ok, "amplified spectral save");
            exr_image_free(&img);
            if (ok) {
                exr_result rc = exr_spectral_load_from_memory(blob, blob_size,
                                                              NULL, &spec);
                CHECK(rc == EXR_ERROR_LIMIT_EXCEEDED,
                      "amplified spectral load refused by image limit");
                CHECK(!spec.wavelengths && !spec.stokes[0] && !spec.stokes[3],
                      "refused spectral load owns nothing");
            }
            free(blob);
        } else {
            CHECK(0, "amplified spectral setup");
        }
    }

    /* Hostile channel names never yield non-finite or digitless wavelengths. */
    {
        char nm[EXR_MAX_NAME];
        size_t i;
        CHECK(exr_spectral_channel_wavelength("S0.nm") < 0.0f,
              "digitless spectral name rejected");
        nm[0] = 'S'; nm[1] = '0'; nm[2] = '.';
        for (i = 3; i < 3 + 60; ++i) nm[i] = '9';
        nm[i++] = 'n'; nm[i++] = 'm'; nm[i] = 0;
        CHECK(exr_spectral_channel_wavelength(nm) < 0.0f,
              "overflowing spectral wavelength rejected");
    }

    /* Strict spectral-EXR layout grammar: {S0..S3|T}.digits[,digits]nm<end>. */
    CHECK(exr_spectral_channel_wavelength("T.400nm") == 400.0f, "integer wavelength");
    CHECK(exr_spectral_channel_wavelength("T.400,5nm") == 400.5f, "comma fraction");
    CHECK(exr_spectral_channel_wavelength("T.400.5nm") < 0.0f, "dot separator rejected");
    CHECK(exr_spectral_channel_wavelength("T.400nmX") < 0.0f, "trailing bytes rejected");
    CHECK(exr_spectral_channel_wavelength("T.+400nm") < 0.0f, "sign rejected");
    CHECK(exr_spectral_channel_wavelength("S4.400nm") < 0.0f, "stokes > 3 rejected");
    CHECK(exr_spectral_channel_wavelength("T.400um") < 0.0f, "non-nm unit rejected");
}

/* Fourier-coefficient (HTJ2K) spectral compression, after Fichet & Peters,
 * JCGT 2025: lossless-coefficient round trip, quantised curve, subsampling,
 * hostile attribute payloads. */
static double fourier_max_err(const exr_spectral_image *a, const exr_spectral_image *b) {
    size_t n = (size_t)a->width * a->height * a->num_wavelengths, i;
    double m = 0.0;
    int s;
    for (s = 0; s < 4; ++s) {
        if (!a->stokes[s] || !b->stokes[s]) continue;
        for (i = 0; i < n; ++i) {
            double e = fabs((double)a->stokes[s][i] - (double)b->stokes[s][i]);
            if (e > m) m = e;
        }
    }
    return m;
}

static int fourier_roundtrip(const exr_spectral_image *src,
                             const exr_spectral_fourier_params *p, exr_compression comp,
                             exr_spectral_image *back, void **data, size_t *size) {
    exr_image img;
    *data = NULL;
    *size = 0;
    if (exr_spectral_fourier_setup(NULL, src, p, &img) != EXR_SUCCESS) return 0;
    if (exr_save_to_memory(data, size, NULL, &img, comp) != EXR_SUCCESS) {
        exr_image_free(&img);
        return 0;
    }
    exr_image_free(&img);
    return exr_spectral_load_from_memory(*data, *size, NULL, back) == EXR_SUCCESS;
}

/* Replace one Fourier metadata attribute on a freshly encoded image, save it,
 * and load it back. `*prepared` is 1 only when the malformed file was actually
 * produced, so a setup/save failure cannot count as a rejection. */
static exr_result fourier_load_with_attr(const exr_spectral_image *src,
                                         const exr_spectral_fourier_params *params,
                                         const char *name, const char *type,
                                         const void *attr, uint32_t size,
                                         exr_spectral_image *back,
                                         int *prepared) {
    exr_image img;
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    *prepared = 0;
    memset(back, 0, sizeof(*back));
    if (exr_spectral_fourier_setup(NULL, src, params, &img) != EXR_SUCCESS)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (exr_header_set_attribute(NULL, &img.parts[0].header, name, type,
                                 attr, size) != EXR_SUCCESS) {
        exr_image_free(&img);
        return EXR_ERROR_INVALID_ARGUMENT;
    }
    rc = exr_save_to_memory(&buf, &sz, NULL, &img, EXR_COMPRESSION_ZIP);
    exr_image_free(&img);
    if (!EXR_OK(rc)) {
        free(buf);
        return rc;
    }
    *prepared = 1;
    rc = exr_spectral_load_from_memory(buf, sz, NULL, back);
    free(buf);
    return rc;
}

static void spectral_fourier_tests(void) {
    enum { W = 8, H = 6, NW = 23 };
    float wls[NW], cube[NW * W * H];
    exr_spectral_image src, back;
    exr_spectral_fourier_params p;
    void *data = NULL;
    size_t size = 0, i;
    int k, x, y;

    /* Smooth emissive spectra plus a black (c0 = 0) pixel; uneven spacing. */
    for (k = 0; k < NW; ++k) wls[k] = 380.0f + 17.5f * k + (k % 3) * 1.25f;
    for (y = 0; y < H; ++y)
        for (x = 0; x < W; ++x)
            for (k = 0; k < NW; ++k) {
                double t = (double)k / (NW - 1);
                double v = 0.2 + 0.6 * x / W * t + 0.3 * y / H * (1.0 - t) * (1.0 - t) +
                           0.05 * ((x + k) % 4);
                cube[(size_t)k * W * H + (size_t)y * W + x] =
                    (x == 0 && y == 0) ? 0.0f : (float)(v * (1 + y));
            }
    memset(&src, 0, sizeof(src));
    src.width = W;
    src.height = H;
    src.type = EXR_SPECTRUM_EMISSIVE;
    src.num_wavelengths = NW;
    src.wavelengths = wls;
    src.stokes[0] = cube;
    memcpy(src.units, "W.m^-2.sr^-1", 13);

    /* Unquantised FLOAT coefficients: exact up to float rounding. */
    exr_spectral_fourier_default_params(&p);
    p.ac_bits = 0;
    CHECK(fourier_roundtrip(&src, &p, EXR_COMPRESSION_HTJ2K256, &back, &data, &size),
          "fourier lossless round trip");
    if (back.stokes[0]) {
        CHECK(back.type == EXR_SPECTRUM_EMISSIVE && back.num_wavelengths == NW &&
                  back.width == W && back.height == H,
              "fourier geometry");
        CHECK(fourier_max_err(&src, &back) < 1e-4, "fourier lossless max error");
        CHECK(fabsf(back.wavelengths[7] - wls[7]) == 0.0f, "fourier wavelengths");
        CHECK(strcmp(back.units, "W.m^-2.sr^-1") == 0, "fourier emissive units");
        CHECK(back.stokes[0][0] == 0.0f, "fourier black pixel");
    }
    exr_spectral_image_free(&back);
    free(data);

    /* Quantised sigmoid curve, HTJ2K32: bounded error. */
    p.ac_bits = 12;
    p.ac_bits_last = 5;
    CHECK(fourier_roundtrip(&src, &p, EXR_COMPRESSION_HTJ2K32, &back, &data, &size),
          "fourier quantised round trip");
    if (back.stokes[0]) CHECK(fourier_max_err(&src, &back) < 0.05, "fourier quantised error");
    exr_spectral_image_free(&back);
    free(data);

    /* HALF DC + subsampled AC, ZIP. */
    p.dc_pixel_type = EXR_PIXEL_HALF;
    p.ac_subsample = 2;
    CHECK(fourier_roundtrip(&src, &p, EXR_COMPRESSION_ZIP, &back, &data, &size),
          "fourier subsampled round trip");
    if (back.stokes[0]) /* Values reach ~6 and vary per pixel; 2x2 AC subsampling smooths that. */
        CHECK(fourier_max_err(&src, &back) < 1.0, "fourier subsampled error");
    exr_spectral_image_free(&back);

    /* Hostile payloads: corrupt the range vector and the bits vector in the
     * serialised header; loads must fail cleanly or stay finite. */
    if (data) {
        static const char *keys[] = {"spectralFourierRange.S0", "spectralFourierACBits",
                                     "spectralFourierWavelengths"};
        unsigned char *b = (unsigned char *)data;
        size_t kk;
        for (kk = 0; kk < sizeof(keys) / sizeof(keys[0]); ++kk) {
            size_t kl = strlen(keys[kk]);
            for (i = 0; i + kl < size; ++i)
                if (memcmp(b + i, keys[kk], kl + 1) == 0) {
                    unsigned char *val = b + i + kl + 1 + strlen((char *)b + i + kl + 1) + 1 + 4;
                    unsigned char saved[8];
                    exr_result rc;
                    memcpy(saved, val, 8);
                    memset(val, 0xff, 8); /* NaN floats */
                    rc = exr_spectral_load_from_memory(data, size, NULL, &back);
                    CHECK(rc != EXR_SUCCESS, "fourier hostile attribute rejected");
                    exr_spectral_image_free(&back);
                    memcpy(val, saved, 8);
                    break;
                }
        }
    }
    free(data);

    /* Invalid parameters / inputs. */
    {
        exr_image img;
        exr_spectral_fourier_default_params(&p);
        p.ac_bits = 15;
        CHECK(exr_spectral_fourier_setup(NULL, &src, &p, &img) == EXR_ERROR_INVALID_ARGUMENT,
              "fourier ac_bits > 14 rejected");
        exr_spectral_fourier_default_params(&p);
        src.type = (exr_spectrum_type)7;
        CHECK(exr_spectral_fourier_setup(NULL, &src, &p, &img) == EXR_ERROR_INVALID_ARGUMENT,
              "fourier unknown spectrum type rejected");
        src.type = EXR_SPECTRUM_EMISSIVE;
        exr_spectral_fourier_default_params(&p);
        src.num_wavelengths = 1;
        CHECK(exr_spectral_fourier_setup(NULL, &src, &p, &img) == EXR_ERROR_INVALID_ARGUMENT,
              "fourier single band rejected");
        src.num_wavelengths = NW;
        {
            float saved = wls[3];
            wls[3] = wls[2];
            CHECK(exr_spectral_fourier_setup(NULL, &src, &p, &img) == EXR_ERROR_INVALID_ARGUMENT,
                  "fourier non-increasing wavelengths rejected");
            wls[3] = saved;
        }
    }

    /* Polarised data: all four Stokes planes and the handedness attribute
     * survive the round trip. */
    {
        enum { PW = 5, PH = 4, PNW = 9 };
        float pw[PNW], pcube[4][PNW * PW * PH];
        exr_spectral_image psrc, pback;
        exr_spectral_fourier_params pp;
        void *pdata = NULL;
        size_t psize = 0;
        int st, k, x, y;
        for (k = 0; k < PNW; ++k) pw[k] = 450.0f + 30.0f * k;
        for (st = 0; st < 4; ++st)
            for (y = 0; y < PH; ++y)
                for (x = 0; x < PW; ++x)
                    for (k = 0; k < PNW; ++k) {
                        double t = (double)k / (PNW - 1);
                        pcube[st][(size_t)k * PW * PH + (size_t)y * PW + x] =
                            (float)((st == 0 ? 1.0 : 0.25 * (st == 1 ? 1 : -1)) *
                                    (0.4 + 0.2 * t + 0.03 * ((x + y + st) % 5)));
                    }
        memset(&psrc, 0, sizeof(psrc));
        psrc.width = PW; psrc.height = PH; psrc.num_wavelengths = PNW;
        psrc.type = EXR_SPECTRUM_POLARISED;
        psrc.wavelengths = pw;
        for (st = 0; st < 4; ++st) psrc.stokes[st] = pcube[st];
        memcpy(psrc.handedness, "right", 6);
        exr_spectral_fourier_default_params(&pp);
        pp.ac_bits = 0;
        CHECK(fourier_roundtrip(&psrc, &pp, EXR_COMPRESSION_ZIP, &pback,
                                &pdata, &psize),
              "fourier polarised round trip");
        if (pback.stokes[0]) {
            CHECK(pback.type == EXR_SPECTRUM_POLARISED &&
                      pback.num_wavelengths == PNW &&
                      pback.width == PW && pback.height == PH,
                  "fourier polarised geometry");
            CHECK(strcmp(pback.handedness, "right") == 0,
                  "fourier polarised handedness");
            CHECK(fourier_max_err(&psrc, &pback) < 1e-3,
                  "fourier polarised all-stokes error");
        }
        exr_spectral_image_free(&pback);
        free(pdata);
    }

    /* Odd dimensions disable 2x2 AC subsampling (OpenEXR sampling must divide
     * the data window) and still round-trip. */
    {
        enum { OW = 7, OH = 5, ONW = 6 };
        float owl[ONW], ocube[ONW * OW * OH];
        exr_spectral_image osrc, oback;
        exr_spectral_fourier_params op;
        exr_image oimg;
        void *odata = NULL;
        size_t osize = 0;
        int k, x, y, ci, all_full = 1;
        for (k = 0; k < ONW; ++k) owl[k] = 410.0f + 25.0f * k;
        for (y = 0; y < OH; ++y)
            for (x = 0; x < OW; ++x)
                for (k = 0; k < ONW; ++k)
                    ocube[(size_t)k * OW * OH + (size_t)y * OW + x] =
                        (float)(0.5 + 0.1 * x + 0.2 * k + 0.03 * y * k);
        memset(&osrc, 0, sizeof(osrc));
        osrc.width = OW; osrc.height = OH; osrc.num_wavelengths = ONW;
        osrc.type = EXR_SPECTRUM_REFLECTIVE;
        osrc.wavelengths = owl; osrc.stokes[0] = ocube;
        exr_spectral_fourier_default_params(&op);
        op.ac_bits = 0;
        op.ac_subsample = 2;
        CHECK(exr_spectral_fourier_setup(NULL, &osrc, &op, &oimg) == EXR_SUCCESS,
              "fourier odd-size setup");
        if (oimg.num_parts == 1) {
            for (ci = 1; ci < oimg.parts[0].header.num_channels; ++ci)
                if (oimg.parts[0].header.channels[ci].x_sampling != 1 ||
                    oimg.parts[0].header.channels[ci].y_sampling != 1)
                    all_full = 0;
        } else {
            all_full = 0;
        }
        CHECK(all_full, "fourier odd-size disables subsampling");
        exr_image_free(&oimg);
        CHECK(fourier_roundtrip(&osrc, &op, EXR_COMPRESSION_ZIP, &oback,
                                &odata, &osize),
              "fourier odd-size round trip");
        if (oback.stokes[0])
            CHECK(fourier_max_err(&osrc, &oback) < 1e-3,
                  "fourier odd-size error");
        exr_spectral_image_free(&oback);
        free(odata);
    }

    /* AC bit-depth extremes: maximum precision and the widest sigmoid span. */
    {
        exr_spectral_fourier_default_params(&p);
        p.ac_bits = 14;
        p.ac_bits_last = 14;
        CHECK(fourier_roundtrip(&src, &p, EXR_COMPRESSION_HTJ2K32, &back, &data, &size),
              "fourier ac_bits 14 round trip");
        if (back.stokes[0])
            CHECK(fourier_max_err(&src, &back) < 0.02, "fourier ac_bits 14 error");
        exr_spectral_image_free(&back);
        free(data);

        exr_spectral_fourier_default_params(&p);
        p.ac_bits = 14;
        p.ac_bits_last = 1;
        CHECK(fourier_roundtrip(&src, &p, EXR_COMPRESSION_HTJ2K32, &back, &data, &size),
              "fourier ac_bits 14..1 round trip");
        if (back.stokes[0])
            CHECK(fourier_max_err(&src, &back) < 1.0, "fourier ac_bits 14..1 error");
        exr_spectral_image_free(&back);
        free(data);
    }

    /* Malformed Fourier metadata must be rejected before allocating scratch. */
    {
        enum { BIG = 513 };
        float onebit = 8.0f, badbits[NW - 1], badrange[2 * (NW - 1)];
        float badwl[NW], bigwl[BIG];
        int32_t badtype = 99;
        exr_result rc;
        int prepared = 0;
        exr_spectral_fourier_default_params(&p);
        for (i = 0; i < NW - 1; ++i) {
            badbits[i] = 1.5f; /* non-integral bit count */
            badrange[i] = 0.0f;
            badrange[(NW - 1) + i] = 1.0f;
        }
        badrange[0] = 2.0f; /* lo > hi */
        badrange[NW - 1] = 1.0f;
        for (i = 0; i < NW; ++i) badwl[i] = wls[i];
        badwl[3] = badwl[2];
        for (i = 0; i < BIG; ++i) bigwl[i] = 380.0f + (float)i;

        rc = fourier_load_with_attr(&src, &p, "spectralFourierACBits",
                                    "floatvector", &onebit, sizeof(onebit),
                                    &back, &prepared);
        CHECK(prepared && rc == EXR_ERROR_INVALID_FILE,
              "fourier ACBits wrong size rejected");
        exr_spectral_image_free(&back);

        rc = fourier_load_with_attr(&src, &p, "spectralFourierACBits",
                                    "floatvector", badbits, sizeof(badbits),
                                    &back, &prepared);
        CHECK(prepared && rc == EXR_ERROR_INVALID_FILE,
              "fourier ACBits non-integral rejected");
        exr_spectral_image_free(&back);

        rc = fourier_load_with_attr(&src, &p, "spectralFourierRange.S0",
                                    "floatvector", badrange, sizeof(badrange),
                                    &back, &prepared);
        CHECK(prepared && rc == EXR_ERROR_INVALID_FILE,
              "fourier range lo > hi rejected");
        exr_spectral_image_free(&back);

        rc = fourier_load_with_attr(&src, &p, "spectralFourierWavelengths",
                                    "floatvector", badwl, sizeof(badwl),
                                    &back, &prepared);
        CHECK(prepared && rc == EXR_ERROR_INVALID_FILE,
              "fourier duplicate wavelengths rejected");
        exr_spectral_image_free(&back);

        rc = fourier_load_with_attr(&src, &p, "spectralFourierType", "int",
                                    &badtype, sizeof(badtype), &back, &prepared);
        CHECK(prepared && rc == EXR_ERROR_INVALID_FILE,
              "fourier unknown spectrum type rejected");
        exr_spectral_image_free(&back);

        rc = fourier_load_with_attr(&src, &p, "spectralFourierWavelengths",
                                    "floatvector", bigwl, sizeof(bigwl),
                                    &back, &prepared);
        CHECK(prepared && rc == EXR_ERROR_LIMIT_EXCEEDED,
              "fourier basis band cap rejects hostile header");
        exr_spectral_image_free(&back);

        {
            exr_image img;
            src.num_wavelengths = BIG;
            src.wavelengths = bigwl;
            rc = exr_spectral_fourier_setup(NULL, &src, &p, &img);
            CHECK(rc == EXR_ERROR_LIMIT_EXCEEDED,
                  "fourier setup basis band cap");
            if (EXR_OK(rc)) exr_image_free(&img);
            src.num_wavelengths = NW;
            src.wavelengths = wls;
        }
    }
}

/* ============================================================================
 * Util module: conversions, resize, tonemap, colorspace, transfer, LUT
 * ========================================================================== */

static int approx(float a, float b, float eps) {
    float d = a - b;
    if (d < 0) d = -d;
    return d <= eps;
}

static void util_convert_tests(void) {
    int i;
    uint16_t u16[256], r16[256];
    float f[256];
    /* u16 normalized round-trip (exact: 65535 is representable). */
    for (i = 0; i < 256; ++i) u16[i] = (uint16_t)(i * 257); /* 0..65535 */
    exr_u16_to_float(u16, f, 256, 1);
    exr_float_to_u16(f, r16, 256, 1);
    {
        int ok = 1;
        for (i = 0; i < 256; ++i)
            if (u16[i] != r16[i]) ok = 0;
        CHECK(ok, "u16<->float normalized round-trip exact");
    }
    CHECK(approx(f[0], 0.0f, 0.0f) && approx(f[255], 1.0f, 1e-6f),
          "u16 normalized endpoints");

    /* clamp + round: HDR/negative inputs. */
    {
        float in[4] = {-1.0f, 0.4f / 65535.0f, 2.0f, 0.50001f / 65535.0f};
        uint16_t o[4];
        exr_float_to_u16(in, o, 4, 1);
        CHECK(o[0] == 0 && o[2] == 65535, "float->u16 clamps out-of-range");
        CHECK(o[1] == 0 && o[3] == 1, "float->u16 round-to-nearest");
    }
    /* convert_pixels: HALF<->FLOAT matches the dedicated kernels. */
    {
        uint16_t h[64];
        float a[64], b[64];
        for (i = 0; i < 64; ++i) a[i] = (float)i * 0.123f - 3.0f;
        exr_float_to_half(a, h, 64);
        exr_convert_pixels(b, EXR_PIXEL_FLOAT, h, EXR_PIXEL_HALF, 64,
                           EXR_CONVERT_RAW);
        {
            float ref[64];
            int ok = 1;
            exr_half_to_float(h, ref, 64);
            for (i = 0; i < 64; ++i)
                if (b[i] != ref[i]) ok = 0;
            CHECK(ok, "convert_pixels HALF->FLOAT matches kernel");
        }
    }
    /* uint32 normalized round-trip via convert_pixels. */
    {
        uint32_t u[5] = {0u, 1u, 2147483648u, 4294967294u, 4294967295u}, ru[5];
        float fv[5];
        exr_convert_pixels(fv, EXR_PIXEL_FLOAT, u, EXR_PIXEL_UINT, 5,
                           EXR_CONVERT_NORMALIZED);
        exr_convert_pixels(ru, EXR_PIXEL_UINT, fv, EXR_PIXEL_FLOAT, 5,
                           EXR_CONVERT_NORMALIZED);
        CHECK(ru[0] == 0u && ru[4] == 4294967295u, "u32 normalized endpoints");
        CHECK(approx(fv[4], 1.0f, 1e-6f), "u32 normalized 1.0");
    }
}

static void util_simd_parity_tests(void) {
    int i, n = 1000;
    static uint16_t u16[1000];
    static uint8_t u8[1000];
    static float fin[1000], a_s[1000], a_v[1000], b_s[1000], b_v[1000];
    static uint16_t q_s[1000], q_v[1000];
    static uint8_t c_s[1000], c_v[1000];
    srand(12345);
    for (i = 0; i < n; ++i) {
        u16[i] = (uint16_t)(rand() & 0xffff);
        u8[i] = (uint8_t)(rand() & 0xff);
        /* mix of normal, HDR, negative, and non-finite-ish values */
        switch (i % 5) {
            case 0: fin[i] = (float)(rand() % 200000) / 65535.0f; break;
            case 1: fin[i] = -(float)(rand() % 100) / 65535.0f; break;
            case 2: fin[i] = 1.5f; break;
            default: fin[i] = (float)(rand() % 70000) / 65535.0f; break;
        }
    }
    /* scalar tier */
    exr_simd_force(0);
    exr_u16_to_float(u16, a_s, n, 1);
    exr_u8_to_float(u8, b_s, n, 1);
    exr_float_to_u16(fin, q_s, n, 1);
    exr_float_to_u8(fin, c_s, n, 1);
    /* best tier */
    exr_simd_force(2);
    exr_u16_to_float(u16, a_v, n, 1);
    exr_u8_to_float(u8, b_v, n, 1);
    exr_float_to_u16(fin, q_v, n, 1);
    exr_float_to_u8(fin, c_v, n, 1);
    {
        int ok = 1;
        for (i = 0; i < n; ++i) {
            if (!approx(a_s[i], a_v[i], 1e-6f)) ok = 0;
            if (!approx(b_s[i], b_v[i], 1e-6f)) ok = 0;
            if (q_s[i] != q_v[i]) ok = 0;
            if (c_s[i] != c_v[i]) ok = 0;
        }
        CHECK(ok, "SIMD convert kernels match scalar (incl. clamp/round)");
    }
    /* axpy + mat3 parity */
    {
        static float acc_s[1000], acc_v[1000], x[1000];
        float m[9] = {0.6f, 0.3f, 0.1f, 0.2f, 0.7f, 0.1f, 0.1f, 0.2f, 0.7f};
        int ok = 1;
        for (i = 0; i < n; ++i) { x[i] = fin[i]; acc_s[i] = acc_v[i] = 0.25f; }
        exr_simd_force(0);
        exr_simd.axpy(acc_s, x, 0.5f, n);
        exr_simd_force(2);
        exr_simd.axpy(acc_v, x, 0.5f, n);
        for (i = 0; i < n; ++i)
            if (!approx(acc_s[i], acc_v[i], 1e-5f)) ok = 0;
        CHECK(ok, "SIMD axpy matches scalar");
        {
            static float ms[1000], mv[1000];
            int px = n / 4;
            exr_simd_force(0);
            exr_simd.mat3(ms, x, (size_t)px, 4, m);
            exr_simd_force(2);
            exr_simd.mat3(mv, x, (size_t)px, 4, m);
            ok = 1;
            for (i = 0; i < px * 4; ++i)
                if (!approx(ms[i], mv[i], 1e-5f)) ok = 0;
            CHECK(ok, "SIMD mat3 matches scalar");
        }
    }
    /* half<->float SIMD parity vs scalar. The hardware-convert tiers (x86 F16C,
     * ARM NEON FCVTL/FCVTN) are bit-exact with the integer scalar for every
     * finite / zero / inf / subnormal value; like F16C they quiet signalling
     * NaNs, so NaN inputs need only stay NaN (not bit-identical). float->half is
     * fully bit-exact, NaN payloads included. */
    {
        static uint16_t hin[65536];
        static float hf_s[65536], hf_v[65536];
        int q, hok = 1;
        for (q = 0; q < 65536; ++q) hin[q] = (uint16_t)q;
        exr_simd_force(0);
        exr_half_to_float(hin, hf_s, 65536);
        exr_simd_force(2);
        exr_half_to_float(hin, hf_v, 65536);
        for (q = 0; q < 65536; ++q) {
            if (((q & 0x7c00) == 0x7c00) && (q & 0x3ff)) {
                if (!(hf_v[q] != hf_v[q])) hok = 0; /* NaN must stay NaN */
            } else {
                uint32_t a, b;
                memcpy(&a, &hf_s[q], 4);
                memcpy(&b, &hf_v[q], 4);
                if (a != b) hok = 0;
            }
        }
        CHECK(hok, "SIMD half->float matches scalar (NaN stays NaN)");
        {
            static uint16_t qs[65536], qv[65536];
            static float fv[65536];
            uint32_t rng = 0x1234567u;
            int j;
            hok = 1;
            for (q = 0; q < 65536; ++q) fv[q] = hf_s[q]; /* every half's float */
            exr_simd_force(0); exr_float_to_half(fv, qs, 65536);
            exr_simd_force(2); exr_float_to_half(fv, qv, 65536);
            for (q = 0; q < 65536; ++q) if (qs[q] != qv[q]) hok = 0;
            for (j = 0; j < 4 && hok; ++j) { /* + raw float bit patterns */
                for (q = 0; q < 65536; ++q) {
                    rng = rng * 1664525u + 1013904223u;
                    memcpy(&fv[q], &rng, 4);
                }
                exr_simd_force(0); exr_float_to_half(fv, qs, 65536);
                exr_simd_force(2); exr_float_to_half(fv, qv, 65536);
                for (q = 0; q < 65536; ++q) if (qs[q] != qv[q]) hok = 0;
            }
            CHECK(hok, "SIMD float->half bit-exact with scalar");
        }
    }
    exr_simd_force(2);
}

/* The ZIP/ZIPS byte predictor (delta prefix-sum) and even/odd interleave run on
 * every DEFLATE block decode and have scalar / SSE2 / AVX2 (and NEON) variants.
 * Verify every available tier is bit-identical to the scalar reference, across
 * sizes that exercise the vector tails (non-multiples of 16/32). */
static void simd_zip_kernel_parity_tests(void) {
    static const size_t sizes[] = {0, 1, 2, 3, 7, 8, 15, 16, 17, 31, 32, 33,
                                   63, 64, 65, 255, 256, 1000, 4096, 4097};
    const size_t maxn = 4097;
    uint8_t *seed = (uint8_t *)malloc(maxn);
    uint8_t *ref = (uint8_t *)malloc(maxn);
    uint8_t *got = (uint8_t *)malloc(maxn);
    uint8_t *dref = (uint8_t *)malloc(maxn);
    uint8_t *dgot = (uint8_t *)malloc(maxn);
    uint32_t rng = 0xC0FFEEu;
    int pred_ok = 1, intl_ok = 1, max_tier, tier;
    size_t si, i;

    for (i = 0; i < maxn; ++i) {
        rng = rng * 1664525u + 1013904223u;
        seed[i] = (uint8_t)(rng >> 17);
    }
    /* Highest forceable tier on this build/host: 2 (AVX2) on x86, 1 on NEON. */
#if defined(EXR_X86)
    max_tier = 2;
#elif defined(EXR_NEON)
    max_tier = 1;
#else
    max_tier = 0;
#endif

    for (si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
        size_t n = sizes[si];
        exr_simd_force(0);
        memcpy(ref, seed, n);
        exr_simd.predictor_decode(ref, n);
        exr_simd.interleave(seed, dref, n);
        for (tier = 1; tier <= max_tier; ++tier) {
            exr_simd_force(tier);
            memcpy(got, seed, n);
            exr_simd.predictor_decode(got, n);
            if (memcmp(ref, got, n) != 0) pred_ok = 0;
            memset(dgot, 0xAB, n);
            exr_simd.interleave(seed, dgot, n);
            if (memcmp(dref, dgot, n) != 0) intl_ok = 0;
        }
    }
    exr_simd_force(max_tier);
    CHECK(pred_ok, "SIMD ZIP predictor_decode matches scalar (all tiers/tails)");
    CHECK(intl_ok, "SIMD ZIP interleave matches scalar (all tiers/tails)");
    free(seed); free(ref); free(got); free(dref); free(dgot);
}

/* The in-tree and libdeflate zlib backends must be losslessly interchangeable:
 * every available backend reproduces the original ZIP-encoded pixels exactly,
 * and a stream written by one backend decodes correctly under the other. When
 * libdeflate is not compiled in, exr_zlib_set_backend(LIBDEFLATE) reports
 * UNSUPPORTED and only the in-tree round-trip runs. */
/* In-tree inflate regression: a real ZIPS chunk (openexr-images
 * Beachball/multipart.0001.exr, part 1, block 81) whose dynamic block has
 * HDIST=18, i.e. 19 distance codes - the code-length alphabet's size. The
 * Huffman builder used to infer the table kind from the count and decoded this
 * distance table as a code-length table (wrong output / CORRUPT). The stream's
 * Adler-32 trailer validates the decoded bytes. */
static void inflate_hdist19_test(void) {
    static const uint8_t z[] = {
        0x78, 0x9c, 0xed, 0x92, 0xd1, 0x0d, 0xc2, 0x30, 0x0c, 0x44, 0x19, 0x8b,
        0x51, 0xd8, 0x82, 0xff, 0xc6, 0x76, 0x7c, 0x76, 0xda, 0xfe, 0xb3, 0x06,
        0x8b, 0x30, 0x16, 0x6d, 0x69, 0x4b, 0x65, 0xa0, 0x3f, 0x80, 0x00, 0x89,
        0x97, 0xe4, 0xee, 0xac, 0x24, 0x52, 0xa2, 0x64, 0xa3, 0x3f, 0xc3, 0x1e,
        0xa9, 0x4e, 0x5c, 0x8a, 0x0a, 0x15, 0x55, 0xd1, 0x92, 0x50, 0xe7, 0x3e,
        0x53, 0xc3, 0xc8, 0xec, 0xdc, 0xa4, 0xc2, 0x50, 0x27, 0xd7, 0x9c, 0x61,
        0xc2, 0x85, 0x50, 0x27, 0x03, 0x15, 0xe1, 0xe3, 0x0e, 0xca, 0x6d, 0xd5,
        0x97, 0xa5, 0x32, 0x4b, 0xd0, 0x4e, 0x5c, 0xbb, 0x4d, 0x3e, 0x2c, 0x94,
        0x56, 0x95, 0xb8, 0x25, 0x38, 0x89, 0x48, 0x9e, 0xd0, 0xb1, 0x87, 0x76,
        0xe9, 0x93, 0xdf, 0xb1, 0x10, 0x16, 0x32, 0x6a, 0xb0, 0xd9, 0xaf, 0x21,
        0xe4, 0x58, 0x05, 0x6e, 0x27, 0xb1, 0xb2, 0x1a, 0x8f, 0x2a, 0xc4, 0x80,
        0xa5, 0x2d, 0x74, 0x96, 0x65, 0x88, 0x86, 0xd9, 0x27, 0xc3, 0x68, 0xc3,
        0x18, 0x30, 0x33, 0x37, 0xd6, 0x0c, 0x17, 0x76, 0x71, 0x56, 0xef, 0xde,
        0x4e, 0x05, 0xc6, 0x7e, 0x58, 0xbb, 0xf0, 0x9f, 0xf7, 0x72, 0x7a, 0x62,
        0x2f, 0x56, 0xbf, 0xea, 0x9f, 0x6f, 0x64, 0xfb, 0xe9, 0x03, 0xbc, 0x9c,
        0x33, 0x98, 0xf6, 0x6c, 0xae
    };
    uint8_t out[2048];
    size_t got = 0, i;
    uint32_t s1 = 1, s2 = 0, want;
    exr_result rc = exr_inflate_zlib(z, sizeof(z), out, 1754, &got);
    CHECK(EXR_OK(rc) && got == 1754, "inflate HDIST=18 (19 distance codes)");
    for (i = 0; i < got; ++i) { s1 = (s1 + out[i]) % 65521u; s2 = (s2 + s1) % 65521u; }
    want = ((uint32_t)z[sizeof(z) - 4] << 24) | ((uint32_t)z[sizeof(z) - 3] << 16) |
           ((uint32_t)z[sizeof(z) - 2] << 8) | z[sizeof(z) - 1];
    CHECK(EXR_OK(rc) && ((s2 << 16) | s1) == want, "inflate HDIST=18 adler32 matches");
}

/* Regression for the CWE-787 fast-loop tail boundary (v3.5.0 decode_block_fast):
 * a preloaded literal after a 258-byte match must never write past out_end.
 * Streams are zlib-compressed repetitions of a deterministic 200-byte prefix. */
static void deflate_fast_margin_regression_test(void) {
    static const uint8_t head[200] = {
        0xe1, 0x3b, 0x03, 0x2e, 0x11, 0x2a, 0x32, 0xb5, 0x79, 0x08, 0x0f, 0x08,
        0xb1, 0xf7, 0xed, 0x4c, 0x2e, 0x5d, 0x3a, 0x07, 0xf9, 0x7f, 0x21, 0xee,
        0x23, 0x2d, 0x17, 0x8a, 0x20, 0x9a, 0xf6, 0xb5, 0x88, 0x7f, 0x66, 0xe8,
        0x09, 0x24, 0x02, 0xaa, 0x49, 0xf2, 0xc1, 0x55, 0x1b, 0x27, 0xfe, 0x53,
        0x26, 0x6e, 0x49, 0x0d, 0xb1, 0x38, 0x48, 0x9c, 0xe8, 0x14, 0xd5, 0x8d,
        0x14, 0x5a, 0x8b, 0x4f, 0x99, 0x4f, 0xed, 0x15, 0xc5, 0xb2, 0xfd, 0xae,
        0xef, 0xf3, 0x17, 0xf1, 0x57, 0xe1, 0xe0, 0x97, 0x8c, 0x3f, 0x5f, 0xd5,
        0xdf, 0x3d, 0x34, 0xf8, 0xc0, 0x82, 0x62, 0xb0, 0x37, 0x50, 0x89, 0x4f,
        0xa5, 0xe4, 0x24, 0x28, 0xca, 0x6d, 0x18, 0x92, 0x13, 0x70, 0x2c, 0xa2,
        0x9c, 0xeb, 0x21, 0x83, 0x25, 0xda, 0x67, 0x33, 0xcb, 0x63, 0xeb, 0x78,
        0xb8, 0x69, 0xd7, 0x59, 0x68, 0x9a, 0x1e, 0xb4, 0x4e, 0xff, 0xf1, 0xaa,
        0x47, 0x43, 0x18, 0x54, 0x4a, 0x23, 0xa6, 0x57, 0x00, 0x1f, 0x2c, 0x4b,
        0x6f, 0x14, 0xdd, 0xc8, 0xa6, 0x6a, 0xc3, 0x8f, 0x9b, 0xd8, 0xa3, 0x4d,
        0x2f, 0x85, 0x8e, 0xd2, 0xcc, 0x8d, 0x3a, 0xc0, 0x8c, 0x6d, 0x98, 0xcb,
        0x1a, 0xb2, 0xe1, 0x77, 0xfb, 0x54, 0xc2, 0x9d, 0x01, 0x25, 0xf5, 0xca,
        0x98, 0xdb, 0xf5, 0x5f, 0xcd, 0xf4, 0x50, 0x90, 0xbd, 0xb1, 0x69, 0x56,
        0xea, 0xf2, 0x0e, 0xef, 0x35, 0x0d, 0xbb, 0xf3,
    };
    {
        static const uint8_t z[] = {
            0x78, 0xda, 0x7b, 0x68, 0xcd, 0xac, 0x27, 0xa8, 0x65, 0xb4, 0xb5, 0x92,
            0x83, 0x9f, 0x63, 0xe3, 0xf7, 0xb7, 0x3e, 0x7a, 0xb1, 0x56, 0xec, 0x3f,
            0xeb, 0x15, 0xdf, 0x29, 0xeb, 0x8a, 0x77, 0x29, 0xcc, 0xfa, 0xb6, 0xb5,
            0xa3, 0x3e, 0xed, 0x05, 0xa7, 0x0a, 0xd3, 0x2a, 0xcf, 0x4f, 0x07, 0x43,
            0xa5, 0xd5, 0xff, 0x05, 0xab, 0xe5, 0x79, 0xf2, 0x6e, 0xb4, 0xf0, 0x98,
            0xf3, 0x42, 0xe4, 0x6a, 0xaf, 0x48, 0x54, 0xb7, 0xff, 0x4c, 0xff, 0xb7,
            0xa2, 0x47, 0x37, 0xfd, 0x5d, 0xf7, 0xfe, 0xb3, 0xf8, 0xc7, 0xf0, 0x87,
            0x0f, 0xa6, 0xf7, 0xd8, 0xc7, 0x5f, 0xbd, 0x6f, 0x6b, 0xf2, 0xe3, 0x40,
            0x53, 0xd2, 0x06, 0xf3, 0x80, 0x4e, 0xff, 0xa5, 0x4f, 0x54, 0x34, 0x4e,
            0xe5, 0x4a, 0x4c, 0x12, 0x2e, 0xd0, 0x59, 0x34, 0xe7, 0xb5, 0x62, 0xb3,
            0xea, 0xad, 0x74, 0xe3, 0xd3, 0xc9, 0xaf, 0x2b, 0x76, 0x64, 0x5e, 0x8f,
            0xcc, 0x98, 0x25, 0xb7, 0xc5, 0xef, 0xff, 0xc7, 0x55, 0xee, 0xce, 0x12,
            0x21, 0x5e, 0xca, 0xcb, 0xc2, 0x19, 0xe4, 0x75, 0xbc, 0xf3, 0x45, 0xee,
            0x9e, 0x58, 0x96, 0x75, 0xb8, 0x7f, 0xf6, 0x8d, 0xc5, 0xbe, 0xfa, 0xad,
            0x7d, 0x97, 0xce, 0xf4, 0x5a, 0x1d, 0xe8, 0xc9, 0x9d, 0x71, 0x5a, 0x6a,
            0xd3, 0xc3, 0xf2, 0xdf, 0x21, 0x87, 0xe6, 0x32, 0xaa, 0x7e, 0x3d, 0x35,
            0xe3, 0xf6, 0xd7, 0xf8, 0xb3, 0x5f, 0x02, 0x26, 0xec, 0xdd, 0x98, 0x19,
            0xf6, 0xea, 0x13, 0xdf, 0x7b, 0x53, 0xde, 0xdd, 0x9f, 0x1f, 0x0e, 0x90,
            0x3f, 0x00, 0x04, 0x3a, 0x9a, 0xbf,
        };
        uint8_t *out = (uint8_t *)malloc(320);
        size_t got = 0;
        CHECK(out != NULL, "fast margin allocation 320");
        CHECK(EXR_OK(exr_inflate_zlib(z, sizeof(z), out, 320, &got)) && got == 320,
              "fast margin inflate 320");
        for (size_t i = 0; i < 320; ++i)
            CHECK(out[i] == head[i % sizeof(head)], "fast margin bytes");
        free(out);
    }
    {
        static const uint8_t z[] = {
            0x78, 0xda, 0x7b, 0x68, 0xcd, 0xac, 0x27, 0xa8, 0x65, 0xb4, 0xb5, 0x92,
            0x83, 0x9f, 0x63, 0xe3, 0xf7, 0xb7, 0x3e, 0x7a, 0xb1, 0x56, 0xec, 0x3f,
            0xeb, 0x15, 0xdf, 0x29, 0xeb, 0x8a, 0x77, 0x29, 0xcc, 0xfa, 0xb6, 0xb5,
            0xa3, 0x3e, 0xed, 0x05, 0xa7, 0x0a, 0xd3, 0x2a, 0xcf, 0x4f, 0x07, 0x43,
            0xa5, 0xd5, 0xff, 0x05, 0xab, 0xe5, 0x79, 0xf2, 0x6e, 0xb4, 0xf0, 0x98,
            0xf3, 0x42, 0xe4, 0x6a, 0xaf, 0x48, 0x54, 0xb7, 0xff, 0x4c, 0xff, 0xb7,
            0xa2, 0x47, 0x37, 0xfd, 0x5d, 0xf7, 0xfe, 0xb3, 0xf8, 0xc7, 0xf0, 0x87,
            0x0f, 0xa6, 0xf7, 0xd8, 0xc7, 0x5f, 0xbd, 0x6f, 0x6b, 0xf2, 0xe3, 0x40,
            0x53, 0xd2, 0x06, 0xf3, 0x80, 0x4e, 0xff, 0xa5, 0x4f, 0x54, 0x34, 0x4e,
            0xe5, 0x4a, 0x4c, 0x12, 0x2e, 0xd0, 0x59, 0x34, 0xe7, 0xb5, 0x62, 0xb3,
            0xea, 0xad, 0x74, 0xe3, 0xd3, 0xc9, 0xaf, 0x2b, 0x76, 0x64, 0x5e, 0x8f,
            0xcc, 0x98, 0x25, 0xb7, 0xc5, 0xef, 0xff, 0xc7, 0x55, 0xee, 0xce, 0x12,
            0x21, 0x5e, 0xca, 0xcb, 0xc2, 0x19, 0xe4, 0x75, 0xbc, 0xf3, 0x45, 0xee,
            0x9e, 0x58, 0x96, 0x75, 0xb8, 0x7f, 0xf6, 0x8d, 0xc5, 0xbe, 0xfa, 0xad,
            0x7d, 0x97, 0xce, 0xf4, 0x5a, 0x1d, 0xe8, 0xc9, 0x9d, 0x71, 0x5a, 0x6a,
            0xd3, 0xc3, 0xf2, 0xdf, 0x21, 0x87, 0xe6, 0x32, 0xaa, 0x7e, 0x3d, 0x35,
            0xe3, 0xf6, 0xd7, 0xf8, 0xb3, 0x5f, 0x02, 0x26, 0xec, 0xdd, 0x98, 0x19,
            0xf6, 0xea, 0x13, 0xdf, 0x7b, 0x53, 0xde, 0xdd, 0x9f, 0x1f, 0x0e, 0x94,
            0x3f, 0x00, 0x9f, 0xb1, 0x9b, 0x77,
        };
        uint8_t *out = (uint8_t *)malloc(321);
        size_t got = 0;
        CHECK(out != NULL, "fast margin allocation 321");
        CHECK(EXR_OK(exr_inflate_zlib(z, sizeof(z), out, 321, &got)) && got == 321,
              "fast margin inflate 321");
        for (size_t i = 0; i < 321; ++i)
            CHECK(out[i] == head[i % sizeof(head)], "fast margin bytes");
        free(out);
    }
    {
        static const uint8_t z[] = {
            0x78, 0xda, 0x7b, 0x68, 0xcd, 0xac, 0x27, 0xa8, 0x65, 0xb4, 0xb5, 0x92,
            0x83, 0x9f, 0x63, 0xe3, 0xf7, 0xb7, 0x3e, 0x7a, 0xb1, 0x56, 0xec, 0x3f,
            0xeb, 0x15, 0xdf, 0x29, 0xeb, 0x8a, 0x77, 0x29, 0xcc, 0xfa, 0xb6, 0xb5,
            0xa3, 0x3e, 0xed, 0x05, 0xa7, 0x0a, 0xd3, 0x2a, 0xcf, 0x4f, 0x07, 0x43,
            0xa5, 0xd5, 0xff, 0x05, 0xab, 0xe5, 0x79, 0xf2, 0x6e, 0xb4, 0xf0, 0x98,
            0xf3, 0x42, 0xe4, 0x6a, 0xaf, 0x48, 0x54, 0xb7, 0xff, 0x4c, 0xff, 0xb7,
            0xa2, 0x47, 0x37, 0xfd, 0x5d, 0xf7, 0xfe, 0xb3, 0xf8, 0xc7, 0xf0, 0x87,
            0x0f, 0xa6, 0xf7, 0xd8, 0xc7, 0x5f, 0xbd, 0x6f, 0x6b, 0xf2, 0xe3, 0x40,
            0x53, 0xd2, 0x06, 0xf3, 0x80, 0x4e, 0xff, 0xa5, 0x4f, 0x54, 0x34, 0x4e,
            0xe5, 0x4a, 0x4c, 0x12, 0x2e, 0xd0, 0x59, 0x34, 0xe7, 0xb5, 0x62, 0xb3,
            0xea, 0xad, 0x74, 0xe3, 0xd3, 0xc9, 0xaf, 0x2b, 0x76, 0x64, 0x5e, 0x8f,
            0xcc, 0x98, 0x25, 0xb7, 0xc5, 0xef, 0xff, 0xc7, 0x55, 0xee, 0xce, 0x12,
            0x21, 0x5e, 0xca, 0xcb, 0xc2, 0x19, 0xe4, 0x75, 0xbc, 0xf3, 0x45, 0xee,
            0x9e, 0x58, 0x96, 0x75, 0xb8, 0x7f, 0xf6, 0x8d, 0xc5, 0xbe, 0xfa, 0xad,
            0x7d, 0x97, 0xce, 0xf4, 0x5a, 0x1d, 0xe8, 0xc9, 0x9d, 0x71, 0x5a, 0x6a,
            0xd3, 0xc3, 0xf2, 0xdf, 0x21, 0x87, 0xe6, 0x32, 0xaa, 0x7e, 0x3d, 0x35,
            0xe3, 0xf6, 0xd7, 0xf8, 0xb3, 0x5f, 0x02, 0x26, 0xec, 0xdd, 0x98, 0x19,
            0xf6, 0xea, 0x13, 0xdf, 0x7b, 0x53, 0xde, 0xdd, 0x9f, 0x1f, 0x8e, 0x78,
            0x7f, 0x00, 0x00, 0x18, 0xa2, 0xdc, 0xdd,
        };
        uint8_t *out = (uint8_t *)malloc(458);
        size_t got = 0;
        CHECK(out != NULL, "fast margin allocation 458");
        CHECK(EXR_OK(exr_inflate_zlib(z, sizeof(z), out, 458, &got)) && got == 458,
              "fast margin inflate 458");
        for (size_t i = 0; i < 458; ++i)
            CHECK(out[i] == head[i % sizeof(head)], "fast margin bytes");
        free(out);
    }
    {
        static const uint8_t z[] = {
            0x78, 0xda, 0x7b, 0x68, 0xcd, 0xac, 0x27, 0xa8, 0x65, 0xb4, 0xb5, 0x92,
            0x83, 0x9f, 0x63, 0xe3, 0xf7, 0xb7, 0x3e, 0x7a, 0xb1, 0x56, 0xec, 0x3f,
            0xeb, 0x15, 0xdf, 0x29, 0xeb, 0x8a, 0x77, 0x29, 0xcc, 0xfa, 0xb6, 0xb5,
            0xa3, 0x3e, 0xed, 0x05, 0xa7, 0x0a, 0xd3, 0x2a, 0xcf, 0x4f, 0x07, 0x43,
            0xa5, 0xd5, 0xff, 0x05, 0xab, 0xe5, 0x79, 0xf2, 0x6e, 0xb4, 0xf0, 0x98,
            0xf3, 0x42, 0xe4, 0x6a, 0xaf, 0x48, 0x54, 0xb7, 0xff, 0x4c, 0xff, 0xb7,
            0xa2, 0x47, 0x37, 0xfd, 0x5d, 0xf7, 0xfe, 0xb3, 0xf8, 0xc7, 0xf0, 0x87,
            0x0f, 0xa6, 0xf7, 0xd8, 0xc7, 0x5f, 0xbd, 0x6f, 0x6b, 0xf2, 0xe3, 0x40,
            0x53, 0xd2, 0x06, 0xf3, 0x80, 0x4e, 0xff, 0xa5, 0x4f, 0x54, 0x34, 0x4e,
            0xe5, 0x4a, 0x4c, 0x12, 0x2e, 0xd0, 0x59, 0x34, 0xe7, 0xb5, 0x62, 0xb3,
            0xea, 0xad, 0x74, 0xe3, 0xd3, 0xc9, 0xaf, 0x2b, 0x76, 0x64, 0x5e, 0x8f,
            0xcc, 0x98, 0x25, 0xb7, 0xc5, 0xef, 0xff, 0xc7, 0x55, 0xee, 0xce, 0x12,
            0x21, 0x5e, 0xca, 0xcb, 0xc2, 0x19, 0xe4, 0x75, 0xbc, 0xf3, 0x45, 0xee,
            0x9e, 0x58, 0x96, 0x75, 0xb8, 0x7f, 0xf6, 0x8d, 0xc5, 0xbe, 0xfa, 0xad,
            0x7d, 0x97, 0xce, 0xf4, 0x5a, 0x1d, 0xe8, 0xc9, 0x9d, 0x71, 0x5a, 0x6a,
            0xd3, 0xc3, 0xf2, 0xdf, 0x21, 0x87, 0xe6, 0x32, 0xaa, 0x7e, 0x3d, 0x35,
            0xe3, 0xf6, 0xd7, 0xf8, 0xb3, 0x5f, 0x02, 0x26, 0xec, 0xdd, 0x98, 0x19,
            0xf6, 0xea, 0x13, 0xdf, 0x7b, 0x53, 0xde, 0xdd, 0x9f, 0x1f, 0x8e, 0xfa,
            0x63, 0x70, 0xfb, 0x03, 0x00, 0x41, 0xa6, 0x2e, 0x6f,
        };
        uint8_t *out = (uint8_t *)malloc(617);
        size_t got = 0;
        CHECK(out != NULL, "fast margin allocation 617");
        CHECK(EXR_OK(exr_inflate_zlib(z, sizeof(z), out, 617, &got)) && got == 617,
              "fast margin inflate 617");
        for (size_t i = 0; i < 617; ++i)
            CHECK(out[i] == head[i % sizeof(head)], "fast margin bytes");
        free(out);
    }
    {
        static const uint8_t z[] = {
            0x78, 0xda, 0x7b, 0x68, 0xcd, 0xac, 0x27, 0xa8, 0x65, 0xb4, 0xb5, 0x92,
            0x83, 0x9f, 0x63, 0xe3, 0xf7, 0xb7, 0x3e, 0x7a, 0xb1, 0x56, 0xec, 0x3f,
            0xeb, 0x15, 0xdf, 0x29, 0xeb, 0x8a, 0x77, 0x29, 0xcc, 0xfa, 0xb6, 0xb5,
            0xa3, 0x3e, 0xed, 0x05, 0xa7, 0x0a, 0xd3, 0x2a, 0xcf, 0x4f, 0x07, 0x43,
            0xa5, 0xd5, 0xff, 0x05, 0xab, 0xe5, 0x79, 0xf2, 0x6e, 0xb4, 0xf0, 0x98,
            0xf3, 0x42, 0xe4, 0x6a, 0xaf, 0x48, 0x54, 0xb7, 0xff, 0x4c, 0xff, 0xb7,
            0xa2, 0x47, 0x37, 0xfd, 0x5d, 0xf7, 0xfe, 0xb3, 0xf8, 0xc7, 0xf0, 0x87,
            0x0f, 0xa6, 0xf7, 0xd8, 0xc7, 0x5f, 0xbd, 0x6f, 0x6b, 0xf2, 0xe3, 0x40,
            0x53, 0xd2, 0x06, 0xf3, 0x80, 0x4e, 0xff, 0xa5, 0x4f, 0x54, 0x34, 0x4e,
            0xe5, 0x4a, 0x4c, 0x12, 0x2e, 0xd0, 0x59, 0x34, 0xe7, 0xb5, 0x62, 0xb3,
            0xea, 0xad, 0x74, 0xe3, 0xd3, 0xc9, 0xaf, 0x2b, 0x76, 0x64, 0x5e, 0x8f,
            0xcc, 0x98, 0x25, 0xb7, 0xc5, 0xef, 0xff, 0xc7, 0x55, 0xee, 0xce, 0x12,
            0x21, 0x5e, 0xca, 0xcb, 0xc2, 0x19, 0xe4, 0x75, 0xbc, 0xf3, 0x45, 0xee,
            0x9e, 0x58, 0x96, 0x75, 0xb8, 0x7f, 0xf6, 0x8d, 0xc5, 0xbe, 0xfa, 0xad,
            0x7d, 0x97, 0xce, 0xf4, 0x5a, 0x1d, 0xe8, 0xc9, 0x9d, 0x71, 0x5a, 0x6a,
            0xd3, 0xc3, 0xf2, 0xdf, 0x21, 0x87, 0xe6, 0x32, 0xaa, 0x7e, 0x3d, 0x35,
            0xe3, 0xf6, 0xd7, 0xf8, 0xb3, 0x5f, 0x02, 0x26, 0xec, 0xdd, 0x98, 0x19,
            0xf6, 0xea, 0x13, 0xdf, 0x7b, 0x53, 0xde, 0xdd, 0x9f, 0x1f, 0x8e, 0xfa,
            0x63, 0xc4, 0xf9, 0x03, 0x00, 0x92, 0xec, 0x56, 0xcd,
        };
        uint8_t *out = (uint8_t *)malloc(700);
        size_t got = 0;
        CHECK(out != NULL, "fast margin allocation 700");
        CHECK(EXR_OK(exr_inflate_zlib(z, sizeof(z), out, 700, &got)) && got == 700,
              "fast margin inflate 700");
        for (size_t i = 0; i < 700; ++i)
            CHECK(out[i] == head[i % sizeof(head)], "fast margin bytes");
        free(out);
    }
    {
        static const uint8_t z[] = {
            0x78, 0xda, 0x7b, 0x68, 0xcd, 0xac, 0x27, 0xa8, 0x65, 0xb4, 0xb5, 0x92,
            0x83, 0x9f, 0x63, 0xe3, 0xf7, 0xb7, 0x3e, 0x7a, 0xb1, 0x56, 0xec, 0x3f,
            0xeb, 0x15, 0xdf, 0x29, 0xeb, 0x8a, 0x77, 0x29, 0xcc, 0xfa, 0xb6, 0xb5,
            0xa3, 0x3e, 0xed, 0x05, 0xa7, 0x0a, 0xd3, 0x2a, 0xcf, 0x4f, 0x07, 0x43,
            0xa5, 0xd5, 0xff, 0x05, 0xab, 0xe5, 0x79, 0xf2, 0x6e, 0xb4, 0xf0, 0x98,
            0xf3, 0x42, 0xe4, 0x6a, 0xaf, 0x48, 0x54, 0xb7, 0xff, 0x4c, 0xff, 0xb7,
            0xa2, 0x47, 0x37, 0xfd, 0x5d, 0xf7, 0xfe, 0xb3, 0xf8, 0xc7, 0xf0, 0x87,
            0x0f, 0xa6, 0xf7, 0xd8, 0xc7, 0x5f, 0xbd, 0x6f, 0x6b, 0xf2, 0xe3, 0x40,
            0x53, 0xd2, 0x06, 0xf3, 0x80, 0x4e, 0xff, 0xa5, 0x4f, 0x54, 0x34, 0x4e,
            0xe5, 0x4a, 0x4c, 0x12, 0x2e, 0xd0, 0x59, 0x34, 0xe7, 0xb5, 0x62, 0xb3,
            0xea, 0xad, 0x74, 0xe3, 0xd3, 0xc9, 0xaf, 0x2b, 0x76, 0x64, 0x5e, 0x8f,
            0xcc, 0x98, 0x25, 0xb7, 0xc5, 0xef, 0xff, 0xc7, 0x55, 0xee, 0xce, 0x12,
            0x21, 0x5e, 0xca, 0xcb, 0xc2, 0x19, 0xe4, 0x75, 0xbc, 0xf3, 0x45, 0xee,
            0x9e, 0x58, 0x96, 0x75, 0xb8, 0x7f, 0xf6, 0x8d, 0xc5, 0xbe, 0xfa, 0xad,
            0x7d, 0x97, 0xce, 0xf4, 0x5a, 0x1d, 0xe8, 0xc9, 0x9d, 0x71, 0x5a, 0x6a,
            0xd3, 0xc3, 0xf2, 0xdf, 0x21, 0x87, 0xe6, 0x32, 0xaa, 0x7e, 0x3d, 0x35,
            0xe3, 0xf6, 0xd7, 0xf8, 0xb3, 0x5f, 0x02, 0x26, 0xec, 0xdd, 0x98, 0x19,
            0xf6, 0xea, 0x13, 0xdf, 0x7b, 0x53, 0xde, 0xdd, 0x9f, 0x1f, 0x8e, 0xfa,
            0x63, 0xd4, 0x1f, 0xa3, 0xfe, 0x20, 0xd9, 0x1f, 0x00, 0xe3, 0x78, 0xf7,
            0x1a,
        };
        uint8_t *out = (uint8_t *)malloc(1024);
        size_t got = 0;
        CHECK(out != NULL, "fast margin allocation 1024");
        CHECK(EXR_OK(exr_inflate_zlib(z, sizeof(z), out, 1024, &got)) && got == 1024,
              "fast margin inflate 1024");
        for (size_t i = 0; i < 1024; ++i)
            CHECK(out[i] == head[i % sizeof(head)], "fast margin bytes");
        free(out);
    }
}

/* Regression for wrapper checks found by the Lean ZIP integration vectors. */
static void zlib_wrapper_validation_test(void) {
    static const uint8_t valid[] = {
        0x78, 0x01, 0x01, 0x01, 0x00, 0xfe, 0xff, 0x41, 0x00, 0x42, 0x00, 0x42
    };
    const exr_zlib_backend backends[] = { EXR_ZLIB_INTREE, EXR_ZLIB_LIBDEFLATE };
    uint8_t changed[sizeof(valid)], dictionary[sizeof(valid) + 4], out[2];
    size_t got;
    for (size_t i = 0; i < sizeof(backends) / sizeof(backends[0]); ++i) {
        if (!EXR_OK(exr_zlib_set_backend(backends[i]))) continue;
        got = 99;
        CHECK(EXR_OK(exr_zlib_inflate(valid, sizeof(valid), out, sizeof(out), &got)) &&
              got == 1 && out[0] == 'A', "zlib wrapper accepts valid stored stream");
        memcpy(changed, valid, sizeof(valid));
        changed[sizeof(valid) - 1] ^= 1;
        got = 99;
        CHECK(!EXR_OK(exr_zlib_inflate(changed, sizeof(changed), out, sizeof(out), &got)) &&
              got == 0, "zlib wrapper rejects wrong Adler trailer and clears output size");
        memcpy(changed, valid, sizeof(valid));
        changed[0] = 0x88;
        changed[1] = (uint8_t)((31u - ((0x88u << 8) % 31u)) % 31u);
        got = 99;
        CHECK(!EXR_OK(exr_zlib_inflate(changed, sizeof(changed), out, sizeof(out), &got)) &&
              got == 0, "zlib wrapper rejects CINFO above seven with valid FCHECK");
        dictionary[0] = valid[0];
        dictionary[1] = (uint8_t)(32u + (31u - (((0x78u << 8) + 32u) % 31u)) % 31u);
        memset(dictionary + 2, 0, 4);
        memcpy(dictionary + 6, valid + 2, sizeof(valid) - 2);
        got = 99;
        CHECK(!EXR_OK(exr_zlib_inflate(dictionary, sizeof(dictionary), out, sizeof(out), &got)) &&
              got == 0, "zlib wrapper rejects an unsupported preset dictionary");
        got = 99;
        CHECK(!EXR_OK(exr_zlib_inflate(valid, sizeof(valid) - 1, out, sizeof(out), &got)) &&
              got == 0, "zlib wrapper rejects truncated checksum");
    }
    exr_zlib_set_backend(EXR_ZLIB_AUTO);
}

static void zlib_backend_parity_tests(void) {
    enum { W = 96, H = 64, NC = 2, NPX = W * H };
    static uint16_t px[NC][NPX];
    exr_image img;
    exr_part part;
    exr_channel ch[NC];
    void *images[NC];
    uint32_t rng = 0x2468ACEu;
    int c, i, ok = 1, ran = 0;
    void *bufA = NULL, *bufB = NULL;
    size_t szA = 0, szB = 0;
    exr_result rc;
    int have_ld;

    for (c = 0; c < NC; c++)
        for (i = 0; i < NPX; i++) {
            rng = rng * 1664525u + 1013904223u;
            px[c][i] = (uint16_t)((rng >> 13) & 0x3fffu); /* mildly compressible */
        }
    memset(&img, 0, sizeof(img));
    memset(&part, 0, sizeof(part));
    memset(ch, 0, sizeof(ch));
    img.num_parts = 1;
    img.parts = &part;
    part.header.num_channels = NC;
    part.header.channels = ch;
    ch[0] = (exr_channel){"A", EXR_PIXEL_HALF, 1, 1, 0};
    ch[1] = (exr_channel){"B", EXR_PIXEL_HALF, 1, 1, 0};
    part.header.data_window.max_x = W - 1;
    part.header.data_window.max_y = H - 1;
    part.header.display_window = part.header.data_window;
    part.header.pixel_aspect_ratio = 1.0f;
    part.header.screen_window_width = 1.0f;
    part.width = W;
    part.height = H;
    part.images = images;
    images[0] = px[0];
    images[1] = px[1];

    have_ld = (exr_zlib_set_backend(EXR_ZLIB_LIBDEFLATE) == EXR_SUCCESS);
    exr_zlib_set_backend(EXR_ZLIB_AUTO);

    /* Each available backend must encode+decode ZIP losslessly. */
    {
        const exr_zlib_backend tiers[2] = {EXR_ZLIB_INTREE, EXR_ZLIB_LIBDEFLATE};
        int t;
        for (t = 0; t < 2; t++) {
            void *buf = NULL;
            size_t sz = 0;
            exr_image dec;
            if (exr_zlib_set_backend(tiers[t]) != EXR_SUCCESS) continue;
            if (!EXR_OK(exr_save_to_memory(&buf, &sz, NULL, &img,
                                           EXR_COMPRESSION_ZIP))) { ok = 0; continue; }
            memset(&dec, 0, sizeof(dec));
            if (!EXR_OK(exr_load_from_memory(buf, sz, NULL, &dec))) {
                ok = 0; free(buf); continue;
            }
            if (dec.num_parts != 1 ||
                memcmp(dec.parts[0].images[0], px[0], sizeof(px[0])) != 0 ||
                memcmp(dec.parts[0].images[1], px[1], sizeof(px[1])) != 0)
                ok = 0;
            ran++;
            exr_image_free(&dec);
            free(buf);
        }
    }

    /* Cross-backend: a stream written by one backend decodes under the other,
     * reproducing every channel. Free the decoded image unconditionally so a
     * detected mismatch does not leak under LSan. */
    if (have_ld) {
        exr_image dec;
        int match;
        exr_zlib_set_backend(EXR_ZLIB_INTREE);
        rc = exr_save_to_memory(&bufA, &szA, NULL, &img, EXR_COMPRESSION_ZIP);
        exr_zlib_set_backend(EXR_ZLIB_LIBDEFLATE);
        memset(&dec, 0, sizeof(dec));
        match = EXR_OK(rc) && EXR_OK(exr_load_from_memory(bufA, szA, NULL, &dec));
        if (match) {
            match = memcmp(dec.parts[0].images[0], px[0], sizeof(px[0])) == 0 &&
                    memcmp(dec.parts[0].images[1], px[1], sizeof(px[1])) == 0;
            exr_image_free(&dec);
        }
        if (!match) ok = 0;

        rc = exr_save_to_memory(&bufB, &szB, NULL, &img, EXR_COMPRESSION_ZIP);
        exr_zlib_set_backend(EXR_ZLIB_INTREE);
        memset(&dec, 0, sizeof(dec));
        match = EXR_OK(rc) && EXR_OK(exr_load_from_memory(bufB, szB, NULL, &dec));
        if (match) {
            match = memcmp(dec.parts[0].images[0], px[0], sizeof(px[0])) == 0 &&
                    memcmp(dec.parts[0].images[1], px[1], sizeof(px[1])) == 0;
            exr_image_free(&dec);
        }
        if (!match) ok = 0;
        free(bufA);
        free(bufB);
    }

    exr_zlib_set_backend(EXR_ZLIB_AUTO);
    CHECK(ok && ran >= 1, "zlib backends round-trip ZIP losslessly + interop");
    printf("  ok: zlib backend = %s (libdeflate %s)\n", exr_zlib_backend_name(),
           have_ld ? "compiled in" : "not compiled");
}

static void util_resize_tests(void) {
    const exr_allocator *a = NULL;
    int w = 8, h = 6, i;
    float src[8 * 6]; /* 1 channel */
    /* identity resize reproduces input (triangle). */
    for (i = 0; i < w * h; ++i) src[i] = (float)i;
    {
        float dst[8 * 6];
        exr_result rc = exr_resize_float(a, src, w, h, 0, dst, w, h, 0, 1,
                                         EXR_RESIZE_TRIANGLE, EXR_EDGE_CLAMP, -1);
        int ok = EXR_OK(rc);
        for (i = 0; i < w * h; ++i)
            if (!approx(dst[i], src[i], 1e-4f)) ok = 0;
        CHECK(ok, "resize identity (triangle) reproduces input");
    }
    /* 2x box downscale == exact 2x2 block average. */
    {
        float dst[4 * 3];
        int x, y, ok;
        exr_result rc = exr_resize_float(a, src, w, h, 0, dst, 4, 3, 0, 1,
                                         EXR_RESIZE_BOX, EXR_EDGE_CLAMP, -1);
        ok = EXR_OK(rc);
        for (y = 0; y < 3; ++y)
            for (x = 0; x < 4; ++x) {
                float avg = (src[(2 * y) * w + 2 * x] +
                             src[(2 * y) * w + 2 * x + 1] +
                             src[(2 * y + 1) * w + 2 * x] +
                             src[(2 * y + 1) * w + 2 * x + 1]) /
                            4.0f;
                if (!approx(dst[y * 4 + x], avg, 1e-4f)) ok = 0;
            }
        CHECK(ok, "2x box downscale == 2x2 average");
    }
    /* streaming resizer == whole-image (parity). */
    {
        int sw = 17, sh = 13, dw = 9, dh = 7, c = 3, n = sw * sh * 3;
        float *si = (float *)malloc((size_t)n * sizeof(float));
        float *whole = (float *)malloc((size_t)dw * dh * c * sizeof(float));
        float *strm = (float *)malloc((size_t)dw * dh * c * sizeof(float));
        exr_resizer *rz = NULL;
        int sy = 0, ok = 1, k;
        for (k = 0; k < n; ++k) si[k] = (float)((k * 7) % 101) * 0.03f;
        exr_resize_float(a, si, sw, sh, 0, whole, dw, dh, 0, c,
                         EXR_RESIZE_MITCHELL, EXR_EDGE_CLAMP, -1);
        exr_resizer_create(a, sw, sh, dw, dh, c, EXR_PIXEL_FLOAT,
                           EXR_RESIZE_MITCHELL, EXR_EDGE_CLAMP, &rz);
        for (;;) {
            int dy;
            float rowbuf[9 * 3];
            exr_result rc = exr_resizer_pull_row(rz, &dy, rowbuf);
            if (rc == EXR_WOULD_BLOCK) {
                exr_resizer_push_row(rz, sy, si + (size_t)sy * sw * c);
                sy++;
                continue;
            }
            if (dy >= dh) break;
            memcpy(strm + (size_t)dy * dw * c, rowbuf,
                   (size_t)dw * c * sizeof(float));
        }
        for (k = 0; k < dw * dh * c; ++k)
            if (!approx(whole[k], strm[k], 1e-5f)) ok = 0;
        CHECK(ok, "streaming resizer == whole-image resize");
        exr_resizer_destroy(rz);
        free(si); free(whole); free(strm);
    }
}

static void util_tonemap_tests(void) {
    float in[12], out[12];
    int i;
    for (i = 0; i < 4; ++i) {
        in[i * 3 + 0] = (float)i;       /* increasing */
        in[i * 3 + 1] = (float)i * 2.0f;
        in[i * 3 + 2] = (float)i * 0.5f;
    }
    exr_tonemap_float(out, in, 4, 3, EXR_TONEMAP_ACES, NULL);
    CHECK(approx(out[0], 0.0f, 1e-6f), "ACES maps 0 to 0");
    CHECK(out[3] <= out[6] + 1e-6f && out[6] <= out[9] + 1e-6f,
          "ACES monotonic in input");
    CHECK(out[9] <= 1.0f + 1e-6f, "ACES saturates <= 1");
    /* in-place == out-of-place (Reinhard). */
    {
        float a[12], b[12];
        memcpy(a, in, sizeof(in));
        memcpy(b, in, sizeof(in));
        exr_tonemap_float(a, a, 4, 3, EXR_TONEMAP_REINHARD, NULL);
        exr_tonemap_float(out, b, 4, 3, EXR_TONEMAP_REINHARD, NULL);
        {
            int ok = 1;
            for (i = 0; i < 12; ++i)
                if (a[i] != out[i]) ok = 0;
            CHECK(ok, "tonemap in-place == out-of-place");
        }
    }
}

static void util_color_tests(void) {
    float m1[9], m2[9], comp[9];
    int i, j;
    /* round-trip: M(to,from) * M(from,to) ~ I */
    exr_color_matrix(EXR_CS_SRGB, EXR_CS_REC2020, m1);
    exr_color_matrix(EXR_CS_REC2020, EXR_CS_SRGB, m2);
    for (i = 0; i < 3; ++i)
        for (j = 0; j < 3; ++j) {
            float s = 0.0f;
            int k;
            for (k = 0; k < 3; ++k) s += m2[i * 3 + k] * m1[k * 3 + j];
            comp[i * 3 + j] = s;
        }
    {
        int ok = 1;
        for (i = 0; i < 3; ++i)
            for (j = 0; j < 3; ++j)
                if (!approx(comp[i * 3 + j], i == j ? 1.0f : 0.0f, 1e-4f))
                    ok = 0;
        CHECK(ok, "colorspace matrix round-trip ~ identity");
    }
    /* sRGB white -> XYZ ~ D65 white (apply matrix). */
    {
        float white[3] = {1.0f, 1.0f, 1.0f}, xyz[3];
        exr_color_matrix(EXR_CS_SRGB, EXR_CS_XYZ, m1);
        exr_color_apply_matrix(xyz, white, 1, 3, m1);
        CHECK(approx(xyz[0], 0.95047f, 1e-3f) && approx(xyz[1], 1.0f, 1e-3f) &&
                  approx(xyz[2], 1.08883f, 1e-3f),
              "sRGB(1,1,1) -> XYZ D65");
    }
}

static void util_transfer_tests(void) {
    int i;
    float v[64], lin[64], back[64];
    exr_transfer tfs[5] = {EXR_TF_SRGB, EXR_TF_GAMMA_22, EXR_TF_REC709,
                           EXR_TF_PQ, EXR_TF_HLG};
    int t;
    for (i = 0; i < 64; ++i) v[i] = (float)i / 63.0f;
    for (t = 0; t < 5; ++t) {
        int ok = 1;
        exr_encode_transfer(lin, v, 64, tfs[t]); /* code from "linear" v */
        exr_decode_transfer(back, lin, 64, tfs[t]);
        for (i = 0; i < 64; ++i)
            if (!approx(back[i], v[i], 2e-3f)) ok = 0;
        CHECK(ok, "transfer EOTF(OETF(x)) ~ x");
    }
    /* hand-rolled transcendentals vs libm. */
    {
        int ok = 1;
        for (i = 1; i < 200; ++i) {
            float x = (float)i * 0.05f;
            if (!approx(exr_util_log2f(x), log2f(x), 3e-5f * (1.0f + x))) ok = 0;
            if (!approx(exr_util_exp2f((float)i * 0.03f - 3.0f),
                        exp2f((float)i * 0.03f - 3.0f),
                        1e-5f * exp2f((float)i * 0.03f - 3.0f)))
                ok = 0;
            if (!approx(exr_util_powf(x, 1.0f / 2.4f), powf(x, 1.0f / 2.4f),
                        2e-5f * (1.0f + x)))
                ok = 0;
        }
        CHECK(ok, "hand-rolled log2/exp2/pow match libm (~1e-5)");
    }
}

static void util_lut_tests(void) {
    int N = 2, ir, ig, ib, ok;
    float data[2 * 2 * 2 * 3];
    exr_lut3d lut;
    float in[12], out[12];
    int i;
    /* identity LUT on [0,1]: sample(ir,ig,ib) = (ir,ig,ib)/(N-1). */
    for (ib = 0; ib < N; ++ib)
        for (ig = 0; ig < N; ++ig)
            for (ir = 0; ir < N; ++ir) {
                size_t idx = (((size_t)ib * N + ig) * N + ir) * 3;
                data[idx + 0] = (float)ir / (N - 1);
                data[idx + 1] = (float)ig / (N - 1);
                data[idx + 2] = (float)ib / (N - 1);
            }
    lut.size = N;
    lut.data = data;
    lut.domain_min[0] = lut.domain_min[1] = lut.domain_min[2] = 0.0f;
    lut.domain_max[0] = lut.domain_max[1] = lut.domain_max[2] = 1.0f;
    for (i = 0; i < 4; ++i) {
        in[i * 3 + 0] = 0.1f + 0.2f * i;
        in[i * 3 + 1] = 0.3f;
        in[i * 3 + 2] = 0.8f - 0.1f * i;
    }
    exr_lut3d_apply(out, in, 4, 3, &lut, EXR_LUT_TRILINEAR);
    ok = 1;
    for (i = 0; i < 12; ++i)
        if (!approx(out[i], in[i], 1e-5f)) ok = 0;
    CHECK(ok, "identity LUT (trilinear) reproduces input");
    exr_lut3d_apply(out, in, 4, 3, &lut, EXR_LUT_TETRAHEDRAL);
    ok = 1;
    for (i = 0; i < 12; ++i)
        if (!approx(out[i], in[i], 1e-5f)) ok = 0;
    CHECK(ok, "identity LUT (tetrahedral) reproduces input");
    /* parse a tiny .cube and apply identity. */
    {
        const char *cube =
            "# comment\nTITLE \"id\"\nLUT_3D_SIZE 2\n"
            "DOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n"
            "0 0 0\n1 0 0\n0 1 0\n1 1 0\n"
            "0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
        exr_lut3d pl;
        float *owned = NULL;
        exr_result rc =
            exr_lut3d_parse_cube(NULL, cube, strlen(cube), &pl, &owned);
        CHECK(EXR_OK(rc) && pl.size == 2 && owned != NULL, ".cube parse ok");
        if (EXR_OK(rc)) {
            exr_lut3d_apply(out, in, 4, 3, &pl, EXR_LUT_TRILINEAR);
            ok = 1;
            for (i = 0; i < 12; ++i)
                if (!approx(out[i], in[i], 1e-5f)) ok = 0;
            CHECK(ok, "parsed .cube identity reproduces input");
            free(owned);
        }
    }
}

static void util_tests(void) {
    exr_simd_init(); /* ensure dispatch is initialized so force() sticks */
    printf("== util: conversions ==\n");
    util_convert_tests();
    printf("== util: SIMD parity ==\n");
    util_simd_parity_tests();
    simd_zip_kernel_parity_tests();
    zlib_backend_parity_tests();
    inflate_hdist19_test();
    piz_huffman_budget_test();
    deflate_fast_margin_regression_test();
    zlib_wrapper_validation_test();
    printf("== util: resize ==\n");
    util_resize_tests();
    printf("== util: tonemap ==\n");
    util_tonemap_tests();
    printf("== util: colorspace ==\n");
    util_color_tests();
    printf("== util: transfer functions ==\n");
    util_transfer_tests();
    printf("== util: 3D LUT ==\n");
    util_lut_tests();
}

/* ---- Luminance-chroma (Y/RY/BY) reconstruction ----------------------------
 *
 * Builds a synthetic Y/RY/BY part with 2x2-subsampled chroma and checks that
 * exr_part_yc_to_rgba_float() reconstructs the original RGB. Using a
 * constant-chroma intensity gradient (fixed R:G:B ratio, varying brightness)
 * makes RY/BY spatially constant, so subsampling + upsampling are lossless and
 * the reconstruction is exact to float precision — isolating the conversion
 * math and luminance weighting. A second varying-chroma image checks that the
 * even (stored) chroma sites reconstruct exactly and interpolation stays bounded.
 */
static void luminance_chroma_tests(void) {
    float yw[3];

    printf("== luminance-chroma (Y/RY/BY) ==\n");

    /* Weights: default == Rec.709; Rec.2020 primaries differ as expected. */
    exr_luminance_weights(NULL, 0, yw);
    CHECK(fabsf(yw[0] - 0.2126f) < 1e-4f && fabsf(yw[1] - 0.7152f) < 1e-4f &&
              fabsf(yw[2] - 0.0722f) < 1e-4f,
          "default luminance weights are Rec.709");
    {
        /* Rec.709 primaries + D65 white -> the same weights as the default. */
        const float rec709[8] = {0.6400f, 0.3300f, 0.3000f, 0.6000f,
                                 0.1500f, 0.0600f, 0.3127f, 0.3290f};
        float w709[3];
        exr_luminance_weights(rec709, 1, w709);
        CHECK(fabsf(w709[0] - yw[0]) < 2e-3f && fabsf(w709[1] - yw[1]) < 2e-3f &&
                  fabsf(w709[2] - yw[2]) < 2e-3f,
              "Rec.709 chromaticities reproduce Rec.709 weights");
    }
    {
        /* Rec.2020 primaries -> weights ~ (0.2627, 0.6780, 0.0593). */
        const float rec2020[8] = {0.7080f, 0.2920f, 0.1700f, 0.7970f,
                                  0.1310f, 0.0460f, 0.3127f, 0.3290f};
        float w2020[3];
        exr_luminance_weights(rec2020, 1, w2020);
        CHECK(fabsf(w2020[0] - 0.2627f) < 3e-3f &&
                  fabsf(w2020[1] - 0.6780f) < 3e-3f &&
                  fabsf(w2020[2] - 0.0593f) < 3e-3f,
              "Rec.2020 chromaticities give Rec.2020 weights");
    }

    /* Build a 16x16 constant-chroma intensity gradient and reconstruct it. */
    {
        const int w = 16, h = 16;
        const int cw = exr_num_samples(0, w - 1, 2);
        const int chh = exr_num_samples(0, h - 1, 2);
        const float kr = 0.80f, kg = 0.50f, kb = 0.20f; /* fixed R:G:B ratio */
        exr_channel chans[4];
        void *planes[4];
        float *yp, *ryp, *byp, *ap;
        float *rgba = NULL;
        exr_part part;
        int x, y, ow = 0, oh = 0, ci, ok = 1;
        exr_result rc;

        yp = (float *)malloc((size_t)w * h * sizeof(float));
        ryp = (float *)malloc((size_t)cw * chh * sizeof(float));
        byp = (float *)malloc((size_t)cw * chh * sizeof(float));
        ap = (float *)malloc((size_t)w * h * sizeof(float));
        if (!yp || !ryp || !byp || !ap) {
            CHECK(0, "YC test allocation");
            free(yp); free(ryp); free(byp); free(ap);
            return;
        }

        /* Y (full res) + A ramp. Intensity t in [0.25, 1.0]. */
        for (y = 0; y < h; ++y)
            for (x = 0; x < w; ++x) {
                float t = 0.25f + 0.75f * ((float)(x + y) / (float)(w + h - 2));
                float r = kr * t, g = kg * t, b = kb * t;
                yp[y * w + x] = r * yw[0] + g * yw[1] + b * yw[2];
                ap[y * w + x] = 0.5f;
            }
        /* RY/BY sampled at the even (stored) chroma sites: (cx*2, cy*2). */
        for (y = 0; y < chh; ++y)
            for (x = 0; x < cw; ++x) {
                int px = x * 2, py = y * 2;
                float t = 0.25f + 0.75f * ((float)(px + py) / (float)(w + h - 2));
                float r = kr * t, b = kb * t;
                float Y = (kr * yw[0] + kg * yw[1] + kb * yw[2]) * t;
                ryp[y * cw + x] = (r - Y) / Y;
                byp[y * cw + x] = (b - Y) / Y;
            }

        memset(chans, 0, sizeof(chans));
        memcpy(chans[0].name, "Y", 2);
        memcpy(chans[1].name, "RY", 3);
        memcpy(chans[2].name, "BY", 3);
        memcpy(chans[3].name, "A", 2);
        for (ci = 0; ci < 4; ++ci) chans[ci].pixel_type = EXR_PIXEL_FLOAT;
        chans[0].x_sampling = chans[0].y_sampling = 1;
        chans[1].x_sampling = chans[1].y_sampling = 2;
        chans[2].x_sampling = chans[2].y_sampling = 2;
        chans[3].x_sampling = chans[3].y_sampling = 1;
        planes[0] = yp; planes[1] = ryp; planes[2] = byp; planes[3] = ap;

        memset(&part, 0, sizeof(part));
        part.width = w;
        part.height = h;
        part.header.num_channels = 4;
        part.header.channels = chans;
        part.images = planes;

        CHECK(exr_part_is_luminance_chroma(&part) == 1,
              "Y/RY/BY part detected as luminance-chroma");

        rc = exr_part_yc_to_rgba_float(NULL, &part, &rgba, &ow, &oh);
        CHECK(EXR_OK(rc) && rgba && ow == w && oh == h,
              "exr_part_yc_to_rgba_float succeeds");
        if (EXR_OK(rc) && rgba) {
            for (y = 0; y < h && ok; ++y)
                for (x = 0; x < w; ++x) {
                    float t =
                        0.25f + 0.75f * ((float)(x + y) / (float)(w + h - 2));
                    size_t p = ((size_t)y * w + x) * 4;
                    if (fabsf(rgba[p + 0] - kr * t) > 1e-3f ||
                        fabsf(rgba[p + 1] - kg * t) > 1e-3f ||
                        fabsf(rgba[p + 2] - kb * t) > 1e-3f ||
                        fabsf(rgba[p + 3] - 0.5f) > 1e-6f) {
                        ok = 0;
                        break;
                    }
                }
            CHECK(ok, "constant-chroma gradient reconstructs to original RGBA");
        }
        free(rgba);
        free(yp); free(ryp); free(byp); free(ap);
    }

    /* Detection negative: a plain RGB part is not luminance-chroma. */
    {
        exr_image img;
        memset(&img, 0, sizeof(img));
        if (EXR_OK(exr_load_from_file("test/unit/regression/2by2.exr", NULL,
                                      &img))) {
            CHECK(exr_part_is_luminance_chroma(&img.parts[0]) == 0,
                  "plain RGBA part is not luminance-chroma");
            exr_image_free(&img);
        }
    }

    /* Opportunistic: a real luminance-chroma file must decode to actual color
     * (some pixel with R != G != B), not grayscale. Skipped if absent. */
    {
        exr_image img;
        memset(&img, 0, sizeof(img));
        if (EXR_OK(exr_load_from_file(
                "openexr-images/Chromaticities/CrissyField.exr", NULL, &img))) {
            if (img.num_parts > 0 &&
                exr_part_is_luminance_chroma(&img.parts[0])) {
                float *rgba = NULL;
                int ow = 0, oh = 0, colored = 0;
                if (EXR_OK(exr_part_yc_to_rgba_float(NULL, &img.parts[0], &rgba,
                                                     &ow, &oh)) &&
                    rgba) {
                    size_t i, n = (size_t)ow * (size_t)oh;
                    for (i = 0; i < n; ++i) {
                        float r = rgba[i * 4], g = rgba[i * 4 + 1],
                              b = rgba[i * 4 + 2];
                        if (fabsf(r - g) > 1e-3f || fabsf(g - b) > 1e-3f) {
                            colored = 1;
                            break;
                        }
                    }
                    free(rgba);
                }
                CHECK(colored, "CrissyField.exr reconstructs to color");
            }
            exr_image_free(&img);
        } else {
            printf("  (skip: openexr-images/Chromaticities/CrissyField.exr "
                   "not present)\n");
        }
    }
}

static void metadata_attribute_tests(void) {
    exr_header h;
    exr_attribute a;
    int iv = 0;
    float fv = 0.0f;
    uint8_t px[16];
    exr_preview_image preview, got;
    int i;
    memset(&h, 0, sizeof(h));
    memset(px, 0, sizeof(px));
    for (i = 0; i < 16; ++i) px[i] = (uint8_t)(i + 1);
    CHECK(EXR_OK(exr_header_set_int_attribute(NULL, &h, "iattr", 42)),
          "set int attribute");
    CHECK(EXR_OK(exr_header_set_float_attribute(NULL, &h, "fattr", 2.25f)),
          "set float attribute");
    CHECK(EXR_OK(exr_header_get_int_attribute(&h, "iattr", &iv)) && iv == 42,
          "get int attribute");
    CHECK(EXR_OK(exr_header_get_float_attribute(&h, "fattr", &fv)) &&
              fabsf(fv - 2.25f) < 1e-6f,
          "get float attribute");
    CHECK(EXR_OK(exr_header_find_attribute(&h, "iattr", &a)) &&
              a.size == sizeof(int32_t),
          "int attribute has correct payload size");

    preview.width = 2;
    preview.height = 2;
    preview.pixels = px;
    CHECK(EXR_OK(exr_header_set_preview_image(NULL, &h, &preview)),
          "set preview image attribute");
    memset(&got, 0, sizeof(got));
    CHECK(EXR_OK(exr_header_get_preview_image(&h, &got)) &&
              got.width == 2 && got.height == 2 && got.pixels != NULL &&
              memcmp(got.pixels, px, sizeof(px)) == 0,
          "get preview image attribute");
    exr_header_free(exr_default_allocator(), &h);
}


/* OpenEXR validates the scan-line chunk order *in file order*: for DECREASING_Y
 * the first physical chunk must hold the last block (and the offset table is
 * reversed accordingly). The v3 writer used to always emit increasing-y chunks,
 * which made OpenEXR reject DECREASING_Y files ("Invalid chunk index"); this
 * test re-checks the exact rule OpenEXRCore applies. */
static void check_scanline_chunk_file_order(const void *buf, size_t sz,
                                            int decreasing, const char *name) {
    exr_reader *r = NULL;
    uint32_t n = 0, k;
    int ok;
    if (!EXR_OK(exr_reader_open_memory(buf, sz, NULL, &r))) {
        CHECK(0, name);
        return;
    }
    ok = EXR_OK(exr_reader_parse_header(r));
    if (ok) ok = EXR_OK(exr_reader_num_blocks(r, 0, &n));
    if (!ok || n == 0 || !r->parts[0].offsets || r->parts[0].header.tiled) {
        CHECK(0, name);
        exr_reader_close(r);
        return;
    }
    {
        const uint8_t *mem = (const uint8_t *)r->mem;
        const uint64_t *offs = r->parts[0].offsets;
        int32_t min_y = r->parts[0].header.data_window.min_y;
        int lpb = exr_lines_per_block(r->parts[0].header.compression);
        uint64_t cursor = offs[0];
        for (k = 1; k < n; k++)
            if (offs[k] < cursor) cursor = offs[k];
        for (k = 0; k < n; k++) {
            uint32_t want = decreasing ? (n - 1u - k) : k;
            uint32_t j, found = n;
            int32_t y, want_y;
            uint32_t data_size;
            for (j = 0; j < n; j++)
                if (offs[j] == cursor) { found = j; break; }
            if (found != want || cursor + 8 > sz) { CHECK(0, name); break; }
            y = (int32_t)rd_u32le(mem + cursor);
            data_size = rd_u32le(mem + cursor + 4);
            want_y = min_y + (int32_t)want * lpb;
            if (y != want_y) { CHECK(0, name); break; }
            cursor += (uint64_t)8 + data_size;
        }
        if (k == n) CHECK(1, name);
        printf("  ok: %s (%u chunks, %s)\n", name, n,
               decreasing ? "decreasing-y" : "increasing-y");
    }
    exr_reader_close(r);
}

static void scanline_line_order_tests(void) {
    static const char *path = "test/unit/regression/decreasing-y-scanline.exr";
    exr_image src, back;
    void *buf = NULL;
    size_t sz = 0;
    exr_result rc;
    memset(&src, 0, sizeof(src));
    if (!EXR_OK(exr_load_from_file(path, NULL, &src))) {
        CHECK(0, "load decreasing-y fixture");
        return;
    }
    src.parts[0].header.line_order = EXR_LINEORDER_DECREASING_Y;
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_NONE);
    CHECK(EXR_OK(rc), "save decreasing-y");
    if (EXR_OK(rc)) {
        check_scanline_chunk_file_order(buf, sz, 1, "decreasing-y chunk order");
        memset(&back, 0, sizeof(back));
        rc = exr_load_from_memory(buf, sz, NULL, &back);
        CHECK(EXR_OK(rc) && images_equal(&src, &back),
              "decreasing-y round-trip");
        exr_image_free(&back);
    }
    free(buf);
    buf = NULL;
    sz = 0;
    src.parts[0].header.line_order = EXR_LINEORDER_INCREASING_Y;
    rc = exr_save_to_memory(&buf, &sz, NULL, &src, EXR_COMPRESSION_NONE);
    CHECK(EXR_OK(rc), "save increasing-y");
    if (EXR_OK(rc))
        check_scanline_chunk_file_order(buf, sz, 0, "increasing-y chunk order");
    free(buf);
    exr_image_free(&src);
}

int main(void) {
    static const char *poc[] = {
        "test/unit/regression/poc-1383755b301e5f505b2198dc0508918b537fdf48bbfc6deeffe268822e6f6cd6",
        "test/unit/regression/poc-255456016cca60ddb5c5ed6898182e13739bf687b17d1411e97bb60ad95e7a84_min",
        "test/unit/regression/poc-360c3b0555cb979ca108f2d178cf8a80959cfeabaa4ec1d310d062fa653a8c6b_min",
        "test/unit/regression/poc-e7fa6404daa861369d2172fe68e08f9d38c0989f57da7bcfb510bab67e19ca9f",
    };
    size_t i;

    printf("== hardening API regressions ==\n");
    hardening_api_tests();

    printf("== metadata attribute regressions ==\n");
    metadata_attribute_tests();

    printf("== valid corpus ==\n");
    expect_load("data/asakusa.exr", 1, 660, 440, 4);
    expect_load("test/unit/regression/2by2.exr", 1, 2, 2, 4);
    expect_load("test/unit/regression/flaga.exr", 1, 128, 64, 8);
    expect_load("test/unit/regression/000-issue194.exr", 1, 1024, 1024, 3);
    expect_load("test/unit/regression/issue-160-piz-decode.exr", 1, 420, 32, 3);
    expect_load("test/unit/regression/piz-bug-issue-100.exr", 1, 35, 1, 1);
    expect_load("test/unit/regression/tiled_half_1x1_alpha.exr", 1, 1, 1, 1);

    printf("== malformed (must reject + free safely) ==\n");
    expect_fail("test/unit/regression/issue-238-double-free.exr");
    expect_fail("test/unit/regression/issue-238-double-free-multipart.exr");

    printf("== fuzzer PoCs (must not crash) ==\n");
    for (i = 0; i < sizeof(poc) / sizeof(poc[0]); ++i) run_safe(poc[i]);

    printf("== scanline chunk order (lineOrder) ==\n");
    scanline_line_order_tests();

    printf("== writer round-trip (load -> save -> reload) ==\n");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_NONE, "NONE");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_RLE, "RLE");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_ZIPS, "ZIPS");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_ZIP, "ZIP");
    roundtrip("test/unit/regression/flaga.exr", EXR_COMPRESSION_ZIP, "ZIP-8ch");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_PIZ, "PIZ");
    roundtrip("test/unit/regression/000-issue194.exr", EXR_COMPRESSION_PIZ, "PIZ-3ch");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_ZSTD, "ZSTD");
    roundtrip("test/unit/regression/flaga.exr", EXR_COMPRESSION_ZSTD, "ZSTD-8ch");
    /* HTJ2K encode->decode on a real multi-channel HALF image. The htj2k32
     * geometry (16-line res5 codeblocks) exposed a packet-header bit-stuffing
     * bug: a header ending in 0xFF needs a trailing 0x00 stuffing byte, else the
     * codeblock data desyncs by one byte (regression guard). */
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_HTJ2K256, "HTJ2K256");
    roundtrip("data/asakusa.exr", EXR_COMPRESSION_HTJ2K32, "HTJ2K32");
    context_roundtrip_tests();
    tiled_roundtrip("data/asakusa.exr", EXR_COMPRESSION_ZIP, "ZIP");
    tiled_roundtrip("data/asakusa.exr", EXR_COMPRESSION_ZSTD, "ZSTD");
    zstd_corruption_rejects("data/asakusa.exr");
    jph_frontend_rejects_malformed();
    jph_transforms_roundtrip();
    jph_packet_helpers();
    jph_decode_block64_bounds();
    jph_decode_block32_refinement();

    printf("== HTJ2K / JPH real-file decode ==\n");
    jph_decode_matches("openexr-images/TestImages/AllHalfValues.exr",
                       "openexr-images/TestImages/htj2k256_AllHalfValues.exr",
                       "htj2k256_AllHalfValues");
    jph_decode_matches("openexr-images/TestImages/AllHalfValues.exr",
                       "openexr-images/TestImages/htj2k32_AllHalfValues.exr",
                       "htj2k32_AllHalfValues");
    jph_decode_matches("openexr-images/TestImages/BrightRingsNanInf.exr",
                       "openexr-images/TestImages/htj2k256_BrightRingsNanInf.exr",
                       "htj2k256_BrightRingsNanInf");
    jph_decode_matches("openexr-images/TestImages/BrightRingsNanInf.exr",
                       "openexr-images/TestImages/htj2k32_BrightRingsNanInf.exr",
                       "htj2k32_BrightRingsNanInf");
    jph_decode_matches("openexr-images/TestImages/stripes.exr",
                       "openexr-images/TestImages/htj2k256_stripes.exr",
                       "htj2k256_stripes");
    jph_decode_matches("openexr-images/TestImages/stripes.exr",
                       "openexr-images/TestImages/htj2k32_stripes.exr",
                       "htj2k32_stripes");
    jph_decode_matches("openexr-images/TestImages/RgbRampsDiagonal.exr",
                       "openexr-images/TestImages/htj2k256_RgbRampsDiagonal.exr",
                       "htj2k256_RgbRampsDiagonal");
    jph_decode_matches("openexr-images/TestImages/RgbRampsDiagonal.exr",
                       "openexr-images/TestImages/htj2k32_RgbRampsDiagonal.exr",
                       "htj2k32_RgbRampsDiagonal");
    jph_decode_matches("openexr-images/TestImages/WideFloatRange.exr",
                       "openexr-images/TestImages/htj2k256_WideFloatRange.exr",
                       "htj2k256_WideFloatRange");
    jph_decode_matches("openexr-images/TestImages/WideFloatRange.exr",
                       "openexr-images/TestImages/htj2k32_WideFloatRange.exr",
                       "htj2k32_WideFloatRange");

    {
        /* test/unit/regression/2by2_htj2k32.exr: 2x2 RGBA HALF, HTJ2K32.
         * Captured from a known-good v3 decode; used here to assert that
         * decode produces byte-equal output independent of the openexr-images
         * corpus. */
        static const unsigned char px_A[] = {0x00,0x3c, 0x00,0x3c, 0x04,0x34, 0x00,0x3c};
        static const unsigned char px_B[] = {0x00,0x3c, 0x00,0x00, 0x00,0x3c, 0x00,0x00};
        static const unsigned char px_G[] = {0x00,0x3c, 0x00,0x00, 0x27,0x37, 0x00,0x00};
        static const unsigned char px_R[] = {0x00,0x3c, 0x00,0x3c, 0x00,0x00, 0x00,0x00};
        const unsigned char *exp[] = {px_A, px_B, px_G, px_R};
        const size_t sizes[] = {sizeof(px_A), sizeof(px_B), sizeof(px_G), sizeof(px_R)};
        static const char *names[] = {"A", "B", "G", "R"};
        int w = 2, h = 2;
        jph_decode_known_pixels("test/unit/regression/2by2_htj2k32.exr",
                                "2by2_htj2k32", &w, &h, names, exp, sizes, 4);
    }
    {
        /* test/unit/regression/tiled_htj2k256.exr: 1x1 A HALF, HTJ2K256, tiled. */
        static const unsigned char px_A[] = {0x00,0x3c};
        const unsigned char *exp[] = {px_A};
        const size_t sizes[] = {sizeof(px_A)};
        static const char *names[] = {"A"};
        int w = 1, h = 1;
        jph_decode_known_pixels("test/unit/regression/tiled_htj2k256.exr",
                                "tiled_htj2k256", &w, &h, names, exp, sizes, 1);
    }

    printf("== HTJ2K/JPH writer ==\n");
    roundtrip("test/unit/regression/2by2.exr",
              EXR_COMPRESSION_HTJ2K32, "HTJ2K32");
    roundtrip("test/unit/regression/2by2.exr",
              EXR_COMPRESSION_HTJ2K256, "HTJ2K256");
    roundtrip_if_present("openexr-images/TestImages/AllHalfValues.exr",
                         EXR_COMPRESSION_HTJ2K32, "HTJ2K32 AllHalfValues");
    roundtrip_if_present("openexr-images/TestImages/AllHalfValues.exr",
                         EXR_COMPRESSION_HTJ2K256, "HTJ2K256 AllHalfValues");
    roundtrip_if_present("openexr-images/TestImages/BrightRingsNanInf.exr",
                         EXR_COMPRESSION_HTJ2K256,
                         "HTJ2K256 BrightRingsNanInf");
    roundtrip_if_present("openexr-images/TestImages/RgbRampsDiagonal.exr",
                         EXR_COMPRESSION_HTJ2K32,
                         "HTJ2K32 RgbRampsDiagonal");
    roundtrip_if_present("openexr-images/TestImages/WideFloatRange.exr",
                         EXR_COMPRESSION_HTJ2K32, "HTJ2K32 WideFloatRange");
    roundtrip_if_present("openexr-images/TestImages/WideFloatRange.exr",
                         EXR_COMPRESSION_HTJ2K256, "HTJ2K256 WideFloatRange");
    jph_encode_subsampling_roundtrip();
    jph_encode_uint_roundtrip();
    jph_encode_rct_roundtrip();
    jph_encode_mixed_precision_roundtrip();
    jph_encode_mixed_rgb_roundtrip();
    jph_multi_tile_part_fixture();
    jph_encode_wide_coefficients();
    jph_encode_block_avx2_matches_scalar();
    jph_threads_match_serial();
    jph_fused_half_roundtrip();

    printf("== JPH SIMD kernels ==\n");
    jph_simd_check();

    printf("== fpnge PSHUFB Huffman-emit ==\n");
    fpnge_check();

    printf("== B44 perceptual tables ==\n");
    b44_table_check();

    printf("== streaming block decode (parity vs full read) ==\n");
    stream_decode_check("data/asakusa.exr", EXR_COMPRESSION_NONE, 0,
                        EXR_TILE_ONE_LEVEL, "decode scanline NONE");
    stream_decode_check("data/asakusa.exr", EXR_COMPRESSION_ZIP, 0,
                        EXR_TILE_ONE_LEVEL, "decode scanline ZIP");
    stream_decode_check("data/asakusa.exr", EXR_COMPRESSION_PIZ, 0,
                        EXR_TILE_ONE_LEVEL, "decode scanline PIZ");
    stream_decode_check("test/unit/regression/flaga.exr", EXR_COMPRESSION_ZIP, 0,
                        EXR_TILE_ONE_LEVEL, "decode scanline ZIP 8ch");
    stream_decode_check("data/asakusa.exr", EXR_COMPRESSION_ZIP, 1,
                        EXR_TILE_ONE_LEVEL, "decode tiled ONE_LEVEL ZIP");
    stream_decode_check("data/asakusa.exr", EXR_COMPRESSION_ZIP, 1,
                        EXR_TILE_MIPMAP_LEVELS, "decode tiled MIPMAP ZIP (L0)");
    stream_decode_check("data/asakusa.exr", EXR_COMPRESSION_ZIP, 1,
                        EXR_TILE_RIPMAP_LEVELS, "decode tiled RIPMAP ZIP (L0)");

    printf("== streaming block encode (round-trip) ==\n");
    stream_encode_check("data/asakusa.exr", EXR_COMPRESSION_NONE, 0,
                        "encode scanline NONE");
    stream_encode_check("data/asakusa.exr", EXR_COMPRESSION_ZIP, 0,
                        "encode scanline ZIP");
    stream_encode_check("data/asakusa.exr", EXR_COMPRESSION_PIZ, 0,
                        "encode scanline PIZ");
    stream_encode_check("test/unit/regression/flaga.exr", EXR_COMPRESSION_ZIP, 0,
                        "encode scanline ZIP 8ch");
    stream_encode_check("data/asakusa.exr", EXR_COMPRESSION_ZIP, 1,
                        "encode tiled ONE_LEVEL ZIP");
    stream_tiled_levels_check("data/asakusa.exr", EXR_TILE_ONE_LEVEL,
                              "encode tiled ONE_LEVEL (all tiles)");
    stream_tiled_levels_check("data/asakusa.exr", EXR_TILE_MIPMAP_LEVELS,
                              "encode tiled MIPMAP (all levels)");
    stream_tiled_levels_check("data/asakusa.exr", EXR_TILE_RIPMAP_LEVELS,
                              "encode tiled RIPMAP (all levels)");

    printf("== streaming deep + suspend/resume + memory bound ==\n");
    deep_tiled_oob_rejects();
    deep_tiled_edge_padding();
    stream_deep_check("data/deepscanline.exr", EXR_COMPRESSION_ZIPS,
                      "deep scanline ZIPS");
#ifndef EXR_NO_ZSTD
    stream_deep_check("data/deepscanline.exr", EXR_COMPRESSION_ZSTD,
                      "deep scanline ZSTD");
#endif
#if defined(EXR_USE_THREADS)
    deep_encode_thread_check("data/deepscanline.exr");
#endif
    /* Regression: an OpenEXR-authored deep-tiled file (per-row cumulative
     * offset tables) decodes via the high-level loader. */
    {
        exr_image di;
        memset(&di, 0, sizeof(di));
        if (EXR_OK(exr_load_from_file("data/deep_tiled_sample.exr", NULL, &di))) {
            int ok = di.num_parts == 1 && di.parts[0].is_deep &&
                     di.parts[0].deep_total_samples > 0;
            CHECK(ok, "deep-tiled sample loads (data/deep_tiled_sample.exr)");
#if defined(EXR_USE_THREADS)
            /* Re-decode the deep tiles with 4 workers: the parallel per-tile
             * scatter must match the single-threaded decode bit-for-bit. */
            if (ok) {
                exr_image d4;
                int c;
                size_t npix = (size_t)di.parts[0].width * di.parts[0].height;
                memset(&d4, 0, sizeof(d4));
                exr_set_num_threads(4);
                if (!EXR_OK(exr_load_from_file("data/deep_tiled_sample.exr",
                                               NULL, &d4)))
                    ok = 0;
                else {
                    ok = d4.parts[0].deep_total_samples ==
                             di.parts[0].deep_total_samples &&
                         memcmp(d4.parts[0].deep_sample_counts,
                                di.parts[0].deep_sample_counts,
                                npix * sizeof(int32_t)) == 0;
                    for (c = 0; ok && c < di.parts[0].header.num_channels; ++c) {
                        size_t ps = (di.parts[0].header.channels[c].pixel_type ==
                                     EXR_PIXEL_HALF) ? 2 : 4;
                        if (memcmp(d4.parts[0].deep_images[c],
                                   di.parts[0].deep_images[c],
                                   (size_t)di.parts[0].deep_total_samples * ps) != 0)
                            ok = 0;
                    }
                }
                exr_set_num_threads(1);
                exr_image_free(&d4);
                CHECK(ok, "deep-tiled decode parity (1 vs 4 threads)");
            }
#endif
            exr_image_free(&di);
        } else {
            CHECK(0, "deep-tiled sample loads (data/deep_tiled_sample.exr)");
        }
    }
    stream_would_block_check("data/asakusa.exr", EXR_COMPRESSION_NONE,
                             "asakusa NONE");
    stream_would_block_check("data/asakusa.exr", EXR_COMPRESSION_ZIP,
                             "asakusa ZIP");
    stream_would_block_check("data/asakusa.exr", EXR_COMPRESSION_PIZ,
                             "asakusa PIZ");
    stream_memory_bound_check("data/asakusa.exr", EXR_COMPRESSION_ZIP,
                              "asakusa ZIP");

#if defined(EXR_USE_THREADS)
    printf("== multithreading (serial vs parallel) ==\n");
    thread_tests("data/asakusa.exr");
#endif

    printf("== spectral (JCGT layout) ==\n");
    htj2k_odd_width_check();
    spectral_tests();
    spectral_fourier_tests();
    zstd_layout_tests();
    jxl_tests();

    printf("== util module ==\n");
    util_tests();

    luminance_chroma_tests();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
