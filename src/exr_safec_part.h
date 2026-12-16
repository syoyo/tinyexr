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
static inline int exr_sc_has_channels(const exr_header *h) {
    return h->channels != NULL;
}

/* part->images holds header.num_channels planes. */
/* An attribute of h by name, or NULL (h->attrs may be NULL). */
static inline const exr_attr *_Nullable
exr_sc_find_attr(const exr_header *h, const char *name) {
    return exr_attr_find(h->attrs, name);
}
static inline int exr_sc_part_has_images(const exr_part *p) {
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
static inline void exr_sc_half_to_float(float *__counted_by(n) dst,
                                                 const uint8_t *__counted_by(2 * n) src,
                                                 size_t n) {
    __unsafe { exr_half_to_float((const uint16_t *)src, dst, n); }
}
static inline void exr_sc_float_to_half(uint8_t *__counted_by(2 * n) dst,
                                                 const float *__counted_by(n) src,
                                                 size_t n) {
    __unsafe { exr_float_to_half(src, (uint16_t *)dst, n); }
}

/* A LUT3D's float data (size^3 RGB triples by the documented contract). */
__unsafe static inline const float *__counted_by(n)
exr_sc_lut_data(const exr_lut3d *lut, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const float *, lut->data, n * sizeof(float));
}
__unsafe static inline int exr_sc_lut_has_data(const exr_lut3d *lut) {
    return lut->data != NULL;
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
static inline void exr_sc_part_free(const exr_allocator *a, exr_part *p) {
    exr_part_free(a, p);
}

static inline const exr_allocator *_Static _Nullable exr_sc_default_allocator(void) {
    return exr_default_allocator();
}
#endif /* EXR_SC_CORE_TU */

/* A part with no storage (every field zero). */
__unsafe static inline void exr_sc_part_zero(exr_part *p) {
    memset(p, 0, sizeof(*p));
}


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

/* Appended accessors (outside the guard above; include-once by usage). */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Spectral image accessors (legacy struct fields). */
__unsafe static inline void exr_sc_spec_clear(exr_spectral_image *img) {
    *img = (exr_spectral_image){0};
}
static inline float *__counted_by(n)
exr_sc_spec_stokes(const exr_spectral_image *img, int32_t s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        float *p = img->stokes[s];
        return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0);
    }
}
__unsafe static inline float *__counted_by(n)
exr_sc_spec_wavelengths(const exr_spectral_image *img, size_t n) {
    (void)n; /* bound only under Safe C */
    float *p = img->wavelengths;
    return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0);
}
static float *_Owned _Nullable __counted_by(n)
exr_sc_calloc_f32(const exr_allocator *a, size_t n);
static inline void exr_sc_spec_set_stokes(exr_spectral_image *img, int32_t s,
                                                  float *_Owned _Nullable p) {
    __unsafe { img->stokes[s] = p; }
}

static inline int exr_sc_spec_alloc_stokes(exr_spectral_image *img,
                                                    const exr_allocator *a,
                                                    int32_t s, size_t bytes) {
    float *_Owned _Nullable p = exr_sc_calloc_f32(a, bytes / sizeof(float));
    if (!p) return 0;
    exr_sc_spec_set_stokes(img, s, p);
    return 1;
}
__unsafe static inline void exr_sc_spec_release(exr_spectral_image *img) {
    int s;
    exr_free(&img->alloc, img->wavelengths);
    for (s = 0; s < 4; ++s) exr_free(&img->alloc, img->stokes[s]);
}
__unsafe static inline exr_result exr_sc_spec_image_alloc(const exr_allocator *a,
                                                          exr_image *img, int32_t nch) {
    exr_part *part = (exr_part *)exr_calloc(a, 1, sizeof(exr_part));
    exr_channel *chans;
    void **images;
    if (!part) return EXR_ERROR_OUT_OF_MEMORY;
    chans = (exr_channel *)exr_calloc(a, (size_t)nch, sizeof(exr_channel));
    images = (void **)exr_calloc(a, (size_t)nch, sizeof(void *));
    if (!chans || !images) return EXR_ERROR_OUT_OF_MEMORY;
    img->parts = __unsafe_forge_bidi_indexable(exr_part *, part, sizeof(exr_part));
    img->num_parts = 1;
    part->header.channels = __unsafe_forge_bidi_indexable(
        exr_channel *, chans, (size_t)nch * sizeof(exr_channel));
    part->header.num_channels = nch;
    part->images = images;
    return EXR_SUCCESS;
}
static inline exr_part *_Nullable exr_sc_spec_part0(exr_image *img) {
    return img->parts ? &img->parts[0] : NULL;
}
static inline float *__counted_by(n)
exr_sc_spec_plane_f32(const exr_part *p, int32_t c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        void *__single src = exr_sc_part_image(p, c);
        return __unsafe_forge_bidi_indexable(float *, src, src ? n * sizeof(float) : 0);
    }
}
static inline uint8_t *__counted_by(n)
exr_sc_spec_plane_u8(const exr_part *p, int32_t c, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        void *__single src = exr_sc_part_image(p, c);
        return __unsafe_forge_bidi_indexable(uint8_t *, src, src ? n : 0);
    }
}
static inline float *_Owned _Nullable __counted_by(n)
exr_sc_calloc_f32(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        return __unsafe_forge_bidi_indexable(
            float *, exr_calloc(a, n ? n : 1, sizeof(float)), n * sizeof(float));
    }
}
__unsafe static inline const uint8_t *_Nullable __bidi_indexable
exr_sc_attr_data(const exr_header *h, const char *name, const char *type,
                 size_t *size) {
    exr_attribute at;
    *size = 0;
    if (exr_header_find_attribute(h, name, &at) != EXR_SUCCESS) return NULL;
    if (!at.type_name || exr_strcmp(at.type_name, type) != 0 || !at.data) return NULL;
    *size = at.size;
    return __unsafe_forge_bidi_indexable(const uint8_t *, at.data, at.size);
}
__unsafe static inline float *_Nullable __counted_by(n)
exr_sc_spec_alloc_plane(exr_part *part, const exr_allocator *a, int32_t c, size_t n) {
    float *plane = (float *)exr_malloc(a, n ? n * sizeof(float) : 1);
    if (!plane) return NULL;
    exr_sc_part_set_image(part, c, plane);
    return __unsafe_forge_bidi_indexable(float *, plane, n * sizeof(float));
}
__unsafe static inline uint8_t *_Nullable __counted_by(bytes)
exr_sc_spec_alloc_plane_u8(exr_part *part, const exr_allocator *a, int32_t c,
                           size_t bytes) {
    uint8_t *plane = (uint8_t *)exr_malloc(a, bytes ? bytes : 1);
    if (!plane) return NULL;
    exr_sc_part_set_image(part, c, plane);
    return __unsafe_forge_bidi_indexable(uint8_t *, plane, bytes);
}

