/*
 * njtool - decode files with nanojpxl and compare with raw 16-bit samples.
 *
 *   njtool file.jxl pixels.raw [file.jxl pixels.raw ...]
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nanojpxl.h"

static unsigned char *slurp(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    unsigned char *p;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = (unsigned char *)malloc(n > 0 ? (size_t)n : 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return p;
}

int main(int argc, char **argv) {
    int i, failed = 0, total = 0;
    for (i = 1; i + 1 < argc; i += 2) {
        size_t fsz = 0, rsz = 0, ws_size;
        unsigned char *file = slurp(argv[i], &fsz);
        unsigned char *raw = slurp(argv[i + 1], &rsz);
        uint32_t w = 0, h = 0;
        nanojpxl_result r;
        uint16_t *px = NULL;
        void *ws = NULL;
        ++total;
        if (!file || !raw) return 2;
        r = nanojpxl_info(file, fsz, &w, &h);
        if (r == NANOJPXL_OK && (size_t)w * h * 2 == rsz) {
            ws_size = nanojpxl_decode_workspace_size(w, h);
            ws = malloc(ws_size);
            px = (uint16_t *)malloc(rsz);
            r = nanojpxl_decode_gray16(px, w, h, w, file, fsz, ws, ws_size);
            if (r == NANOJPXL_OK && memcmp(px, raw, rsz) != 0) {
                printf("FAIL %s: pixels differ\n", argv[i]);
                ++failed;
            }
        }
        if (r != NANOJPXL_OK || !px) {
            printf("FAIL %s: %s (%ux%u)\n", argv[i], nanojpxl_error_string(r),
                   w, h);
            ++failed;
        }
        free(ws);
        free(px);
        free(file);
        free(raw);
    }
    printf("%d files, %d failures\n", total, failed);
    return failed != 0;
}
