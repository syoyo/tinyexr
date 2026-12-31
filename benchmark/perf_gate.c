/*
 * TinyEXR v3 - performance regression gate.
 *
 * Usage:
 *   build/perf_gate benchmark/perf_baseline.txt
 *   build/perf_gate --print [image.exr]     # print throughput, no gate
 *
 * Measures best-of-3 encode/decode throughput (megapixels/s) for a fixed codec
 * matrix on data/asakusa.exr and compares each against a floor from the
 * baseline file. Exit status is non-zero if any measurement is below its floor.
 * The floors are deliberately conservative: this catches large regressions on
 * noisy shared CI runners, not small fluctuations.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define _POSIX_C_SOURCE 199309L

#include "exr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_CODECS 16

typedef struct floor_entry {
    char name[32];
    double encode_floor;
    double decode_floor;
    int seen;
} floor_entry;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void encode_once(const exr_image *img, exr_compression c) {
    void *out = NULL;
    size_t sz = 0;
    if (EXR_OK(exr_save_to_memory(&out, &sz, NULL, img, c))) free(out);
}

static void decode_once(const void *buf, size_t sz) {
    exr_image img;
    memset(&img, 0, sizeof(img));
    if (EXR_OK(exr_load_from_memory(buf, sz, NULL, &img))) exr_image_free(&img);
}

/* Best-of-3 average seconds per operation (each round runs >= min_sec). */
static double best_time(void (*fn)(void), void *arg, double min_sec) {
    double best = 1e9;
    int round;

    (void)arg;
    for (round = 0; round < 3; ++round) {
        double t0 = now_sec(), elapsed;
        long iters = 0;
        do {
            fn();
            ++iters;
            elapsed = now_sec() - t0;
        } while (elapsed < min_sec);
        elapsed /= (double)iters;
        if (elapsed < best) best = elapsed;
    }
    return best;
}

/* Trivial wrappers to bind context through file-static state for best_time. */
static const exr_image *g_img;
static exr_compression g_comp;
static const void *g_buf;
static size_t g_buf_size;

static void do_encode(void) { encode_once(g_img, g_comp); }
static void do_decode(void) { decode_once(g_buf, g_buf_size); }

static int load_baseline(const char *path, floor_entry *entries, int max) {
    FILE *fp = fopen(path, "r");
    char line[256];
    int n = 0;
    if (!fp) return -1;
    while (fgets(line, sizeof(line), fp)) {
        char name[32];
        double enc, dec;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "%31s %lf %lf", name, &enc, &dec) != 3) continue;
        if (n >= max) break;
        strncpy(entries[n].name, name, sizeof(entries[n].name) - 1);
        entries[n].name[sizeof(entries[n].name) - 1] = '\0';
        entries[n].encode_floor = enc;
        entries[n].decode_floor = dec;
        entries[n].seen = 0;
        ++n;
    }
    fclose(fp);
    return n;
}

static floor_entry *find_entry(floor_entry *entries, int n, const char *name) {
    int i;
    for (i = 0; i < n; ++i)
        if (strcmp(entries[i].name, name) == 0) return &entries[i];
    return NULL;
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        exr_compression comp;
    } codecs[] = {
        {"RLE", EXR_COMPRESSION_RLE},
        {"ZIP", EXR_COMPRESSION_ZIP},
        {"ZIPS", EXR_COMPRESSION_ZIPS},
        {"PIZ", EXR_COMPRESSION_PIZ},
        {"PXR24", EXR_COMPRESSION_PXR24},
        {"B44", EXR_COMPRESSION_B44},
        {"B44A", EXR_COMPRESSION_B44A},
        {"ZSTD", EXR_COMPRESSION_ZSTD},
        {"HTJ2K256", EXR_COMPRESSION_HTJ2K256},
        {"HTJ2K32", EXR_COMPRESSION_HTJ2K32},
    };
    const char *image = "data/asakusa.exr";
    const char *baseline = NULL;
    int print_only = 0;
    floor_entry entries[MAX_CODECS];
    int n_entries = 0;
    int failures = 0;
    int checked = 0;
    size_t i;
    exr_image img;
    double mpix;

    if (argc > 1 && strcmp(argv[1], "--print") == 0) {
        print_only = 1;
        if (argc > 2) image = argv[2];
    } else if (argc > 1) {
        baseline = argv[1];
    } else {
        baseline = "benchmark/perf_baseline.txt";
    }

    if (!print_only) {
        n_entries = load_baseline(baseline, entries, MAX_CODECS);
        if (n_entries < 0) {
            fprintf(stderr, "perf-gate: cannot read baseline %s\n", baseline);
            return 2;
        }
    }

    memset(&img, 0, sizeof(img));
    if (!EXR_OK(exr_load_from_file(image, NULL, &img)) || img.num_parts <= 0) {
        fprintf(stderr, "perf-gate: failed to load %s\n", image);
        return 2;
    }
    mpix = (double)img.parts[0].width * (double)img.parts[0].height / 1e6;
    printf("perf-gate: %s (%dx%d, %.3f MP)\n", image, img.parts[0].width,
           img.parts[0].height, mpix);
    printf("  %-10s %12s %12s\n", "codec", "encode MP/s", "decode MP/s");

    for (i = 0; i < sizeof(codecs) / sizeof(codecs[0]); ++i) {
        void *buf = NULL;
        size_t buf_size = 0;
        double enc_mp, dec_mp, enc_t, dec_t;
        floor_entry *e;

        g_img = &img;
        g_comp = codecs[i].comp;
        if (!EXR_OK(exr_save_to_memory(&buf, &buf_size, NULL, &img,
                                       codecs[i].comp)) ||
            !buf) {
            printf("  %-10s %12s %12s\n", codecs[i].name, "(n/a)", "(n/a)");
            continue;
        }

        enc_t = best_time(do_encode, NULL, 0.05);
        g_buf = buf;
        g_buf_size = buf_size;
        dec_t = best_time(do_decode, NULL, 0.05);
        enc_mp = enc_t > 0 ? mpix / enc_t : 0;
        dec_mp = dec_t > 0 ? mpix / dec_t : 0;

        if (print_only) {
            printf("  %-10s %12.1f %12.1f\n", codecs[i].name, enc_mp, dec_mp);
        } else {
            e = find_entry(entries, n_entries, codecs[i].name);
            if (!e) {
                printf("  %-10s %12.1f %12.1f  (no floor)\n", codecs[i].name,
                       enc_mp, dec_mp);
            } else {
                int ok = enc_mp >= e->encode_floor && dec_mp >= e->decode_floor;
                e->seen = 1;
                ++checked;
                if (!ok) ++failures;
                printf("  %-10s %12.1f %12.1f  floor %7.1f/%7.1f  %s\n",
                       codecs[i].name, enc_mp, dec_mp, e->encode_floor,
                       e->decode_floor, ok ? "ok" : "BELOW FLOOR");
            }
        }
        free(buf);
    }
    exr_image_free(&img);

    if (print_only) return 0;

    for (i = 0; i < (size_t)n_entries; ++i) {
        if (!entries[i].seen) {
            printf("  warning: baseline codec %s was not measured\n",
                   entries[i].name);
        }
    }
    if (checked == 0) {
        fprintf(stderr, "perf-gate: no codec matched the baseline\n");
        return 2;
    }
    printf("perf-gate: %d codecs checked, %d below floor\n", checked, failures);
    return failures ? 1 : 0;
}
