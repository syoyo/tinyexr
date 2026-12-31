/*
 * TinyEXR v3 (pure C11) allocator-failure (OOM) test.
 *
 * Run from the repository root (paths are relative to it):
 *     make test-oom
 *
 * Every public load/save/reader/writer operation is re-run with an allocator
 * that fails the N-th allocation for N = 0, 1, 2, ... until the operation
 * succeeds. Each failing run must:
 *   - return EXR_ERROR_OUT_OF_MEMORY (not success, not corruption),
 *   - leave every owned output empty (NULL / zeroed) so a later free is safe,
 *   - not crash and not leak (the target is built under ASan/UBSan/LSan).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr.h"

#include <limits.h>
#include <stdatomic.h>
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

#define OOM_MAX_ATTEMPTS 8192

typedef struct fail_alloc_state {
    _Atomic long countdown; /* successful allocations left; <= 0 fails */
    _Atomic long allocs;
} fail_alloc_state;

static void *fail_alloc(void *user, size_t size) {
    fail_alloc_state *s = (fail_alloc_state *)user;
    long left = atomic_fetch_sub(&s->countdown, 1);
    atomic_fetch_add(&s->allocs, 1);
    if (left <= 0) return NULL;
    return malloc(size ? size : 1);
}

static void fail_free(void *user, void *ptr) {
    (void)user;
    free(ptr);
}

static exr_allocator make_alloc(fail_alloc_state *s, long allow) {
    exr_allocator a;
    a.user = s;
    a.alloc = fail_alloc;
    a.free = fail_free;
    atomic_store(&s->countdown, allow);
    atomic_store(&s->allocs, 0);
    return a;
}

static unsigned char *read_file(const char *path, size_t *size) {
    FILE *fp = fopen(path, "rb");
    long n;
    unsigned char *p;
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0 || (n = ftell(fp)) < 0 ||
        fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    p = (unsigned char *)malloc((size_t)n ? (size_t)n : 1);
    if (!p || ((size_t)n && fread(p, 1, (size_t)n, fp) != (size_t)n)) {
        free(p);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return p;
}

/* Load from memory, failing allocation N for each N until success. */
static void oom_load(const char *path, const unsigned char *data, size_t size) {
    fail_alloc_state st;
    long k;
    int done = 0;

    for (k = 0; k < OOM_MAX_ATTEMPTS; ++k) {
        exr_allocator a = make_alloc(&st, k);
        exr_image img;
        exr_result rc;
        memset(&img, 0, sizeof(img));
        rc = exr_load_from_memory(data, size, &a, &img);
        if (EXR_OK(rc)) {
            CHECK(img.num_parts > 0 && img.parts != NULL, path);
            exr_image_free(&img);
            done = 1;
            break;
        }
        CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, path);
        CHECK(img.num_parts == 0 && img.parts == NULL, path);
        exr_image_free(&img); /* must be safe on a failed load */
    }
    CHECK(done, path);
    printf("  %s: %ld allocs\n", path,
           (long)atomic_load(&st.allocs) + (done ? 0 : 0));
}

/* Save a loaded image with each codec under allocation failure. */
static void oom_save(const exr_image *img, exr_compression codec,
                     const char *label) {
    fail_alloc_state st;
    long k;
    int done = 0;

    for (k = 0; k < OOM_MAX_ATTEMPTS; ++k) {
        exr_allocator a = make_alloc(&st, k);
        void *out = NULL;
        size_t out_size = 0;
        exr_result rc = exr_save_to_memory(&out, &out_size, &a, img, codec);
        if (EXR_OK(rc)) {
            CHECK(out != NULL && out_size > 0, label);
            free(out);
            done = 1;
            break;
        }
        CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, label);
        CHECK(out == NULL && out_size == 0, label);
    }
    CHECK(done, label);
    printf("  save %s: %ld allocs\n", label,
           (long)atomic_load(&st.allocs));
}

