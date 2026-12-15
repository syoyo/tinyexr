/*
 * nanojpxl - replay of inputs the fuzzers found (test/regression/): each file
 * goes through both fuzz targets, so it is decoded exactly as when it failed.
 * A file passes when the decoders return; the sanitizers or Safe C's checks
 * turn a regression into a crash.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>

#define LLVMFuzzerTestOneInput nj_fuzz_decode
#include "fuzz_decode.c"
#undef LLVMFuzzerTestOneInput
#define LLVMFuzzerTestOneInput nj_fuzz_lossy
#include "fuzz_lossy.c"
#undef LLVMFuzzerTestOneInput

int main(int argc, char **argv) {
    int a, bad = 0;
    for (a = 1; a < argc; ++a) {
        FILE *f = fopen(argv[a], "rb");
        uint8_t *data = NULL;
        long size;
        if (!f || fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
            fseek(f, 0, SEEK_SET) != 0 ||
            !(data = malloc(size ? (size_t)size : 1)) ||
            fread(data, 1, (size_t)size, f) != (size_t)size) {
            printf("cannot read %s\n", argv[a]);
            bad = 1;
        } else {
            nj_fuzz_decode(data, (size_t)size);
            nj_fuzz_lossy(data, (size_t)size);
        }
        if (f) fclose(f);
        free(data);
    }
    printf("%d regression input(s), %s\n", argc - 1, bad ? "FAILED" : "ok");
    return bad;
}
