/*
 * TinyEXR - adapters over the JPEG XL codec: deps/nanojpxl decodes
 * (EXR_ENABLE_JXL_DECODE) and encodes (EXR_ENABLE_JXL_ENCODE), or the system
 * libjxl encodes (EXR_JXL_ENCODE_LIBJXL too). Plain C, outside the Safe C
 * ratchet; without the flags every entry point reports EXR_ERROR_UNSUPPORTED.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_internal.h"

#if defined(EXR_ENABLE_JXL_ENCODE) && defined(EXR_JXL_ENCODE_LIBJXL)
#include <jxl/encode.h>
#endif
#if defined(EXR_ENABLE_JXL_DECODE) || defined(EXR_ENABLE_JXL_ENCODE)
#include "nanojpxl.h" /* deps/nanojpxl */
#endif

int exr_jxl_has_encoder(void) {
#ifdef EXR_ENABLE_JXL_ENCODE
    return 1;
#else
    return 0;
#endif
}

int exr_jxl_has_decoder(void) {
#ifdef EXR_ENABLE_JXL_DECODE
    return 1;
#else
    return 0;
#endif
}

uint32_t exr_jxl_chunk_version(void) {
#if defined(EXR_ENABLE_JXL_ENCODE) && defined(EXR_JXL_ENCODE_LIBJXL)
    return 1u;
#else
    return 2u;
#endif
}

#if defined(EXR_ENABLE_JXL_ENCODE) && defined(EXR_JXL_ENCODE_LIBJXL)
exr_result exr_jxl_encode_image(const exr_allocator *a, int type,
                                const void *px, uint32_t w, uint32_t h,
                                int effort, exr_out_buf *out) {
    JxlEncoder *enc = JxlEncoderCreate(NULL);
    JxlEncoderFrameSettings *fs;
    JxlBasicInfo info;
    JxlColorEncoding color;
    JxlPixelFormat fmt = {1, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    JxlEncoderStatus st = JXL_ENC_ERROR;
    size_t cap = 4096, len = 0, avail;
    uint8_t *buf = NULL, *next;
    exr_result rc = EXR_ERROR_UNSUPPORTED; /* libjxl refused the image */

    out->data = NULL;
    out->size = 0;
    if (type != EXR_JXL_UINT16) {
        JxlEncoderDestroy(enc);
        return EXR_ERROR_UNSUPPORTED;
    }
    if (!enc) return EXR_ERROR_OUT_OF_MEMORY;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = 16;
    info.num_color_channels = 1;
    info.uses_original_profile = JXL_TRUE;
    JxlColorEncodingSetToLinearSRGB(&color, JXL_TRUE);
    /* Lossless 16-bit needs codestream level 10, which libjxl wraps in a
     * container. */
    if (JxlEncoderSetCodestreamLevel(enc, 10) != JXL_ENC_SUCCESS ||
        JxlEncoderSetBasicInfo(enc, &info) != JXL_ENC_SUCCESS ||
        JxlEncoderSetColorEncoding(enc, &color) != JXL_ENC_SUCCESS)
        goto done;
    fs = JxlEncoderFrameSettingsCreate(enc, NULL);
    if (!fs || JxlEncoderSetFrameLossless(fs, JXL_TRUE) != JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT,
                                         effort) != JXL_ENC_SUCCESS ||
        JxlEncoderAddImageFrame(fs, &fmt, px, (size_t)w * h * 2u) !=
            JXL_ENC_SUCCESS)
        goto done;
    JxlEncoderCloseInput(enc);
    for (;;) {
        uint8_t *grown = (uint8_t *)exr_malloc(a, cap);
        if (!grown) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        if (len) memcpy(grown, buf, len);
        exr_free(a, buf);
        buf = grown;
        next = buf + len;
        avail = cap - len;
        st = JxlEncoderProcessOutput(enc, &next, &avail);
        len = (size_t)(next - buf);
        if (st != JXL_ENC_NEED_MORE_OUTPUT) break;
        if (cap > SIZE_MAX / 2u) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        cap *= 2u;
    }
    if (st != JXL_ENC_SUCCESS) goto done;
    out->data = buf;
    out->size = len;
    buf = NULL;
    rc = EXR_SUCCESS;
done:
    exr_free(a, buf);
    JxlEncoderDestroy(enc);
    return rc;
}
#elif defined(EXR_ENABLE_JXL_ENCODE)
exr_result exr_jxl_encode_image(const exr_allocator *a, int type,
                                const void *px, uint32_t w, uint32_t h,
                                int effort, exr_out_buf *out) {
    const size_t cap = type == EXR_JXL_FLOAT32
                           ? nanojpxl_encode_bound_float32(w, h)
                           : nanojpxl_encode_bound(w, h);
    nanojpxl_result r;
    uint8_t *buf;
    size_t len = 0;

    (void)effort; /* nanojpxl has one setting */
    out->data = NULL;
    out->size = 0;
    if (!cap) return EXR_ERROR_UNSUPPORTED;
    buf = (uint8_t *)exr_malloc(a, cap);
    if (!buf) return EXR_ERROR_OUT_OF_MEMORY;
    if (type == EXR_JXL_FLOAT32)
        r = nanojpxl_encode_float32(buf, cap, &len, (const float *)px, w, h, w);
    else if (type == EXR_JXL_FLOAT16)
        r = nanojpxl_encode_float16(buf, cap, &len, (const uint16_t *)px, w, h,
                                    w);
    else
        r = nanojpxl_encode_gray16(buf, cap, &len, (const uint16_t *)px, w, h,
                                   w);
    if (r != NANOJPXL_OK) {
        exr_free(a, buf);
        return EXR_ERROR_UNSUPPORTED; /* too large to code */
    }
    out->data = buf;
    out->size = len;
    return EXR_SUCCESS;
}
#else
exr_result exr_jxl_encode_image(const exr_allocator *a, int type,
                                const void *px, uint32_t w, uint32_t h,
                                int effort, exr_out_buf *out) {
    (void)a; (void)type; (void)px; (void)w; (void)h; (void)effort;
    out->data = NULL;
    out->size = 0;
    return EXR_ERROR_UNSUPPORTED;
}
#endif

