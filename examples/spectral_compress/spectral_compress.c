/*
 * spectral_compress - spectral EXR <-> Fourier-coefficient EXR.
 *
 *   spectral_compress [-dc half|float] [-bits N] [-last N] [-sub 1|2] [-zip|-jxl] in.exr out.exr
 *       compress a spectral EXR (afichet layout) into Fourier coefficients,
 *       HTJ2K by default (-jxl needs an EXR_ENABLE_JXL_ENCODE/DECODE build)
 *   spectral_compress -d in.exr out.exr
 *       decompress any spectral input (plain or Fourier) to a ZIP spectral EXR
 *
 * Prints input/output sizes and the reconstruction error against the input.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr.h"

static long file_size(const char *path) {
    FILE *fp = fopen(path, "rb");
    long n;
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fclose(fp);
    return n;
}

static int usage(void) {
    fprintf(stderr,
            "usage: spectral_compress [-dc half|float] [-bits N] [-last N] [-sub 1|2] [-c CODEC] in.exr out.exr\n"
            "       spectral_compress -d [-c CODEC] in.exr out.exr\n"
            "  CODEC: none rle zips zip piz pxr24 b44 b44a htj2k256 htj2k32 zstd jxl\n"
            "  (-zip and -jxl are kept as aliases; default htj2k256 for compression,\n"
            "   zip for -d)\n");
    return 2;
}

static int parse_codec(const char *name, exr_compression *out) {
    if (!strcmp(name, "none")) *out = EXR_COMPRESSION_NONE;
    else if (!strcmp(name, "rle")) *out = EXR_COMPRESSION_RLE;
    else if (!strcmp(name, "zips")) *out = EXR_COMPRESSION_ZIPS;
    else if (!strcmp(name, "zip")) *out = EXR_COMPRESSION_ZIP;
    else if (!strcmp(name, "piz")) *out = EXR_COMPRESSION_PIZ;
    else if (!strcmp(name, "pxr24")) *out = EXR_COMPRESSION_PXR24;
    else if (!strcmp(name, "b44")) *out = EXR_COMPRESSION_B44;
    else if (!strcmp(name, "b44a")) *out = EXR_COMPRESSION_B44A;
    else if (!strcmp(name, "htj2k256")) *out = EXR_COMPRESSION_HTJ2K256;
    else if (!strcmp(name, "htj2k32")) *out = EXR_COMPRESSION_HTJ2K32;
    else if (!strcmp(name, "zstd")) *out = EXR_COMPRESSION_ZSTD;
    else if (!strcmp(name, "jxl")) *out = EXR_COMPRESSION_JXL;
    else return 0;
    return 1;
}

static int save_bands(const exr_spectral_image *s, const char *path,
                      exr_compression comp) {
    exr_image img;
    exr_result rc;
    if (s->type == EXR_SPECTRUM_POLARISED) {
        fprintf(stderr, "polarised decompression output is not supported by this tool\n");
        return 1;
    }
    rc = s->type == EXR_SPECTRUM_REFLECTIVE
             ? exr_spectral_setup_reflective(NULL, s->width, s->height, s->num_wavelengths,
                                             s->wavelengths, s->stokes[0], NULL, &img)
             : exr_spectral_setup_emissive(NULL, s->width, s->height, s->num_wavelengths,
                                           s->wavelengths, s->stokes[0], s->units, &img);
    if (rc == EXR_SUCCESS) rc = exr_save_to_file(path, &img, comp);
    if (rc == EXR_SUCCESS) exr_image_free(&img);
    return rc == EXR_SUCCESS ? 0 : 1;
}

int main(int argc, char **argv) {
    exr_spectral_fourier_params p;
    exr_spectral_image in, back;
    exr_compression comp = EXR_COMPRESSION_HTJ2K256;
    int decompress = 0, codec_given = 0, i, s, nstokes;
    const char *src = NULL, *dst = NULL;
    exr_result rc;

    exr_spectral_fourier_default_params(&p);
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-d")) decompress = 1;
        else if (!strcmp(argv[i], "-zip")) { comp = EXR_COMPRESSION_ZIP; codec_given = 1; }
        else if (!strcmp(argv[i], "-jxl")) { comp = EXR_COMPRESSION_JXL; codec_given = 1; }
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) {
            if (!parse_codec(argv[++i], &comp)) return usage();
            codec_given = 1;
        }
        else if (!strcmp(argv[i], "-dc") && i + 1 < argc)
            p.dc_pixel_type = !strcmp(argv[++i], "half") ? EXR_PIXEL_HALF : EXR_PIXEL_FLOAT;
        else if (!strcmp(argv[i], "-bits") && i + 1 < argc) p.ac_bits = p.ac_bits_last = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-last") && i + 1 < argc) p.ac_bits_last = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-sub") && i + 1 < argc) p.ac_subsample = atoi(argv[++i]);
        else if (!src) src = argv[i];
        else if (!dst) dst = argv[i];
        else return usage();
    }
    if (!src || !dst) return usage();

    rc = exr_spectral_load_from_file(src, NULL, &in);
    if (rc != EXR_SUCCESS) {
        fprintf(stderr, "%s: not a spectral EXR (%d)\n", src, (int)rc);
        return 1;
    }
    if (decompress) {
        int r;
        if (!codec_given) comp = EXR_COMPRESSION_ZIP;
        r = save_bands(&in, dst, comp);
        printf("%s (%ld bytes) -> %s (%ld bytes), %d bands\n", src, file_size(src), dst,
               file_size(dst), in.num_wavelengths);
        exr_spectral_image_free(&in);
        return r;
    }

    {
        exr_image img;
        rc = exr_spectral_fourier_setup(NULL, &in, &p, &img);
        if (rc == EXR_SUCCESS) {
            rc = exr_save_to_file(dst, &img, comp);
            exr_image_free(&img);
        }
        if (rc != EXR_SUCCESS) {
            fprintf(stderr, "compress failed (%d)\n", (int)rc);
            exr_spectral_image_free(&in);
            return 1;
        }
    }

    rc = exr_spectral_load_from_file(dst, NULL, &back);
    if (rc != EXR_SUCCESS || back.num_wavelengths != in.num_wavelengths ||
        back.width != in.width || back.height != in.height) {
        fprintf(stderr, "re-read failed (%d)\n", (int)rc);
        return 1;
    }
    {
        double se = 0.0, maxe = 0.0, sref = 0.0;
        size_t n = (size_t)in.width * in.height * in.num_wavelengths, k;
        nstokes = in.type == EXR_SPECTRUM_POLARISED ? 4 : 1;
        for (s = 0; s < nstokes; ++s)
            for (k = 0; k < n; ++k) {
                double e = (double)back.stokes[s][k] - in.stokes[s][k];
                se += e * e;
                sref += (double)in.stokes[s][k] * in.stokes[s][k];
                if (fabs(e) > maxe) maxe = fabs(e);
            }
        n *= (size_t)nstokes;
        printf("%s: %ld bytes -> %s: %ld bytes (%.1fx), %d bands, dc=%s ac_bits=%d sub=%d\n",
               src, file_size(src), dst, file_size(dst),
               (double)file_size(src) / (double)file_size(dst), in.num_wavelengths,
               p.dc_pixel_type == EXR_PIXEL_HALF ? "half" : "float", p.ac_bits, p.ac_subsample);
        printf("  ac_bits_last=%d RMSE %.3g  max abs error %.3g  relative RMSE %.3g\n", p.ac_bits_last, sqrt(se / n), maxe,
               sqrt(se / (sref > 0 ? sref : 1)));
    }
    exr_spectral_image_free(&in);
    exr_spectral_image_free(&back);
    return 0;
}
