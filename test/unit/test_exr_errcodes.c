/*
 * TinyEXR v3 (pure C11) result-code contract tests.
 *
 * Run from the repository root:
 *     make test-errcode
 *
 * Locks in the distinction between malformed files (CORRUPT / INVALID_FILE)
 * and genuine feature gaps (UNSUPPORTED), and checks that failed loads leave
 * the output image empty.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr.h"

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

static void expect_code_mem(const char *tag, const void *data, size_t size,
                            exr_result want) {
    exr_image img;
    exr_result rc;
    memset(&img, 0, sizeof(img));
    rc = exr_load_from_memory(data, size, NULL, &img);
    CHECK(rc == want, tag);
    if (rc != want)
        printf("    %s: got %d (%s), want %d (%s)\n", tag, rc,
               exr_result_string(rc), want, exr_result_string(want));
    if (!EXR_OK(rc)) CHECK(img.num_parts == 0 && img.parts == NULL, tag);
    exr_image_free(&img);
}

static unsigned char *read_all(const char *path, size_t *out_size) {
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
    *out_size = (size_t)n;
    return p;
}

/* Patch the compression attribute of a valid file in memory and expect the
 * loader to classify the compression as unsupported. */
static void expect_compression_code(const char *path, unsigned char comp,
                                    exr_result want, const char *tag) {
    static const char pat[] = "compression\0compression\0";
    size_t size = 0;
    unsigned char *data = read_all(path, &size);
    size_t i;
    int found = 0;
    if (!data) {
        CHECK(0, tag);
        return;
    }
    for (i = 0; i + sizeof(pat) + 5 <= size; ++i) {
        if (memcmp(data + i, pat, sizeof(pat) - 1) == 0) {
            /* name, type, int32 size (=1), then the compression byte */
            data[i + sizeof(pat) - 1 + 4] = comp;
            found = 1;
            break;
        }
    }
    CHECK(found, tag);
    if (found) expect_code_mem(tag, data, size, want);
    free(data);
}

static void expect_truncated_code(const char *path, size_t drop) {
    size_t size = 0;
    unsigned char *data = read_all(path, &size);
    if (!data || size <= drop) {
        CHECK(0, "truncated load input");
        free(data);
        return;
    }
    expect_code_mem("truncated chunk data", data, size - drop,
                    EXR_ERROR_CORRUPT);
    free(data);
}

static void expect_code_file(const char *path, exr_result want) {
    exr_image img;
    exr_result rc;
    memset(&img, 0, sizeof(img));
    rc = exr_load_from_file(path, NULL, &img);
    CHECK(rc == want, path);
    if (rc != want)
        printf("    %s: got %d (%s), want %d (%s)\n", path, rc,
               exr_result_string(rc), want, exr_result_string(want));
    exr_image_free(&img);
}

int main(void) {
    static const unsigned char notexr[] = "not an exr file at all";
    static const unsigned char empty[1] = {0};
    static const unsigned char hdr_only[] = {0x76, 0x2f, 0x31, 0x01,
                                             2,    0,    0,    0};
    static const unsigned char bad_version[] = {0x76, 0x2f, 0x31, 0x01,
                                                9,    0,    0,    0};

    expect_code_mem("zero-length input", empty, 0, EXR_ERROR_INVALID_FILE);
    expect_code_mem("bad magic", notexr, sizeof(notexr),
                    EXR_ERROR_INVALID_FILE);
    expect_code_mem("truncated header", hdr_only, sizeof(hdr_only),
                    EXR_ERROR_CORRUPT);
    expect_code_mem("unsupported version", bad_version, sizeof(bad_version),
                    EXR_ERROR_UNSUPPORTED);

    expect_code_file("test/unit/regression/tiled-flag-without-tiledesc.exr",
                     EXR_ERROR_CORRUPT);
    expect_code_file("test/unit/regression/issue-238-double-free.exr",
                     EXR_ERROR_CORRUPT);
    expect_code_file("test/unit/regression/safec-empty-chunk-at-eof.exr",
                     EXR_ERROR_CORRUPT);
    expect_code_file("test/unit/regression/2by2.exr", EXR_SUCCESS);

    expect_compression_code("test/unit/regression/2by2.exr",
                            (unsigned char)EXR_COMPRESSION_DWAA,
                            EXR_ERROR_UNSUPPORTED, "DWAA compression");
    expect_compression_code("test/unit/regression/2by2.exr",
                            (unsigned char)EXR_COMPRESSION_DWAB,
                            EXR_ERROR_UNSUPPORTED, "DWAB compression");
#ifndef EXR_ENABLE_JXL_DECODE
    expect_compression_code("test/unit/regression/2by2.exr",
                            (unsigned char)EXR_COMPRESSION_JXL,
                            EXR_ERROR_UNSUPPORTED, "JXL without decoder");
#endif
    expect_truncated_code("test/unit/regression/2by2.exr", 4);

    printf("error-code tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