#if defined(EXR_ENABLE_JXL_ENCODE) && defined(EXR_JXL_ENCODE_LIBJXL)
int exr_jxl_has_lossy_encoder(void) { return 1; }

exr_result exr_jxl_encode_lossy(const exr_allocator *a, const float *px,
                                uint32_t w, uint32_t h, uint32_t nc,
                                float distance, exr_out_buf *out) {
    JxlEncoder *enc = JxlEncoderCreate(NULL);
    JxlEncoderFrameSettings *fs;
    JxlBasicInfo info;
    JxlColorEncoding color;
    JxlPixelFormat fmt = {0, JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0};
    JxlEncoderStatus st = JXL_ENC_ERROR;
    size_t cap = 4096, len = 0, avail;
    uint8_t *buf = NULL, *next;
    exr_result rc = EXR_ERROR_UNSUPPORTED; /* libjxl refused the image */

    out->data = NULL;
    out->size = 0;
    if (!enc) return EXR_ERROR_OUT_OF_MEMORY;
    fmt.num_channels = nc;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = w;
    info.ysize = h;
    info.bits_per_sample = 32;
    info.exponent_bits_per_sample = 8;
    info.num_color_channels = nc;
    info.uses_original_profile = JXL_FALSE;
    JxlColorEncodingSetToLinearSRGB(&color, nc == 1);
    if (JxlEncoderSetBasicInfo(enc, &info) != JXL_ENC_SUCCESS ||
        JxlEncoderSetColorEncoding(enc, &color) != JXL_ENC_SUCCESS)
        goto done;
    fs = JxlEncoderFrameSettingsCreate(enc, NULL);
    /* one plain VarDCT frame: what nanojpxl reads */
    if (!fs || JxlEncoderSetFrameDistance(fs, distance) != JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT, 5) !=
            JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_PATCHES,
                                         0) != JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_DOTS, 0) !=
            JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_NOISE, 0) !=
            JXL_ENC_SUCCESS ||
        JxlEncoderFrameSettingsSetOption(
            fs, JXL_ENC_FRAME_SETTING_RESAMPLING, 1) != JXL_ENC_SUCCESS ||
        JxlEncoderAddImageFrame(fs, &fmt, px, (size_t)w * h * nc * 4u) !=
            JXL_ENC_SUCCESS)
        goto done;
    JxlEncoderCloseInput(enc);
    for (;;) {
        uint8_t *grown = (uint8_t *)exr_malloc(a, cap);
        if (!grown) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        if (len) memcpy(grown, buf, len);
        exr_free(a, buf);
        buf = grown;
        next = buf + len;
        avail = cap - len;
        st = JxlEncoderProcessOutput(enc, &next, &avail);
        len = (size_t)(next - buf);
        if (st != JXL_ENC_NEED_MORE_OUTPUT) break;
        if (cap > SIZE_MAX / 2u) { rc = EXR_ERROR_OUT_OF_MEMORY; goto done; }
        cap *= 2u;
    }
    if (st != JXL_ENC_SUCCESS) goto done;
    out->data = buf;
    out->size = len;
    buf = NULL;
    rc = EXR_SUCCESS;
