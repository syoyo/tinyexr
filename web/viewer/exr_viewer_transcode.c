/*
 * TinyEXR v3 - lazy JPEG XL transcode side module for the browser viewer.
 *
 * The main viewer build leaves JPEG XL out to keep the wasm small. When it
 * meets an EXR_COMPRESSION_JXL file it loads this module on demand, decodes the
 * image with the JXL-enabled library and re-encodes it losslessly as ZIP, which
 * the main module can read.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr.h"

#include <stdint.h>
#include <stdlib.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define EXRV_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define EXRV_EXPORT
#endif

/* Decode `size` bytes of EXR and re-encode as ZIP. Returns an owned buffer (free
 * with exrv_transcode_free) and stores its length in *out_size, or NULL. */
EXRV_EXPORT uint8_t *exrv_transcode(const uint8_t *data, int size,
                                   int *out_size) {
    exr_image img;
    void *out = NULL;
    size_t out_len = 0;
    exr_result rc;
    if (!data || size <= 0 || !out_size) return NULL;
    *out_size = 0;
    rc = exr_load_from_memory(data, (size_t)size, NULL, &img);
    if (!EXR_OK(rc)) return NULL;
    rc = exr_save_to_memory(&out, &out_len, NULL, &img, EXR_COMPRESSION_ZIP);
    exr_image_free(&img);
    if (!EXR_OK(rc) || !out) {
        free(out);
        return NULL;
    }
    if (out_len > 0x7fffffffu) {
        free(out);
        return NULL;
    }
    *out_size = (int)out_len;
    return (uint8_t *)out;
}

EXRV_EXPORT void exrv_transcode_free(uint8_t *p) { free(p); }