/* Streaming reader open -> parse -> read_part under allocation failure. */
static void oom_reader(const char *path, const unsigned char *data,
                       size_t size) {
    fail_alloc_state st;
    long k;
    int done = 0;

    for (k = 0; k < OOM_MAX_ATTEMPTS; ++k) {
        exr_allocator a = make_alloc(&st, k);
        exr_reader *r = NULL;
        exr_result rc = exr_reader_open_memory(data, size, &a, &r);
        if (!EXR_OK(rc)) {
            CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, path);
            CHECK(r == NULL, path);
            continue;
        }
        rc = exr_reader_parse_header(r);
        if (!EXR_OK(rc)) {
            CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, path);
            exr_reader_close(r);
            continue;
        }
        {
            exr_part part;
            memset(&part, 0, sizeof(part));
            rc = exr_reader_read_part(r, 0, &part);
            if (!EXR_OK(rc)) {
                CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, path);
                CHECK(part.images == NULL && part.deep_images == NULL, path);
                exr_part_free(&a, &part);
                exr_reader_close(r);
                continue;
            }
            exr_part_free(&a, &part);
        }
        exr_reader_close(r);
        done = 1;
        break;
    }
    CHECK(done, path);
    printf("  reader %s: %ld allocs\n", path,
           (long)atomic_load(&st.allocs));
}

/* Writer create -> add_part -> set_channel -> finalize under failure. */
static void oom_writer(const exr_image *src, const char *label) {
    fail_alloc_state st;
    long k;
    int done = 0;

    for (k = 0; k < OOM_MAX_ATTEMPTS; ++k) {
        exr_allocator a = make_alloc(&st, k);
        exr_writer *w = NULL;
        exr_result rc = exr_writer_create(&a, &w);
        if (!EXR_OK(rc)) {
            CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, label);
            CHECK(w == NULL, label);
            continue;
        }
        {
            int32_t part = -1;
            int32_t c;
            int ok = 1;
            void *out = NULL;
            size_t out_size = 0;
            rc = exr_writer_add_part(w, &src->parts[0].header, &part);
            if (!EXR_OK(rc)) {
                CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, label);
                exr_writer_destroy(w);
                continue;
            }
            for (c = 0; c < src->parts[0].header.num_channels; ++c) {
                rc = exr_writer_set_channel(
                    w, part, src->parts[0].header.channels[c].name,
                    src->parts[0].images[c]);
                if (!EXR_OK(rc)) {
                    CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, label);
                    ok = 0;
                    break;
                }
            }
            if (!ok) {
                exr_writer_destroy(w);
                continue;
            }
            rc = exr_writer_finalize_to_memory(w, &out, &out_size);
            if (!EXR_OK(rc)) {
                CHECK(rc == EXR_ERROR_OUT_OF_MEMORY, label);
                CHECK(out == NULL && out_size == 0, label);
                exr_writer_destroy(w);
                continue;
            }
            CHECK(out != NULL && out_size > 0, label);
            free(out);
            exr_writer_destroy(w);
        }
        done = 1;
        break;
    }
    CHECK(done, label);
    printf("  writer %s: %ld allocs\n", label,
           (long)atomic_load(&st.allocs));
}

int main(void) {
    static const char *corpus[] = {
        "test/unit/regression/2by2.exr",
        "test/unit/regression/flaga.exr",
        "test/unit/regression/tiled_half_1x1_alpha.exr",
        "test/unit/regression/leangen-scanline.exr",
        "test/unit/regression/leangen-tiled.exr",
        "test/unit/regression/leangen-mipmap.exr",
        "test/unit/regression/leangen-multipart.exr",
        "test/unit/regression/leangen-deepscanline.exr",
        "test/unit/regression/leangen-deeptiled.exr",
        "data/asakusa.exr",
    };
    size_t i;

    printf("== allocation-failure (OOM) paths ==\n");
    for (i = 0; i < sizeof(corpus) / sizeof(corpus[0]); ++i) {
        size_t size = 0;
        unsigned char *data = read_file(corpus[i], &size);
        if (!data) {
            printf("  skip (missing): %s\n", corpus[i]);
            continue;
        }
        oom_load(corpus[i], data, size);
        oom_reader(corpus[i], data, size);
        free(data);
    }

    {
        exr_image img;
        memset(&img, 0, sizeof(img));
        if (EXR_OK(exr_load_from_file("test/unit/regression/2by2.exr", NULL,
                                      &img))) {
            oom_save(&img, EXR_COMPRESSION_NONE, "NONE");
            oom_save(&img, EXR_COMPRESSION_RLE, "RLE");
            oom_save(&img, EXR_COMPRESSION_ZIP, "ZIP");
            oom_save(&img, EXR_COMPRESSION_PIZ, "PIZ");
            oom_save(&img, EXR_COMPRESSION_ZSTD, "ZSTD");
            oom_save(&img, EXR_COMPRESSION_HTJ2K256, "HTJ2K256");
            oom_writer(&img, "2by2");
            exr_image_free(&img);
        } else {
            CHECK(0, "load 2by2 for save/writer OOM tests");
        }
    }

    printf("OOM tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