/* Reader input-state accessors (the reader's buffers are legacy fields). */
static inline const uint8_t *_Nullable exr_sc_reader_mem(const exr_reader *r) {
    return r->mem;
}
__unsafe static inline void exr_sc_reader_set_mem(exr_reader *r, const uint8_t *_Nullable mem,
                                                  size_t size) {
    r->mem = mem ? __unsafe_forge_bidi_indexable(const uint8_t *, mem, size) : NULL;
    r->mem_size = size;
}
__unsafe static inline exr_int_part *__counted_by(n)
exr_sc_reader_parts(const exr_reader *r, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_int_part *, r->parts,
                                         n * sizeof(exr_int_part));
}
static inline uint64_t *__counted_by(n)
exr_sc_part_offsets(const exr_int_part *part, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, part->offsets,
                                         n * sizeof(uint64_t)); }
}
static inline uint8_t *__counted_by(n)
exr_sc_buffer_data(exr_input_buffer *b, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, b->data, n); }
}
__unsafe static inline uint8_t *_Owned _Nullable
exr_sc_buffer_take_data(exr_input_buffer *b) {
    return (uint8_t *_Owned _Nullable)b->data;
}
__unsafe static inline void exr_sc_buffer_set_data(exr_input_buffer *b,
                                                   uint8_t *_Owned _Nullable __counted_by(cap) p,
                                                   size_t cap) {
    (void)__unsafe_forge_single(void *, p); /* provenance-preserving store below */
    b->data = (uint8_t *_Unchecked)p;
    b->capacity = cap;
}
__unsafe static inline void exr_sc_buffer_zero(exr_input_buffer *b) {
    memset(b, 0, sizeof(*b));
}
static inline int exr_sc_buffer_ptr_eq(const exr_input_buffer *b,
                                                 const uint8_t *_Nullable p) {
    return b->data == p;
}
static inline exr_input_buffer *exr_sc_reader_range(exr_reader *r, int i) {
    return &r->ranges[i];
}
static inline exr_input_buffer *exr_sc_reader_prefix(exr_reader *r) {
    return &r->prefix;
}
static inline exr_input_buffer *_Nullable exr_sc_reader_pending_buffer(const exr_reader *r) {
    return r->pending_buffer;
}
__unsafe static inline void exr_sc_reader_set_pending(exr_reader *r,
                                                      exr_input_buffer *b,
                                                      uint64_t offset, size_t len) {
    r->have_pending = 1;
    r->pending_buffer = b;
    r->pending.offset = offset;
    r->pending.size = len;
}
static inline void exr_sc_reader_clear_pending(exr_reader *r) {
    r->have_pending = 0;
    r->pending_buffer = NULL;
}
static inline exr_context *_Nullable exr_sc_reader_context(const exr_reader *r) {
    return r->context;
}
__unsafe static inline exr_result exr_sc_reader_read(exr_reader *r, uint64_t offset,
                                                     size_t len, uint8_t *buf) {
    return r->src.read(r->src.user, offset, len, buf);
}
__unsafe static inline void exr_sc_buffer_store(exr_input_buffer *b,
                                                uint8_t *_Nullable __counted_by(size) data,
                                                size_t size) {
    memset(b, 0, sizeof(*b));
    b->data = data;
    b->capacity = size;
}
static inline uint8_t *_Nullable exr_sc_buffer_ptr(const exr_input_buffer *b) {
    return b->data;
}
__unsafe static inline void exr_sc_free_u8(const exr_allocator *a, uint8_t *_Nullable p) {
    exr_free(a, __unsafe_forge_single(void *, (void *)p));
}
__unsafe static inline const exr_channel *_Nullable __counted_by_or_null(n)
exr_sc_layout_channels(const exr_zstd_layout *l, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, l->channels,
                                         n * sizeof(exr_channel));
}
__unsafe static inline int exr_sc_layout_has_counts(const exr_zstd_layout *l) {
    return l->counts != NULL;
}
__unsafe static inline int exr_sc_layout_has_cum(const exr_zstd_layout *l) {
    return l->cum != NULL;
}
__unsafe static inline int32_t exr_sc_layout_count_at(const exr_zstd_layout *l,
                                                     size_t idx) {
    return l->counts[idx];
}
__unsafe static inline const uint8_t *__counted_by(4)
exr_sc_layout_cum_entry(const exr_zstd_layout *l, size_t byte_off) {
    (void)byte_off; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const uint8_t *, l->cum + byte_off, 4);
}

