/* mipmap geometry vectors: exr_mip_generate level dimensions vs Exr.Mip.lean.
 * Format: dims <w> <h> <round_up> <nlevels> <w0> <h0> ...
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exr_internal.h"

static void run_case(int w, int h, int up) {
    exr_part part;
    exr_mip_pyramid pyr;
    exr_channel ch;
    void *plane;
    exr_result rc;
    int i;

    memset(&part, 0, sizeof(part));
    memset(&pyr, 0, sizeof(pyr));
    memset(&ch, 0, sizeof(ch));
    part.width = w;
    part.height = h;
    part.header.part_type = EXR_PART_TILED;
    part.header.compression = EXR_COMPRESSION_NONE;
    part.header.num_channels = 1;
    strcpy(ch.name, "Y");
    ch.pixel_type = EXR_PIXEL_HALF;
    ch.x_sampling = 1;
    ch.y_sampling = 1;
    part.header.channels = &ch;
    plane = calloc((size_t)w * (size_t)h, 2);
    if (!plane) return;
    part.images = (void **)&plane;
    rc = exr_mip_generate(exr_default_allocator(), &part, up, &pyr);
    if (!EXR_OK(rc)) {
        printf("error %d %d %d\n", w, h, up);
        free(plane);
        return;
    }
    printf("dims %d %d %d %d", w, h, up, pyr.num_levels);
    for (i = 0; i < pyr.num_levels; ++i)
        printf(" %d %d", pyr.lw[i], pyr.lh[i]);
    printf("\n");
    exr_mip_free(&pyr);
    free(plane);
}

int main(void) {
    static const int dims[] = {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17,
                               31, 33, 64, 100, 255, 257, 1024};
    size_t i, j;
    for (i = 0; i < sizeof(dims) / sizeof(dims[0]); ++i) {
        int w = dims[i];
        int h = dims[(i * 7 + 3) % (sizeof(dims) / sizeof(dims[0]))];
        run_case(w, h, 0);
        run_case(w, h, 1);
    }
    (void)j;
    return 0;
}
