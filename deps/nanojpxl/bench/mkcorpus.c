/*
 * nanojpxl - make benchmark inputs: stack the channel planes of EXR files into
 * 16-bit gray images, the way the TJXL chunk layout does.
 *
 *   mkcorpus outdir file.exr ...
 *
 * Writes outdir/<name>_<width>x<height>.raw (little-endian samples), at most
 * eight channels, 256 scanlines and 1 Mpixel per file. Needs libtinyexr3.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr.h"

int main(int argc, char **argv) {
    int i, failed = 0;
    if (argc < 3) return 2;
    for (i = 2; i < argc; ++i) {
        exr_image img;
        const exr_part *p;
        const char *name = strrchr(argv[i], '/');
        uint16_t *out = NULL;
        size_t width, lines, rows = 0, cap;
        char path[4096];
        FILE *f;
        int c, nch;
        name = name ? name + 1 : argv[i];
        if (exr_load_from_file(argv[i], NULL, &img) != EXR_SUCCESS) {
            fprintf(stderr, "cannot read %s\n", argv[i]);
            failed = 1;
            continue;
        }
        p = &img.parts[0];
        width = (size_t)p->width;
        lines = p->height > 256 ? 256u : (size_t)p->height;
        nch = p->header.num_channels > 8 ? 8 : p->header.num_channels;
        cap = width * lines * (size_t)nch * 2u;
        out = (uint16_t *)malloc(cap * sizeof(*out));
        if (!out || !p->images) return 1;
        for (c = 0; c < nch; ++c) {
            const int half = p->header.channels[c].pixel_type == EXR_PIXEL_HALF;
            size_t k, n = width * lines;
            if (p->header.channels[c].x_sampling != 1 ||
                p->header.channels[c].y_sampling != 1)
                continue;
            if (half) {
                memcpy(out + rows * width, p->images[c], n * 2u);
                rows += lines;
            } else {
                const uint32_t *v = (const uint32_t *)p->images[c];
                for (k = 0; k < n; ++k) {
                    out[rows * width + k] = (uint16_t)(v[k] >> 16);
                    out[(rows + lines) * width + k] = (uint16_t)v[k];
                }
                rows += 2 * lines;
            }
        }
        if (width * rows > (1u << 20)) rows = (1u << 20) / width;
        snprintf(path, sizeof(path), "%s/%.*s_%zux%zu.raw", argv[1],
                 (int)(strlen(name) - 4), name, width, rows);
        f = fopen(path, "wb");
        if (!f || fwrite(out, 2, width * rows, f) != width * rows) failed = 1;
        if (f) fclose(f);
        free(out);
        exr_image_free(&img);
    }
    return failed;
}