/* Deep part arrays (deep readers' audited views). */
static inline const int32_t *__counted_by(n)
exr_sc_dp_counts(const exr_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const int32_t *, p->deep_sample_counts,
                                         n * sizeof(int32_t)); }
}
static inline int32_t *__counted_by(n)
exr_sc_dp_counts_mut(exr_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, p->deep_sample_counts,
                                         n * sizeof(int32_t)); }
}
__unsafe static inline const uint8_t *__counted_by(n)
exr_sc_dp_cplane(const exr_part *p, int c, size_t n) {
    (void)n; /* bound only under Safe C */
    void *const *imgs = __unsafe_forge_bidi_indexable(
        void *const *, p->deep_images,
        exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(const uint8_t *, imgs[c], n);
}
__unsafe static inline uint8_t *__counted_by(n)
exr_sc_dp_plane(exr_part *p, int c, size_t n) {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, p->deep_images,
        exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);
}
static inline const uint64_t *__counted_by(n)
exr_sc_dp_offsets(const exr_int_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, p->offsets,
                                         n * sizeof(uint64_t)); }
}
__unsafe static inline int exr_sc_dp_alloc_plane(exr_part *out,
                                                const exr_allocator *a, int c,
                                                size_t bytes, int zero) {
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, out->deep_images,
        exr_sc_num_channels(&out->header) * sizeof(void *));
    imgs[c] = zero ? exr_calloc(a, bytes ? bytes : 1, 1)
                   : exr_malloc(a, bytes ? bytes : 1);
    return imgs[c] != NULL;
}
__unsafe static inline void exr_sc_layout_set_channels(exr_zstd_layout *l,
                                                       int32_t nch,
                                                       const exr_channel *__counted_by(nch) chs) {
    l->num_channels = nch;
    l->channels = chs;
}
__unsafe static inline void exr_sc_layout_set_counts(exr_zstd_layout *l,
                                                     const int32_t *counts) {
    l->counts = counts;
}
__unsafe static inline void exr_sc_layout_set_cum(exr_zstd_layout *l,
                                                  const uint8_t *cum) {
    l->cum = cum;
}
__unsafe static inline void *exr_sc_dp_images_ptr(exr_part *p) {
    return p->deep_images;
}
__unsafe static inline uint8_t *__counted_by(n)
exr_sc_buffer_bytes(const exr_buffer *b, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(uint8_t *, b->data, n);
}
__unsafe static inline int exr_sc_dp_alloc_arrays(exr_part *out,
                                                  const exr_allocator *a,
                                                  size_t npix, int nch) {
    out->deep_sample_counts = __unsafe_forge_bidi_indexable(
        int32_t *, (int32_t *)exr_calloc(a, npix, sizeof(int32_t)),
        npix * sizeof(int32_t));
    out->width = out->width;
    out->height = out->height;
    out->deep_images =
        (void **)exr_calloc(a, nch ? (size_t)nch : 1, sizeof(void *));
    return out->deep_sample_counts && out->deep_images;
}
__unsafe static inline void *exr_sc_buffer_data_ptr(const exr_buffer *b) {
    return b->data;
}
__unsafe static inline void exr_sc_dp_level_free(const exr_allocator *a,
                                                 exr_part *level) {
    int c;
    if (!level) return;
    if (level->deep_images) {
        void **imgs = __unsafe_forge_bidi_indexable(
            void **, level->deep_images,
            exr_sc_num_channels(&level->header) * sizeof(void *));
        for (c = 0; c < level->header.num_channels; ++c) exr_free(a, imgs[c]);
        exr_free(a, level->deep_images);
    }
    exr_free(a, level->deep_sample_counts);
    level->deep_images = NULL;
    level->deep_sample_counts = NULL;
    level->width = level->width;
    level->height = level->height;
}
__unsafe static inline exr_buffer *__counted_by(n)
exr_sc_dp_bufs(exr_buffer *p, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_buffer *, p, n * sizeof(exr_buffer));
}
static inline uintptr_t exr_sc_reader_op_addr(const exr_reader *r) {
    return (uintptr_t)r->read_operation;
}
static inline void exr_sc_reader_set_context(exr_reader *r,
                                                      exr_context *_Owned _Nullable ctx) {
    r->context = ctx;
}
__unsafe static inline void *_Owned _Nullable exr_sc_plane_data(const exr_buffer *__counted_by(n) planes, size_t c,
                                               size_t n) {
    (void)n; /* bound only under Safe C */
    return planes[c].data;
}
__unsafe static inline void exr_sc_plane_set_data(exr_buffer *__counted_by(n) planes, size_t c,
                                                  size_t n, uint8_t *_Owned _Nullable p) {
    (void)n; /* bound only under Safe C */
    planes[c].data = p;
}
static inline void *_Nullable exr_sc_reader_operation(const exr_reader *r) {
    return r->read_operation;
}
__unsafe static inline uint8_t *__counted_by(n)
exr_sc_flat_plane_mut(exr_part *p, int32_t c, size_t n) {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, p->images, exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);
}
static inline const exr_allocator *exr_sc_reader_alloc(const exr_reader *r) {
    return &r->alloc;
}
static inline int32_t *__counted_by(n)
exr_sc_dp_counts_mut_c(const exr_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, p->deep_sample_counts,
                                         n * sizeof(int32_t)); }
}
__unsafe static inline void exr_sc_part_move(exr_part *dst, exr_part *src) {
    *dst = *src;
    memset(src, 0, sizeof(*src));
}
__unsafe static inline exr_buffer *__counted_by(n)
exr_sc_bufs(uint8_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_buffer *, p, n * sizeof(exr_buffer));
}
__unsafe static inline void *exr_sc_plane_data_ptr(const exr_buffer *__counted_by(n) planes,
                                                   size_t c, size_t n) {
    (void)n; /* bound only under Safe C */
    return planes[c].data;
}

/* Reader internals (legacy exr_reader / exr_int_part fields). */
static inline const exr_context *_Nullable
exr_sc_reader_context_ptr(const exr_reader *r) {
    return r->context;
}
static inline const uint8_t *__counted_by(n)
exr_sc_range_data(const exr_input_range *range, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, range->data, n); }
}
__unsafe static inline exr_attr *__counted_by(n)
exr_sc_attr_items(const exr_attr_list *l, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_attr *, l->items, n * sizeof(exr_attr));
}
static inline int exr_sc_attr_has_items(const exr_attr_list *l) {
    return l->items != NULL;
}
static inline const uint8_t *_Nullable
exr_sc_attr_ptr(const exr_attr *at) {
    return at ? at->data : NULL;
}
__unsafe static inline void exr_sc_attr_items_copy(exr_attr *dst, uint32_t ncap,
                                                   uint32_t n,
                                                   const exr_attr *__counted_by(n) src) {
    (void)ncap; /* bound only under Safe C */
    exr_attr *__bidi_indexable d =
        __unsafe_forge_bidi_indexable(exr_attr *, dst, ncap * sizeof(exr_attr));
    uint32_t k;
    for (k = 0; k < n; ++k) d[k] = src[k];
}
__unsafe static inline void exr_sc_attr_items_free(const exr_allocator *a,
                                                   exr_attr_list *list) {
    exr_free(a, list->items);
}
__unsafe static inline void exr_sc_attr_list_set_items(exr_attr_list *list,
                                                exr_attr *_Owned _Nullable items,
                                                uint32_t capacity) {
    (void)capacity; /* bound only under Safe C */
    __unsafe {
        list->items = items ? __unsafe_forge_bidi_indexable(
            exr_attr *, items, (size_t)capacity * sizeof(exr_attr)) : NULL;
    }
    list->count = list->count;
}
__unsafe static inline void exr_sc_attr_store_slot(exr_attr *slot,
                                                   uint8_t *_Owned _Nullable nm,
                                                   uint8_t *_Owned _Nullable tn,
                                                   uint8_t *_Owned _Nullable dt,
                                                   uint32_t size) {
    slot->name = (char *)nm;
    slot->type_name = (char *)tn;
    slot->data = dt;
    slot->size = size;
}
__unsafe static inline void exr_sc_reader_free_mem(const exr_allocator *a,
                                                   exr_reader *r) {
    exr_free(a, (void *)(uintptr_t)r->mem);
}
__unsafe static inline int exr_sc_reader_grow_parts(exr_reader *r, int32_t ncap) {
    exr_int_part *npb = (exr_int_part *)exr_calloc(&r->alloc, (size_t)ncap,
                                                   sizeof(exr_int_part));
    if (!npb) return 0;
    if (r->parts) {
        exr_int_part *__bidi_indexable dst = __unsafe_forge_bidi_indexable(
            exr_int_part *, npb, (size_t)ncap * sizeof(exr_int_part));
        const exr_int_part *src = exr_sc_reader_parts(r, (size_t)r->num_parts);
        int32_t k;
        for (k = 0; k < r->num_parts; ++k) dst[k] = src[k];
        exr_free(&r->alloc, r->parts);
    }
    r->parts = __unsafe_forge_bidi_indexable(exr_int_part *, npb,
                                             (size_t)ncap * sizeof(exr_int_part));
    r->parts_cap = ncap;
    return 1;
}
__unsafe static inline void exr_sc_reader_free_prefix(exr_reader *r) {
    exr_free(&r->alloc, (void *)(uintptr_t)r->prefix.data);
}
static inline void exr_sc_reader_drop_prefix(exr_reader *r) {
    exr_sc_reader_free_prefix(r);
    exr_sc_buffer_zero(&r->prefix);
    r->mem = NULL;
    r->mem_size = 0;
}
__unsafe static inline void exr_sc_int_part_zero(exr_int_part *p) {
    memset(p, 0, sizeof(*p));
}
__unsafe static inline int exr_sc_part_alloc_offsets(exr_reader *r, exr_int_part *p,
                                                     size_t n) {
    uint64_t *offs = (uint64_t *)exr_calloc(&r->alloc, n, sizeof(uint64_t));
    if (!offs) return 0;
    p->offsets = __unsafe_forge_bidi_indexable(uint64_t *, offs, n * sizeof(uint64_t));
    p->num_chunks = (uint32_t)n;
    return 1;
}
__unsafe static inline void exr_sc_reader_free_parts(const exr_allocator *a,
                                                     exr_reader *r) {
    exr_free(a, r->parts);
}
__unsafe static inline void exr_sc_free_reader(const exr_allocator *a,
                                               exr_reader *r) {
    exr_free(a, r);
}
static inline exr_int_part *_Nullable exr_sc_reader_parts_ptr(const exr_reader *r) {
    return r->parts;
}
__unsafe static inline void exr_sc_reader_set_parts(exr_reader *r, exr_int_part *_Nullable p,
                                                    int32_t cap) {
    r->parts = p ? __unsafe_forge_bidi_indexable(exr_int_part *, p,
                                                 (size_t)cap * sizeof(exr_int_part)) : NULL;
    r->parts_cap = cap;
}
__unsafe static inline void exr_sc_reader_close_source(exr_reader *r) {
    if (r->close_source) r->close_source(r->owned_source);
}
static inline exr_context *_Nullable exr_sc_reader_codec_cache(const exr_reader *r) {
    return r->codec_cache;
}
__unsafe static inline int exr_sc_streq(const char *a, const char *b) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a),
                      __unsafe_forge_null_terminated(const char *, b)) == 0;
}
__unsafe static inline int exr_sc_strcmp(const char *a, const char *b) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a),
                      __unsafe_forge_null_terminated(const char *, b));
}
static inline exr_context *exr_sc_reader_codec_context_ptr(exr_reader *r) {
    return &r->codec_context;
}
__unsafe static inline void exr_sc_zero_block_info(exr_block_info *bi) {
    memset(bi, 0, sizeof(*bi));
}
static inline exr_attr *_Owned _Nullable __counted_by(n)
exr_sc_alloc_attrs(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        return __unsafe_forge_bidi_indexable(
            exr_attr *, exr_calloc(a, n ? n : 1, sizeof(exr_attr)),
            n * sizeof(exr_attr));
    }
}
static inline char *_Nullable exr_sc_attr_type_ptr(const exr_attr *at) {
    return at ? at->type_name : NULL;
}
__unsafe static inline uint8_t *__counted_by(n)
exr_sc_part_plane_mut(const exr_part *p, int32_t c, size_t n) {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(
        void **, p->images, exr_sc_num_channels(&p->header) * sizeof(void *));
    return __unsafe_forge_bidi_indexable(uint8_t *, imgs[c], n);
}
__unsafe static inline void exr_sc_free_attrs(const exr_allocator *a,
                                              exr_attr *_Owned _Nullable p) {
    exr_free(a, p);
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_attr_name(const exr_attr *at) {
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, at->name, EXR_MAX_NAME); }
}

