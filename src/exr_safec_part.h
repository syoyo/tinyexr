/*
 * TinyEXR - audited Safe C views of the legacy part/header structs.
 *
 * exr_header, exr_part and the half converters are declared in the
 * not-yet-ported legacy headers, whose pointer fields carry no bounds. These
 * helpers attach the documented element counts (header.num_channels channels;
 * images[c] planes of the caller-computed byte size) in one place, so checked
 * translation units index them with bounds. None keeps a pointer. Include
 * after exr_safec_helpers.h.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_SAFEC_PART_H_
#define TINYEXR_EXR_SAFEC_PART_H_

#include "exr_safec_helpers.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

static inline size_t exr_sc_num_channels(const exr_header *h) {
    return h->num_channels > 0 ? (size_t)h->num_channels : 0;
}

/* hdr->channels holds num_channels entries. */
__unsafe static inline const exr_channel *__counted_by(n)
exr_sc_channels(const exr_header *h, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const exr_channel *, h->channels, n * sizeof(exr_channel)); }
}
__unsafe static inline exr_channel *__counted_by(n)
exr_sc_channels_mut(exr_header *h, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_channel *, h->channels, n * sizeof(exr_channel)); }
}
__unsafe static inline int exr_sc_has_channels(const exr_header *h) {
    return h->channels != NULL;
}

/* part->images holds header.num_channels planes. */
/* An attribute of h by name, or NULL (h->attrs may be NULL). */
__unsafe static inline const exr_attr *_Nullable
exr_sc_find_attr(const exr_header *h, const char *name) {
    return exr_attr_find(h->attrs, name);
}
__unsafe static inline int exr_sc_part_has_images(const exr_part *p) {
    return p->images != NULL;
}
__unsafe static inline void *_Nullable exr_sc_part_image(const exr_part *p, int32_t c) {
    void *__single src = NULL;
    size_t n = exr_sc_num_channels(&p->header);
    if (c >= 0 && (size_t)c < n) {
        __unsafe {
            void *__single *imgs =
                __unsafe_forge_bidi_indexable(void *__single *, p->images, n * sizeof(void *));
            src = imgs[c];
        }
    }
    return src;
}
/* images[c] holds `bytes` bytes of channel c, or is NULL. */
__unsafe static inline const uint8_t *_Nullable __bidi_indexable
exr_sc_part_plane(const exr_part *p, int32_t c, size_t bytes) {
    const void *__single _Nullable src = exr_sc_part_image(p, c);
    (void)bytes; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, src, src ? bytes : 0); }
}
/* Store an owned attribute list into the part header (the part then owns it). */
__unsafe static inline void exr_sc_part_set_attrs(exr_int_part *p, exr_attr_list *list) {
    p->header.attrs = list;
}

/* Store an owned plane into images[c] (the part then owns it). */
__unsafe static inline void exr_sc_part_set_image(exr_part *p, int32_t c,
                                                  void *_Nullable plane) {
    size_t n = exr_sc_num_channels(&p->header);
    (void)n; /* bound only under Safe C */
    __unsafe {
        void *__single *imgs =
            __unsafe_forge_bidi_indexable(void *__single *, p->images, n * sizeof(void *));
        imgs[c] = plane;
    }
}

/* exr_half.c conversions over native-endian uint16 storage held as bytes. */
__unsafe static inline void exr_sc_half_to_float(float *__counted_by(n) dst,
                                                 const uint8_t *__counted_by(2 * n) src,
                                                 size_t n) {
    exr_half_to_float((const uint16_t *)src, dst, n);
}
__unsafe static inline void exr_sc_float_to_half(uint8_t *__counted_by(2 * n) dst,
                                                 const float *__counted_by(n) src,
                                                 size_t n) {
    exr_float_to_half(src, (uint16_t *)dst, n);
}

/* Legacy exr_part_free (exr_image.c). */
#ifndef EXR_SC_CORE_TU
/* exr_block_uncompressed_size over a header's channel list. */
static inline exr_result exr_sc_block_size(const exr_header *h, int32_t x,
                                           int32_t y, int32_t width,
                                           int32_t num_lines, size_t *out_size) {
    size_t n = exr_sc_num_channels(h);
    return exr_block_uncompressed_size(exr_sc_channels(h, n), (int32_t)n, x, y,
                                       width, num_lines, out_size);
}
/* A part with no storage (every field zero). */
__unsafe static inline void exr_sc_part_zero(exr_part *p) {
    memset(p, 0, sizeof(*p));
}
static inline void exr_sc_part_free(const exr_allocator *a, exr_part *p) {
    exr_part_free(a, p);
}

__unsafe static inline const exr_allocator *_Static _Nullable exr_sc_default_allocator(void) {
    return exr_default_allocator();
}
#endif /* EXR_SC_CORE_TU */

/* Owned float array of n elements; the allocator promises suitable alignment. */
__unsafe static inline float *_Owned _Nullable __counted_by(n)
exr_sc_alloc_f32(const exr_allocator *a, size_t n) {
    size_t bytes;
    if (exr_mul_ovf(n, sizeof(float), &bytes)) return NULL;
    float *p = (float *)exr_malloc(a, bytes ? bytes : 1);
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? bytes : 0); }
}

/* Checked size arithmetic (exr_internal.h has no ownership contract). */
static inline int exr_sc_mul_ovf(size_t a, size_t b, size_t *out) {
    return exr_mul_ovf(a, b, out);
}
static inline int exr_sc_add_ovf(size_t a, size_t b, size_t *out) {
    return exr_add_ovf(a, b, out);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TINYEXR_EXR_SAFEC_PART_H_ */