done:
    exr_free(a, buf);
    JxlEncoderDestroy(enc);
    return rc;
}
#else
int exr_jxl_has_lossy_encoder(void) { return 0; }

exr_result exr_jxl_encode_lossy(const exr_allocator *a, const float *px,
                                uint32_t w, uint32_t h, uint32_t nc,
                                float distance, exr_out_buf *out) {
    (void)a; (void)px; (void)w; (void)h; (void)nc; (void)distance;
    out->data = NULL;
    out->size = 0;
    return EXR_ERROR_UNSUPPORTED;
}
#endif

#ifdef EXR_ENABLE_JXL_DECODE
exr_result exr_jxl_decode_lossy(const exr_allocator *a, const uint8_t *data,
                                size_t size, float *px, uint32_t w, uint32_t h,
                                uint32_t nc) {
    const size_t need = nanojpxl_decode_lossy_workspace_size(w, h);
    void *workspace;
    nanojpxl_result r;

    if (!need) return EXR_ERROR_CORRUPT;
    workspace = exr_malloc(a, need);
    if (!workspace) return EXR_ERROR_OUT_OF_MEMORY;
    r = nanojpxl_decode_lossy(px, w, h, nc, (size_t)w * nc, data, size,
                              workspace, need);
    exr_free(a, workspace);
    return r == NANOJPXL_OK ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}
#else
exr_result exr_jxl_decode_lossy(const exr_allocator *a, const uint8_t *data,
                                size_t size, float *px, uint32_t w, uint32_t h,
                                uint32_t nc) {
    (void)a; (void)data; (void)size; (void)px; (void)w; (void)h; (void)nc;
    return EXR_ERROR_UNSUPPORTED;
}
#endif

#ifdef EXR_ENABLE_JXL_DECODE
exr_result exr_jxl_decode_image(const exr_allocator *a, int type,
                                const uint8_t *data, size_t size, void *px,
                                uint32_t w, uint32_t h) {
    const size_t need = nanojpxl_decode_workspace_size(w, h);
    void *workspace;
    nanojpxl_result r;

    if (!need) return EXR_ERROR_CORRUPT;
    workspace = exr_malloc(a, need);
    if (!workspace) return EXR_ERROR_OUT_OF_MEMORY;
    /* Exactly the image the chunk geometry calls for, and nothing else. */
    if (type == EXR_JXL_FLOAT32)
        r = nanojpxl_decode_float32((float *)px, w, h, w, data, size,
                                    workspace, need);
    else if (type == EXR_JXL_FLOAT16)
        r = nanojpxl_decode_float16((uint16_t *)px, w, h, w, data, size,
                                    workspace, need);
    else
        r = nanojpxl_decode_gray16((uint16_t *)px, w, h, w, data, size,
                                   workspace, need);
    exr_free(a, workspace);
    return r == NANOJPXL_OK ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}
#else
exr_result exr_jxl_decode_image(const exr_allocator *a, int type,
                                const uint8_t *data, size_t size, void *px,
                                uint32_t w, uint32_t h) {
    (void)a; (void)type; (void)data; (void)size; (void)px; (void)w; (void)h;
    return EXR_ERROR_UNSUPPORTED;
}
#endif