/* Generic writer/legacy spans and conversions (audited trust spot). */
__unsafe static inline void exr_sc_free_void(const exr_allocator *a, const void *_Nullable p) {
    exr_free(a, __unsafe_forge_single(void *, (void *)p));
}
static inline void exr_sc_int_part_free(const exr_allocator *a,
                                                 exr_int_part *p) {
    exr_sc_free_void(a, p->offsets);
    exr_sc_free_void(a, p->level_width);
    exr_sc_free_void(a, p->level_height);
    exr_sc_free_void(a, p->level_x_tiles);
    exr_sc_free_void(a, p->level_y_tiles);
    exr_header_free(a, &p->header);
}
__unsafe static inline const void *_Nullable
exr_sc_part_images_cptr(const exr_part *p) {
    return p->images;
}
__unsafe static inline void *exr_sc_img_at_c(const void *_Nullable base, size_t n, size_t c) {
    (void)n; /* bound only under Safe C */
    void *const *imgs = __unsafe_forge_bidi_indexable(void *const *, base, n * sizeof(void *));
    return imgs[c];
}
__unsafe static inline void exr_sc_img_set(const void *_Nullable base, size_t n, size_t c, void *_Nullable p) {
    (void)n; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(void **, (void *)base, n * sizeof(void *));
    imgs[c] = p;
}
__unsafe static inline const exr_const_buffer *__counted_by(n)
exr_sc_span_cbufs(const exr_const_buffer *p, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_const_buffer *, p, n * sizeof(exr_const_buffer));
}
__unsafe static inline const exr_part *__counted_by(n)
exr_sc_span_parts_c(const exr_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_part *, p, n * sizeof(exr_part));
}
static inline const int32_t *__counted_by(n)
exr_sc_span_i32_c(const int32_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const int32_t *, p, n * sizeof(int32_t)); }
}
static inline exr_part *_Owned _Nullable __counted_by(n)
exr_sc_alloc_parts(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_part *, exr_calloc(a, n ? n : 1, sizeof(exr_part)), n * sizeof(exr_part)); }
}
static inline uint64_t *_Owned _Nullable __counted_by(n)
exr_sc_alloc_u64(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, exr_calloc(a, n ? n : 1, sizeof(uint64_t)), n * sizeof(uint64_t)); }
}
static inline uint8_t *_Owned _Nullable __counted_by(nbytes)
exr_sc_alloc_void_bytes(const exr_allocator *a, size_t nbytes) {
    (void)nbytes; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, exr_calloc(a, nbytes ? nbytes : 1, 1), nbytes); }
}
__unsafe static inline const uint8_t *_Nullable
exr_sc_cbuf_data(const exr_const_buffer *p, size_t n, size_t c, size_t *out_size) {
    (void)n; /* bound only under Safe C */
    const exr_const_buffer *v = __unsafe_forge_bidi_indexable(const exr_const_buffer *, p, n * sizeof(exr_const_buffer));
    *out_size = v[c].size;
    return v[c].data;
}
__unsafe static inline void *exr_sc_cbuf_ptr(const exr_const_buffer *p, size_t n, size_t c) {
    (void)n; /* bound only under Safe C */
    const exr_const_buffer *v = __unsafe_forge_bidi_indexable(const exr_const_buffer *, p, n * sizeof(exr_const_buffer));
    return (void *)v[c].data;
}
__unsafe static inline uint8_t *_Unchecked _Nullable
exr_sc_unown_u8(uint8_t *_Owned _Nullable p) {
    return (uint8_t *_Unchecked)p;
}
__unsafe static inline int32_t *exr_sc_i32_mut(const int32_t *p) {
    return __unsafe_forge_single(int32_t *, (uintptr_t)p);
}
__unsafe static inline void *_Unchecked exr_sc_addr_void(uintptr_t a) {
    return __unsafe_forge_single(void *, a);
}
__unsafe static inline const char *__null_terminated
exr_sc_nt(const char *s) {
    return __unsafe_forge_null_terminated(const char *, s);
}
static inline int32_t *_Nullable exr_sc_part_deep_counts_ptr(const exr_part *p) {
    return p->deep_sample_counts;
}
__unsafe static inline void *exr_sc_part_deep_images_ptr(const exr_part *p) {
    return (void *)p->deep_images;
}
static inline int exr_sc_part_has_deep(const exr_part *p) {
    return p->deep_sample_counts != NULL && p->deep_images != NULL;
}
__unsafe static inline uint8_t *_Unchecked _Nullable
exr_sc_obuf_alloc(const exr_allocator *a, size_t n) {
    return (uint8_t *_Unchecked)exr_calloc(a, n ? n : 1, 1);
}
static inline int exr_sc_header_has_attrs(const exr_header *h) {
    return h->attrs != NULL;
}
static inline uint32_t exr_sc_header_attr_count(const exr_header *h) {
    return h->attrs ? h->attrs->count : 0;
}
__unsafe static inline const exr_attr *__counted_by(n)
exr_sc_header_attr_items(const exr_header *h, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_attr *, h->attrs->items, n * sizeof(exr_attr));
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_attr_name_c(const exr_attr *at) {
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, at->name, EXR_MAX_NAME); }
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_attr_type_c(const exr_attr *at) {
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, at->type_name, EXR_MAX_NAME); }
}
__unsafe static inline const char *__null_terminated
exr_sc_attr_name_nt(const exr_attr *at) {
    return __unsafe_forge_null_terminated(const char *, at->name);
}
static inline uint32_t exr_sc_attr_size_v(const exr_attr *at) {
    return at->size;
}
static inline const uint8_t *_Nullable exr_sc_attr_data_c(const exr_attr *at) {
    return at->data;
}
__unsafe static inline const exr_channel *__counted_by(n)
exr_sc_span_channels_c(const void *_Nullable base, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, base, n * sizeof(exr_channel));
}
__unsafe static inline exr_channel *__counted_by(n)
exr_sc_span_channels_mut(void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_channel *, base, n * sizeof(exr_channel));
}
static inline uint64_t *__counted_by(n)
exr_sc_span_u64_v(void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, base, n * sizeof(uint64_t)); }
}
static inline uint8_t *__counted_by(n)
exr_sc_span_u8_v(void *_Nullable base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, base, n * sizeof(uint8_t)); }
}
static inline int32_t *__counted_by(n)
exr_sc_span_i32_v(void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int32_t *, base, n * sizeof(int32_t)); }
}
static inline int *__counted_by(n)
exr_sc_span_int_v(const void *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(int *, base, n * sizeof(int)); }
}
__unsafe static inline int exr_sc_cbuf_has_data(const exr_const_buffer *b) {
    return b->data != NULL;
}
static inline exr_part *_Nullable exr_sc_image_parts_ptr(const exr_image *img) {
    return img->parts;
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_header_name(const exr_header *h) {
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, h->name, EXR_MAX_NAME); }
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_ch_name(const exr_channel *__counted_by(n) chs, size_t n, size_t c) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, chs[c].name, EXR_MAX_NAME); }
}
__unsafe static inline void exr_sc_wr_deep_blk(exr_part *blk, const exr_header *h,
                                                int width, int height,
                                                void *_Nullable planes_v,
                                                const int32_t *counts,
                                                uint64_t total) {
    memset(blk, 0, sizeof(*blk));
    blk->header = *h;
    blk->width = width;
    blk->height = height;
    blk->is_deep = 1;
    blk->deep_sample_counts = __unsafe_forge_bidi_indexable(
        int32_t *, (int32_t *)(uintptr_t)counts,
        (size_t)width * (size_t)height * sizeof(int32_t));
    blk->deep_images = (void **)planes_v;
    blk->deep_total_samples = total;
}
__unsafe static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_name_at(const void *base, size_t n, size_t idx) {
    (void)n; /* bound only under Safe C */
    const char *tab = __unsafe_forge_bidi_indexable(
        const char *, base, n * EXR_MAX_NAME);
    return __unsafe_forge_bidi_indexable(const char *, tab + idx * EXR_MAX_NAME,
                                         EXR_MAX_NAME);
}
__unsafe static inline void *_Unchecked _Nullable
exr_sc_unown_void(void *_Owned _Nullable p) {
    return (void *_Unchecked)p;
}
__unsafe static inline const char *__null_terminated
exr_sc_attr_type_nt(const exr_attr *at) {
    return __unsafe_forge_null_terminated(const char *, at->type_name);
}
__unsafe static inline int exr_sc_part_alloc_images(exr_part *pt,
                                                    const exr_allocator *a,
                                                    size_t nch) {
    (void)nch; /* bound only under Safe C */
    void **imgs = __unsafe_forge_bidi_indexable(void **, exr_calloc(a, nch ? nch : 1, sizeof(void *)), nch * sizeof(void *));
    pt->images = imgs;
    return imgs != NULL;
}
__unsafe static inline uint8_t *_Owned _Nullable
exr_sc_own_u8(uint8_t *_Unchecked _Nullable p) {
    return __unsafe_forge_single(uint8_t *, p);
}
__unsafe static inline int exr_sc_mip_lw(const exr_mip_pyramid *pyr, int L) {
    (void)L; /* bound only under Safe C */
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lw, pyr->num_levels * sizeof(int));
    return v[L];
}
__unsafe static inline int exr_sc_mip_lh(const exr_mip_pyramid *pyr, int L) {
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lh, pyr->num_levels * sizeof(int));
    return v[L];
}
__unsafe static inline void *exr_sc_mip_img_ptr(const exr_mip_pyramid *pyr, int L) {
    void **v = __unsafe_forge_bidi_indexable(void **, pyr->img, pyr->num_levels * sizeof(void *));
    return v[L];
}
__unsafe static inline int exr_sc_rip_lw(const exr_ripmap_pyramid *pyr, int lx) {
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lw, pyr->num_x_levels * sizeof(int));
    return v[lx];
}
__unsafe static inline int exr_sc_rip_lh(const exr_ripmap_pyramid *pyr, int ly) {
    int *v = __unsafe_forge_bidi_indexable(int *, pyr->lh, pyr->num_y_levels * sizeof(int));
    return v[ly];
}
__unsafe static inline void *exr_sc_rip_img_ptr(const exr_ripmap_pyramid *pyr,
                                                int lx, int ly) {
    void **v = __unsafe_forge_bidi_indexable(void **, pyr->img, pyr->num_x_levels * pyr->num_y_levels * sizeof(void *));
    return v[lx * pyr->num_y_levels + ly];
}
__unsafe static inline int exr_sc_sink_ok(const exr_data_sink *sink) {
    return sink && sink->write && sink->seek;
}
static inline const uint8_t *__counted_by(n)
exr_sc_span_u8_c(const void *_Nullable base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, base, n); }
}

