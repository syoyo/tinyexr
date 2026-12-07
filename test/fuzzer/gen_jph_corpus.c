/*
 * Generate deterministic HTJ2K chunk payloads for the codec fuzz corpus.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_internal.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct seed {
    const char *name;
    exr_compression compression;
    int width;
    int height;
    int channel_count;
    exr_pixel_type types[3];
    const char *names[3];
} seed;

static const seed seeds[] = {
    {"generated-jph32-half-rgb", EXR_COMPRESSION_HTJ2K32, 17, 11, 3,
     {EXR_PIXEL_HALF, EXR_PIXEL_HALF, EXR_PIXEL_HALF}, {"B", "G", "R"}},
    {"generated-jph32-uint", EXR_COMPRESSION_HTJ2K32, 128, 32, 1,
     {EXR_PIXEL_UINT}, {"id"}},
    {"generated-jph256-half-rgb", EXR_COMPRESSION_HTJ2K256, 64, 32, 3,
     {EXR_PIXEL_HALF, EXR_PIXEL_HALF, EXR_PIXEL_HALF}, {"B", "G", "R"}},
    {"generated-jph256-float", EXR_COMPRESSION_HTJ2K256, 17, 11, 1,
     {EXR_PIXEL_FLOAT}, {"Z"}},
    {"generated-jph256-mixed", EXR_COMPRESSION_HTJ2K256, 17, 11, 2,
     {EXR_PIXEL_HALF, EXR_PIXEL_FLOAT}, {"A", "Z"}},
};

static void fill_pixels(const seed *s, uint8_t *pixels) {
    for (int y = 0; y < s->height; ++y) {
        for (int c = 0; c < s->channel_count; ++c) {
            for (int x = 0; x < s->width; ++x) {
                uint32_t value = (uint32_t)(11 * x + 17 * y + 23 * c);
                switch (s->types[c]) {
                case EXR_PIXEL_HALF:
                    exr_wr_u16(pixels, (uint16_t)(0x3c00u + (value & 0x03ffu)));
                    pixels += 2;
                    break;
                case EXR_PIXEL_FLOAT:
                    exr_wr_u32(pixels, 0x3f800000u + (value << 13));
                    pixels += 4;
                    break;
                default:
                    exr_wr_u32(pixels, value * 257u);
                    pixels += 4;
                    break;
                }
            }
        }
    }
}

static int write_seed(const seed *s, const char *directory) {
    exr_channel channels[3] = {0};
    exr_codec_ctx ctx = {
        .compression = s->compression, .channels = channels,
        .num_channels = s->channel_count, .width = s->width, .num_lines = s->height
    };
    exr_out_buf encoded = {0};
    uint8_t *original = NULL, *decoded = NULL;
    size_t size;
    char path[1024];
    int ok = 0;

    for (int c = 0; c < s->channel_count; ++c) {
        strcpy(channels[c].name, s->names[c]);
        channels[c].pixel_type = s->types[c];
        channels[c].x_sampling = 1;
        channels[c].y_sampling = 1;
    }
    if (exr_block_uncompressed_size(channels, s->channel_count, 0, 0,
                                    s->width, s->height, &size) != EXR_SUCCESS)
        goto done;
    original = malloc(size);
    decoded = malloc(size);
    if (!original || !decoded) goto done;
    fill_pixels(s, original);
    if (exr_jph_compress(&ctx, original, size, &encoded) != EXR_SUCCESS ||
        exr_jph_decompress(&ctx, encoded.data, encoded.size, decoded, size) != EXR_SUCCESS ||
        memcmp(original, decoded, size) != 0)
        goto done;

    int length = snprintf(path, sizeof(path), "%s/%s", directory, s->name);
    if (length < 0 || (size_t)length >= sizeof(path)) goto done;
    FILE *file = fopen(path, "wb");
    if (!file) goto done;
    size_t written = fwrite(encoded.data, 1, encoded.size, file);
    ok = fclose(file) == 0 && written == encoded.size;
done:
    if (!ok) fprintf(stderr, "could not generate %s\n", s->name);
    free(encoded.data);
    free(decoded);
    free(original);
    return ok;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s DIRECTORY\n", argv[0]);
        return 2;
    }
    for (size_t i = 0; i < sizeof(seeds) / sizeof(seeds[0]); ++i) {
        if (!write_seed(&seeds[i], argv[1])) return 1;
    }
    return 0;
}