__unsafe static inline int exr_sc_ch_name_eq(const exr_channel *__counted_by(n) chs,
                                             size_t n, size_t c,
                                             const char *name) {
    (void)n; /* bound only under Safe C */
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, chs[c].name),
                      __unsafe_forge_null_terminated(const char *, name)) == 0;
}

__unsafe static inline uint64_t *_Unchecked _Nullable
exr_sc_unown_u64(uint64_t *_Owned _Nullable p) {
    return (uint64_t *_Unchecked)p;
}
__unsafe static inline void exr_sc_free_unchecked(const exr_allocator *a,
                                                  const void *_Unchecked _Nullable p) {
    exr_free(a, (void *)p);
}
__unsafe static inline const exr_channel *_Unchecked __counted_by(n)
exr_sc_span_channels_u(const exr_channel *_Unchecked _Nullable base, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, base, n * sizeof(exr_channel));
}
__unsafe static inline void exr_sc_free_channels(const exr_allocator *a,
                                                 exr_channel *_Owned _Nullable p) {
    exr_free(a, p);
}

__unsafe static inline void exr_sc_cx_init(exr_codec_ctx *cx,
        const exr_allocator *a, exr_context *_Nullable context,
        exr_compression comp, const exr_channel *_Unchecked _Nullable chs_raw,
        int32_t nch, int32_t x, int32_t y, int32_t w, int32_t nl) {
    const exr_channel *chs = __unsafe_forge_bidi_indexable(
        const exr_channel *, chs_raw, (size_t)nch * sizeof(exr_channel));
    cx->alloc = a;
    cx->context = context;
    cx->compression = comp;
    cx->num_channels = nch;
    cx->channels = chs;
    cx->x = x;
    cx->y = y;
    cx->width = w;
    cx->num_lines = nl;
    cx->jxl_mantissa_bits = 0;
    cx->jxl_distance = 0.0f;
    cx->threads = 1;
}
static inline size_t *_Owned _Nullable __unsafe_indexable
exr_sc_alloc_sizes(const exr_allocator *a, size_t bytes) {
    __unsafe { return (size_t *)exr_calloc(a, bytes ? bytes : 1, 1); }
}
static inline uint8_t *_Owned _Nullable __unsafe_indexable
exr_sc_alloc_bytes_idx(const exr_allocator *a, size_t bytes) {
    __unsafe { return (uint8_t *)exr_calloc(a, bytes ? bytes : 1, 1); }
}
static inline float *__counted_by(n)
exr_sc_span_f32_v(float *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, base, n * sizeof(float)); }
}
static inline const float *__counted_by(n)
exr_sc_span_f32_c(const float *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, base, n * sizeof(float)); }
}

/* Pyramid table/slot helpers (instantiated by exr_mip.c for the
 * mip and ripmap pyramid types; legacy lw/lh/img fields). */
#define MIP_PYRAMID_HELPERS(T, pfx)                                              \
    __unsafe static exr_result pfx##_alloc_tables(const exr_allocator *a, T *p,  \
                                                  size_t nlw, size_t nlh,        \
                                                  size_t nimg) {                 \
        p->lw = (int *)exr_calloc(a, nlw, sizeof(int));                          \
        p->lh = (int *)exr_calloc(a, nlh, sizeof(int));                          \
        p->img = (void ***)exr_calloc(a, nimg, sizeof(void **));                 \
        return (p->lw && p->lh && p->img) ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY; \
    }                                                                            \
    __unsafe static int *__counted_by(n) pfx##_lw(const T *p, size_t n) {        \
        (void)n; /* bound only under Safe C */                                   \
        __unsafe { return __unsafe_forge_bidi_indexable(int *, p->lw, n * sizeof(int)); } \
    }                                                                            \
    __unsafe static int *__counted_by(n) pfx##_lh(const T *p, size_t n) {        \
        (void)n; /* bound only under Safe C */                                   \
        __unsafe { return __unsafe_forge_bidi_indexable(int *, p->lh, n * sizeof(int)); } \
    }                                                                            \
    __unsafe static exr_result pfx##_alloc_slot(const exr_allocator *a, T *p,    \
                                                size_t nimg, size_t i, size_t nch) { \
        void *__single slot = exr_calloc(a, nch ? nch : 1, sizeof(void *));      \
        (void)nimg; /* bound only under Safe C */                                \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            imgs[i] = (void **)slot;                                             \
        }                                                                        \
        return slot ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;                     \
    }                                                                            \
    /* The slot's plane pointer for channel c, or NULL (slot or plane unset). */ \
    __unsafe static void *_Nullable pfx##_plane_ptr(const T *p, size_t nimg,     \
                                                    size_t i, size_t nch,        \
                                                    size_t c) {                  \
        void *__single r = NULL;                                                 \
        (void)nimg; (void)nch; /* bounds only under Safe C */                    \
        if (!p->img) return NULL;                                                \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            void **__single raw = imgs[i];                                       \
            if (raw) {                                                           \
                void *__single *slot = __unsafe_forge_bidi_indexable(            \
                    void *__single *, raw, (nch ? nch : 1) * sizeof(void *));    \
                r = slot[c];                                                     \
            }                                                                    \
        }                                                                        \
        return r;                                                                \
    }                                                                            \
    __unsafe static uint8_t *_Nullable __bidi_indexable                          \
    pfx##_plane(const T *p, size_t nimg, size_t i, size_t nch, size_t c,         \
                size_t bytes) {                                                  \
        void *__single r = pfx##_plane_ptr(p, nimg, i, nch, c);                  \
        (void)bytes; /* bound only under Safe C */                               \
        __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, r, r ? bytes : 0); } \
    }                                                                            \
    /* Allocate plane (i, c) into its slot (the pyramid then owns it). */        \
    __unsafe static uint8_t *_Nullable __bidi_indexable                          \
    pfx##_alloc_plane(const exr_allocator *a, T *p, size_t nimg, size_t i,       \
                      size_t nch, size_t c, size_t bytes) {                      \
        void *__single plane = exr_malloc(a, bytes ? bytes : 1);                 \
        (void)nimg; (void)nch; /* bounds only under Safe C */                    \
        __unsafe {                                                               \
            void **__single *imgs = __unsafe_forge_bidi_indexable(               \
                void **__single *, p->img, nimg * sizeof(void **));              \
            void *__single *slot = __unsafe_forge_bidi_indexable(                \
                void *__single *, imgs[i], (nch ? nch : 1) * sizeof(void *));    \
            slot[c] = plane;                                                     \
            return __unsafe_forge_bidi_indexable(uint8_t *, plane, plane ? bytes : 0); \
        }                                                                        \
    }                                                                            \
    /* Free every allocated plane, slot and table, then zero the pyramid. */     \
    __unsafe static void pfx##_release(T *p, size_t nimg, size_t nch) {          \
        const exr_allocator *a = &p->alloc;                                      \
        size_t i, c;                                                             \
        if (p->img) {                                                            \
            for (i = 0; i < nimg; ++i) {                                         \
                void **__single *imgs = __unsafe_forge_bidi_indexable(           \
                    void **__single *, p->img, nimg * sizeof(void **));          \
                void **__single raw = imgs[i];                                   \
                if (!raw) continue;                                              \
                for (c = 0; c < nch; ++c)                                        \
                    exr_free(a, pfx##_plane_ptr(p, nimg, i, nch, c));            \
                exr_free(a, raw);                                                \
            }                                                                    \
            exr_free(a, p->img);                                                 \
        }                                                                        \
        exr_free(a, p->lw);                                                      \
        exr_free(a, p->lh);                                                      \
        *p = (T){0};                                                             \
    }
__unsafe static inline void exr_sc_mip_zero(exr_mip_pyramid *p) {
    memset(p, 0, sizeof(*p));
}
__unsafe static inline void exr_sc_rip_zero(exr_ripmap_pyramid *p) {
    memset(p, 0, sizeof(*p));
}

__unsafe static inline exr_zstd_layout
exr_sc_zstd_layout_from_ctx(const exr_codec_ctx *ctx) {
    exr_zstd_layout l = {0};
    l.channels = ctx->channels;
    l.num_channels = ctx->num_channels;
    l.x = ctx->x;
    l.y = ctx->y;
    l.width = ctx->width;
    l.num_lines = ctx->num_lines;
    return l;
}
static inline const uint16_t *__counted_by(n)
exr_sc_span_u16_c(const uint16_t *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint16_t *, base, n * sizeof(uint16_t)); }
}
static inline uint16_t *__counted_by(n)
exr_sc_span_u16_v(uint16_t *base, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint16_t *, base, n * sizeof(uint16_t)); }
}

__unsafe static inline void exr_sc_rd_ctx_init(exr_codec_ctx *ctx,
                                               const exr_reader *r,
                                               const exr_header *h, int32_t x,
                                               int32_t y, int32_t width,
                                               int32_t num_lines) {
    size_t n = exr_sc_num_channels(h);
    const exr_channel *chs = exr_sc_channels(h, n);
    ctx->alloc = &r->alloc;
    /* Without a caller context, codecs cache in the reader's own. */
    ctx->context = r->context ? r->context : r->codec_cache;
    ctx->compression = h->compression;
    ctx->num_channels = (int32_t)n;
    ctx->channels = chs;
    ctx->x = x;
    ctx->y = y;
    ctx->width = width;
    ctx->num_lines = num_lines;
    ctx->threads = r->codec_threads > 0 ? r->codec_threads : exr_get_num_threads();
}
static inline void exr_sc_image_free(exr_image *img) {
    exr_image_free(img);
}
static inline uint8_t *__counted_by(n)
exr_sc_u8_mut_c(const uint8_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}

__unsafe static inline int exr_sc_ch_name_eq1(const exr_channel *ch,
                                              const char *name) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, ch->name),
                      __unsafe_forge_null_terminated(const char *, name)) == 0;
}
__unsafe static inline const void *exr_sc_ptr_add_c(const void *_Nullable __unsafe_indexable base, size_t off) {
    const uint8_t *b = __unsafe_forge_bidi_indexable(const uint8_t *, base, off + 1);
    return __unsafe_forge_single(const void *, b + off);
}
__unsafe static inline void *exr_sc_ptr_add_mut(const void *_Nullable __unsafe_indexable base, size_t off) {
    uint8_t *b = __unsafe_forge_bidi_indexable(uint8_t *, base, off + 1);
    return __unsafe_forge_single(void *, b + off);
}
__unsafe static inline void exr_sc_free_u8_idx(const exr_allocator *a,
    uint8_t *_Owned _Nullable __unsafe_indexable p) {
    exr_free(a, p);
}
__unsafe static inline void exr_sc_free_sizes_idx(const exr_allocator *a,
    size_t *_Owned _Nullable __unsafe_indexable p) {
    exr_free(a, p);
}

__unsafe static inline void exr_sc_reader_close(exr_reader *_Owned _Nullable r) {
    exr_reader_close(r);
}

/* Core lifetime accessors (legacy header/part/image fields). */
static inline uint32_t exr_sc_attr_list_count_v(const exr_attr_list *l) {
    return l->count;
}
static inline uint32_t exr_sc_attr_list_capacity_v(const exr_attr_list *l) {
    return l->capacity;
}
__unsafe static inline void exr_sc_attr_list_set_count(exr_attr_list *l, uint32_t n) {
    l->items = __unsafe_forge_bidi_indexable(
        exr_attr *, l->items, (size_t)l->capacity * sizeof(exr_attr));
    l->count = n;
}
/* Re-forge items at capacity before growing count, so the counted_by
 * runtime check on the increment sees a span that covers the new count. */
__unsafe static inline void exr_sc_attr_list_inc_count(exr_attr_list *l) {
    l->items = __unsafe_forge_bidi_indexable(
        exr_attr *, l->items, (size_t)l->capacity * sizeof(exr_attr));
    l->count++;
}
static inline void exr_sc_attr_list_set_capacity(exr_attr_list *l, uint32_t n) {
    l->capacity = n;
}
static inline char *exr_sc_attr_name_ptr(const exr_attr *a) {
    return a->name;
}
static inline char *exr_sc_attr_type_ptr_mut(const exr_attr *a) {
    return a->type_name;
}
static inline uint8_t *_Nullable exr_sc_attr_data_ptr_mut(exr_attr *a) {
    return a->data;
}
__unsafe static inline int exr_sc_attr_name_eq(const exr_attr *a, const char *name) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a->name),
                      __unsafe_forge_null_terminated(const char *, name)) == 0;
}
__unsafe static inline void exr_sc_attr_set_type_data(exr_attr *slot,
    uint8_t *_Owned _Nullable type_name, uint8_t *_Owned _Nullable data,
    uint32_t size) {
    slot->type_name = (char *)type_name;
    slot->data = data;
    slot->size = size;
}
__unsafe static inline exr_attr_list *_Owned _Nullable
exr_sc_alloc_attr_list(const exr_allocator *a) {
    return __unsafe_forge_single(exr_attr_list *, exr_calloc(a, 1, sizeof(exr_attr_list)));
}
static inline exr_attr_list *_Nullable exr_sc_header_attrs_ptr(const exr_header *h) {
    return h->attrs;
}
static inline void exr_sc_header_set_attrs(exr_header *h, exr_attr_list *_Owned _Nullable l) {
    h->attrs = l;
}
static inline exr_channel *_Owned _Nullable __counted_by(n)
exr_sc_alloc_channels(const exr_allocator *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(exr_channel *, exr_calloc(a, n ? n : 1, sizeof(exr_channel)), n * sizeof(exr_channel)); }
}
static inline exr_channel *_Nullable exr_sc_header_channels_ptr(const exr_header *h) {
    return h->channels;
}
__unsafe static inline void exr_sc_header_move_channels(exr_header *h, exr_channel *_Owned _Nullable c, int32_t nch) {
    h->channels = c ? __unsafe_forge_bidi_indexable(
        exr_channel *, c, (size_t)nch * sizeof(exr_channel)) : NULL;
    h->num_channels = nch;
}
__unsafe static inline void exr_sc_int_part_set_num_chunks(exr_int_part *p, uint32_t n) {
    p->offsets = __unsafe_forge_bidi_indexable(uint64_t *, p->offsets, (size_t)n * sizeof(uint64_t));
    p->num_chunks = n;
}
__unsafe static inline void exr_sc_header_set_channels(exr_header *h, exr_channel *_Owned _Nullable c) {
    __unsafe {
        h->channels = c ? __unsafe_forge_bidi_indexable(
            exr_channel *, c, (size_t)h->num_channels * sizeof(exr_channel)) : NULL;
    }
    h->num_channels = h->num_channels;
}
static inline void exr_sc_header_shallow_copy(exr_header *dst, const exr_header *src) {
    *dst = *src;
}
static inline void exr_sc_header_set_data_window(exr_header *h, const exr_box2i *w) {
    h->data_window = *w;
}
__unsafe static inline void exr_sc_attr_to_view(const exr_attr *a, exr_attribute *out) {
    out->name = a->name;
    out->type_name = a->type_name;
    out->size = a->size;
    out->data = __unsafe_forge_bidi_indexable(const void *, a->data, a->size);
}
static inline uint32_t exr_sc_attribute_size(const exr_attribute *a) {
    return a->size;
}
static inline const uint8_t *__counted_by(n)
exr_sc_attribute_bytes(const exr_attribute *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, a->data, n); }
}
__unsafe static inline int exr_sc_attribute_type_eq(const exr_attribute *a, const char *type) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a->type_name), type) == 0;
}
static inline const uint8_t *_Nullable exr_sc_preview_pixels(const exr_preview_image *p) {
    return p->pixels;
}
__unsafe static inline void exr_sc_preview_set_pixels(exr_preview_image *out, const uint8_t *px) {
    out->pixels = px;
}
static inline void *_Nullable exr_sc_part_images_block_ptr(exr_part *p) {
    return p->images_block;
}
__unsafe static inline void exr_sc_part_set_images_block(exr_part *p, uint8_t *_Owned _Nullable b) {
    p->images_block = b;
}
__unsafe static inline void exr_sc_part_set_images(exr_part *p, void *imgs) {
    p->images = (void **)imgs;
}
static inline int32_t exr_sc_image_num_parts(const exr_image *img) {
    return img->num_parts;
}
static inline const exr_allocator *exr_sc_image_alloc(const exr_image *img) {
    return &img->alloc;
}
__unsafe static inline void exr_sc_image_zero(exr_image *img) {
    memset(img, 0, sizeof(*img));
}
__unsafe static inline exr_part *__counted_by(n)
exr_sc_image_parts_span(exr_image *img, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(exr_part *, img->parts, n * sizeof(exr_part));
}
__unsafe static inline void exr_sc_image_set_parts(exr_image *img, exr_part *_Owned _Nullable parts,
                                            size_t nalloc, int32_t num_parts) {
    (void)nalloc; /* bound only under Safe C */
    __unsafe {
        img->parts = parts ? __unsafe_forge_bidi_indexable(
            exr_part *, parts, nalloc * sizeof(exr_part)) : NULL;
    }
    img->num_parts = num_parts;
}
__unsafe static inline int exr_sc_streq_void(const void *a, const char *b) {
    return exr_strcmp(__unsafe_forge_null_terminated(const char *, a), b) == 0;
}
__unsafe static inline size_t exr_sc_strlen_void(const void *s) {
    return exr_strlen(__unsafe_forge_null_terminated(const char *, s));
}
__unsafe static inline uint8_t *_Owned _Nullable
exr_sc_dup_str(const exr_allocator *a, const char *__null_terminated s) {
    return (uint8_t *)exr_strdup(a, s);
}

__unsafe static inline void exr_sc_free_attr_list(const exr_allocator *a,
                                                  exr_attr_list *list) {
    exr_free(a, list);
}
__unsafe static inline void exr_sc_free_channels_ptr(const exr_allocator *a,
                                                     exr_channel *_Nullable p) {
    exr_free(a, p);
}
__unsafe static inline uint8_t *__counted_by(n * sizeof(exr_channel))
exr_sc_chan_bytes(exr_channel *__counted_by(n) chans, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(uint8_t *, chans, n * sizeof(exr_channel));
}
__unsafe static inline void exr_sc_free_i32s(const exr_allocator *a,
                                             int32_t *_Nullable p) {
    exr_free(a, __unsafe_forge_single(void *, p));
}
__unsafe static inline void exr_sc_free_parts_array(const exr_allocator *a,
                                                    exr_part *_Nullable p) {
    exr_free(a, p);
}

__unsafe static inline const uint8_t *__counted_by(n * sizeof(exr_channel))
exr_sc_chan_bytes_c(const exr_channel *__counted_by(n) chans, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const uint8_t *, chans, n * sizeof(exr_channel));
}
__unsafe static inline void exr_sc_free_attr_list_owned(const exr_allocator *a,
                                                        exr_attr_list *_Owned _Nullable list) {
    exr_free(a, list);
}
static inline const char *__counted_by(n)
exr_sc_span_str_c(const char *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const char *, p, n); }
}
static inline void exr_sc_free_attr_list_full(const exr_allocator *a,
                                              exr_attr_list *_Owned _Nullable list) {
    exr_attr_list_free(a, _Take(list));
}
__unsafe static inline exr_attr_list *_Owned _Nullable
exr_sc_header_take_attrs(exr_header *h) {
    exr_attr_list *l = h->attrs;
    h->attrs = NULL;
    return (exr_attr_list *_Owned)l;
}
__unsafe static inline void exr_sc_attr_list_abort(const exr_allocator *a,
                                                   exr_attr_list *_Owned _Nullable dst,
                                                   uint32_t n) {
    uint32_t k;
    exr_attr *items = dst ? __unsafe_forge_bidi_indexable(exr_attr *, dst->items, n * sizeof(exr_attr)) : NULL;
    if (!dst) return;
    for (k = 0; k < n; ++k) {
        exr_free(a, items[k].name);
        exr_free(a, items[k].type_name);
        exr_free(a, items[k].data);
    }
    exr_free(a, dst->items);
    exr_free(a, dst);
}
__unsafe static inline void exr_sc_free_context(const exr_allocator *a,
                                                exr_context *_Owned _Nullable ctx) {
    exr_free(a, ctx);
}
static inline const exr_allocator *exr_sc_context_alloc(exr_context *ctx) {
    return &ctx->alloc;
}
__unsafe static inline exr_reader *_Owned _Nullable
exr_sc_own_reader(exr_reader *r) {
    return __unsafe_forge_single(exr_reader *, r);
}
__unsafe static inline const exr_channel *__counted_by(n)
exr_sc_header_channels_span(const exr_header *h, size_t n) {
    (void)n; /* bound only under Safe C */
    return __unsafe_forge_bidi_indexable(const exr_channel *, h->channels, n * sizeof(exr_channel));
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
