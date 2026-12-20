/*
 * TinyEXR - audited Safe C views of the legacy part/header structs.
 *
 * exr_header, exr_part and the half converters are declared in the
 * not-yet-ported legacy headers, whose pointer fields carry no bounds. These
 * declarations attach the documented element counts (header.num_channels
 * channels; images[c] planes of the caller-computed byte size) in one place,
 * so checked translation units index them with bounds. The audited pointer
 * operations live in the plain-C trust module (exr_trust_api.c); checked
 * code sees these contracts. None keeps a pointer. Include after
 * exr_safec_helpers.h.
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

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

/* A borrowed byte span returned by the audited accessors below. */
typedef struct _View {
    const uint8_t *_Nullable __counted_by_or_null(size) data;
    size_t size;
} exr_sc_byte_view;

/* Plain-C trust module definitions (exr_trust_api.c). */
const exr_channel *__counted_by(n)
exr_sc_channels(const exr_header *h, size_t n);
exr_channel *__counted_by(n)
exr_sc_channels_mut(exr_header *h, size_t n);
void *_Nullable exr_sc_part_image(const exr_part *p, int32_t c);
const uint8_t *_Nullable __counted_by_or_null(bytes)
exr_sc_part_plane(const exr_part *p, int32_t c, size_t bytes);
void exr_sc_part_set_image(exr_part *p, int32_t c,
                                                  void *_Nullable plane);
void exr_sc_part_zero(exr_part *p);
exr_result exr_sc_spec_image_alloc(const exr_allocator *a,
                                                          exr_image *img, int32_t nch);
exr_sc_byte_view exr_sc_attr_data(const exr_header *h, const char *_Noescape name,
                                  const char *type);
float *_Nullable __counted_by(n)
exr_sc_spec_alloc_plane(exr_part *part, const exr_allocator *a, int32_t c, size_t n);
uint8_t *_Nullable __counted_by(bytes)
exr_sc_spec_alloc_plane_u8(exr_part *part, const exr_allocator *a, int32_t c,
                           size_t bytes);
void exr_sc_reader_set_mem(exr_reader *r, const uint8_t *_Nullable mem,
                                                  size_t size);
exr_int_part *__counted_by(n)
exr_sc_reader_parts(const exr_reader *r, size_t n);
void exr_sc_reader_set_pending(exr_reader *r,
                                                      exr_input_buffer *b,
                                                      uint64_t offset, size_t len);
exr_result exr_sc_reader_read(exr_reader *r, uint64_t offset,
                                                     size_t len, uint8_t *buf);
void exr_sc_buffer_store(exr_input_buffer *b,
                                                uint8_t *_Nullable __counted_by(size) data,
                                                size_t size);
void exr_sc_free_u8(const exr_allocator *a, uint8_t *_Nullable p);
const uint8_t *__counted_by(n)
exr_sc_dp_cplane(const exr_part *p, int c, size_t n);
uint8_t *__counted_by(n)
exr_sc_dp_plane(exr_part *p, int c, size_t n);
int exr_sc_dp_alloc_plane(exr_part *out,
                                                const exr_allocator *a, int c,
                                                size_t bytes, int zero);
void exr_sc_layout_set_channels(exr_zstd_layout *l,
                                                       int32_t nch,
                                                       const exr_channel *__counted_by(nch) chs);
void exr_sc_layout_set_counts(exr_zstd_layout *l,
                                                     const int32_t *counts);
void exr_sc_layout_set_cum(exr_zstd_layout *l,
                                                  const uint8_t *cum);
void *exr_sc_dp_images_ptr(exr_part *p);
int exr_sc_dp_alloc_arrays(exr_part *out,
                                                  const exr_allocator *a,
                                                  size_t npix, int nch);
void exr_sc_dp_level_free(const exr_allocator *a,
                                                 exr_part *level);
exr_buffer *__counted_by(n)
exr_sc_dp_bufs(exr_buffer *p, size_t n);
void *_Owned _Nullable exr_sc_plane_data(const exr_buffer *__counted_by(n) planes, size_t c,
                                               size_t n);
void exr_sc_plane_set_data(exr_buffer *__counted_by(n) planes, size_t c,
                                                  size_t n, uint8_t *_Owned _Nullable p);
uint8_t *__counted_by(n)
exr_sc_flat_plane_mut(exr_part *p, int32_t c, size_t n);
void exr_sc_part_move(exr_part *dst, exr_part *src);
exr_buffer *__counted_by(n)
exr_sc_bufs(uint8_t *p, size_t n);
exr_attr *__counted_by(n)
exr_sc_attr_items(const exr_attr_list *l, size_t n);
void exr_sc_attr_items_free(const exr_allocator *a,
                                                   exr_attr_list *list);
void exr_sc_attr_store_slot(exr_attr *slot,
                                                   uint8_t *_Owned _Nullable nm,
                                                   uint8_t *_Owned _Nullable tn,
                                                   uint8_t *_Owned _Nullable dt,
                                                   uint32_t size);
void exr_sc_reader_free_mem(const exr_allocator *a,
                                                   exr_reader *r);
int exr_sc_reader_grow_parts(exr_reader *r, int32_t ncap);
void exr_sc_int_part_zero(exr_int_part *p);
int exr_sc_part_alloc_offsets(const exr_allocator *a, exr_int_part *p,
                                                     size_t n);
void exr_sc_reader_free_parts(const exr_allocator *a,
                                                     exr_reader *r);
void exr_sc_free_reader(const exr_allocator *a,
                                               exr_reader *r);
void exr_sc_reader_close_source(exr_reader *r);
uint8_t *__counted_by(n)
exr_sc_part_plane_mut(const exr_part *p, int32_t c, size_t n);
void exr_sc_free_attrs(const exr_allocator *a,
                                              exr_attr *_Owned _Nullable p);
void exr_sc_free_void(const exr_allocator *a, const void *_Nullable p);
void exr_sc_free_nt(const exr_allocator *a, const char *s);
const void *_Nullable
exr_sc_part_images_cptr(const exr_part *p);
void *exr_sc_img_at_c(const void *_Nullable base, size_t n, size_t c);
void exr_sc_img_set(const void *_Nullable base, size_t n, size_t c, void *_Nullable p);
const exr_const_buffer *__counted_by(n)
exr_sc_span_cbufs(const exr_const_buffer *p, size_t n);
const exr_part *__counted_by(n)
exr_sc_span_parts_c(const exr_part *p, size_t n);
const uint8_t *_Nullable
exr_sc_cbuf_data(const exr_const_buffer *p, size_t n, size_t c, size_t *out_size);
void *exr_sc_cbuf_ptr(const exr_const_buffer *p, size_t n, size_t c);
uint8_t *_Unchecked _Nullable
exr_sc_unown_u8(uint8_t *_Owned _Nullable p);
int32_t *exr_sc_i32_mut(const int32_t *p);
void *_Unchecked exr_sc_addr_void(uintptr_t a);
const char *__null_terminated
exr_sc_nt(const char *s);
void *exr_sc_part_deep_images_ptr(const exr_part *p);
uint8_t *_Unchecked _Nullable
exr_sc_obuf_alloc(const exr_allocator *a, size_t n);
const exr_attr *__counted_by(n)
exr_sc_header_attr_items(const exr_header *h, size_t n);
const exr_channel *__counted_by(n)
exr_sc_span_channels_c(const void *_Nullable base, size_t n);
exr_channel *__counted_by(n)
exr_sc_span_channels_mut(void *base, size_t n);
void exr_sc_wr_deep_blk(exr_part *blk, const exr_header *h,
                                                int width, int height,
                                                void *_Nullable planes_v,
                                                const int32_t *counts,
                                                uint64_t total);
const char *__counted_by(EXR_MAX_NAME)
exr_sc_name_at(const void *base, size_t n, size_t idx);
void *_Unchecked _Nullable
exr_sc_unown_void(void *_Owned _Nullable p);
int exr_sc_part_alloc_images(exr_part *pt,
                                                    const exr_allocator *a,
                                                    size_t nch);
uint8_t *_Owned _Nullable
exr_sc_own_u8(uint8_t *_Unchecked _Nullable p);
int exr_sc_mip_lw(const exr_mip_pyramid *pyr, int L);
int exr_sc_mip_lh(const exr_mip_pyramid *pyr, int L);
void *exr_sc_mip_img_ptr(const exr_mip_pyramid *pyr, int L);
int exr_sc_rip_lw(const exr_ripmap_pyramid *pyr, int lx);
int exr_sc_rip_lh(const exr_ripmap_pyramid *pyr, int ly);
void *exr_sc_rip_img_ptr(const exr_ripmap_pyramid *pyr,
                                                int lx, int ly);
int exr_sc_sink_ok(const exr_data_sink *sink);
uint64_t *_Unchecked _Nullable
exr_sc_unown_u64(uint64_t *_Owned _Nullable p);
void exr_sc_free_unchecked(const exr_allocator *a,
                                                  const void *_Unchecked _Nullable p);
const exr_channel *_Unchecked __counted_by(n)
exr_sc_span_channels_u(const exr_channel *_Unchecked _Nullable base, size_t n);
void exr_sc_free_channels(const exr_allocator *a,
                                                 exr_channel *_Owned _Nullable p);
void exr_sc_cx_init(exr_codec_ctx *cx,
        const exr_allocator *a, exr_context *_Nullable context,
        exr_compression comp, const exr_channel *_Unchecked _Nullable chs_raw,
        int32_t nch, int32_t x, int32_t y, int32_t w, int32_t nl);
exr_zstd_layout
exr_sc_zstd_layout_from_ctx(const exr_codec_ctx *ctx);
void exr_sc_rd_ctx_init(exr_codec_ctx *ctx,
                                               const exr_reader *r,
                                               const exr_header *h, int32_t x,
                                               int32_t y, int32_t width,
                                               int32_t num_lines);
const void *exr_sc_ptr_add_c(const void *_Nullable __unsafe_indexable base, size_t off);
void *exr_sc_ptr_add_mut(const void *_Nullable __unsafe_indexable base, size_t off);
void exr_sc_free_u8_idx(const exr_allocator *a,
    uint8_t *_Owned _Nullable __unsafe_indexable p);
void exr_sc_free_sizes_idx(const exr_allocator *a,
    size_t *_Owned _Nullable __unsafe_indexable p);
void exr_sc_reader_close(exr_reader *_Owned _Nullable r);
void exr_sc_attr_set_type_data(exr_attr *slot,
    uint8_t *_Owned _Nullable type_name, uint8_t *_Owned _Nullable data,
    uint32_t size);
exr_attr_list *_Owned _Nullable
exr_sc_alloc_attr_list(const exr_allocator *a);
void exr_sc_int_part_set_num_chunks(exr_int_part *p, uint32_t n);
void exr_sc_attr_to_view(const exr_attr *a, exr_attribute *out);
void exr_sc_preview_set_pixels(exr_preview_image *out, const uint8_t *px);
void exr_sc_part_set_images_block(exr_part *p, uint8_t *_Owned _Nullable b);
void exr_sc_part_set_images(exr_part *p, void *imgs);
exr_part *__counted_by(n)
exr_sc_image_parts_span(exr_image *img, size_t n);
void exr_sc_image_set_parts(exr_image *img, exr_part *_Owned _Nullable parts,
                                            size_t nalloc, int32_t num_parts);
uint8_t *_Owned _Nullable
exr_sc_dup_str(const exr_allocator *a, const char *__null_terminated s);
void exr_sc_free_attr_list(const exr_allocator *a,
                                                  exr_attr_list *list);
void exr_sc_free_channels_ptr(const exr_allocator *a,
                                                     exr_channel *_Nullable p);
uint8_t *__counted_by(n * sizeof(exr_channel))
exr_sc_chan_bytes(exr_channel *__counted_by(n) chans, size_t n);
void exr_sc_free_i32s(const exr_allocator *a,
                                             int32_t *_Nullable p);
void exr_sc_free_parts_array(const exr_allocator *a,
                                                    exr_part *_Nullable p);
const uint8_t *__counted_by(n * sizeof(exr_channel))
exr_sc_chan_bytes_c(const exr_channel *__counted_by(n) chans, size_t n);
void exr_sc_free_attr_list_owned(const exr_allocator *a,
                                                        exr_attr_list *_Owned _Nullable list);
void exr_sc_free_context(const exr_allocator *a,
                                                exr_context *_Owned _Nullable ctx);
exr_reader *_Owned _Nullable
exr_sc_own_reader(exr_reader *r);
exr_reader *_Owned _Nullable
exr_sc_own_reader_memory(const void *data, size_t size,
                         const exr_allocator *alloc, exr_result *status);
const exr_channel *__counted_by(n)
exr_sc_header_channels_span(const exr_header *h, size_t n);

static inline size_t exr_sc_num_channels(const exr_header *h) {
    return h->num_channels > 0 ? (size_t)h->num_channels : 0;
}

/* hdr->channels holds num_channels entries. */

/* Pyramid table/slot helpers (defined in exr_trust_api.c). */
#define MIP_PYRAMID_DECLS(T, pfx)                                              \
    exr_result pfx##_alloc_tables(const exr_allocator *a, T *p, size_t nlw,    \
                                  size_t nlh, size_t nimg);                    \
    int *__counted_by(n) pfx##_lw(const T *p, size_t n);                       \
    int *__counted_by(n) pfx##_lh(const T *p, size_t n);                       \
    exr_result pfx##_alloc_slot(const exr_allocator *a, T *p, size_t nimg,     \
                                size_t i, size_t nch);                         \
    void *_Nullable pfx##_plane_ptr(const T *p, size_t nimg, size_t i,         \
                                    size_t nch, size_t c);                     \
    uint8_t *_Nullable __counted_by_or_null(bytes) pfx##_plane(const T *p,    \
        size_t nimg, size_t i, size_t nch, size_t c, size_t bytes);            \
    uint8_t *_Nullable __counted_by_or_null(bytes) pfx##_alloc_plane(          \
        const exr_allocator *a, T *p, size_t nimg, size_t i, size_t nch,       \
        size_t c, size_t bytes);                                               \
    void pfx##_release(T *p, size_t nimg, size_t nch);
MIP_PYRAMID_DECLS(exr_mip_pyramid, mip)
MIP_PYRAMID_DECLS(exr_ripmap_pyramid, rip)
#undef MIP_PYRAMID_DECLS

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

/* images[c] holds `bytes` bytes of channel c, or is NULL. */

/* Store an owned attribute list into the part header (the part then owns it). */
static inline void exr_sc_part_set_attrs(exr_int_part *p, exr_attr_list *_Owned _Nullable list) {
    p->header.attrs = list;
}

/* Store an owned plane into images[c] (the part then owns it). */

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
static inline const float *__counted_by(n)
exr_sc_lut_data(const exr_lut3d *lut, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, lut->data, n * sizeof(float)); }
}
static inline int exr_sc_lut_has_data(const exr_lut3d *lut) {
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

/* Owned float array of n elements; the allocator promises suitable alignment. */
static inline float *_Owned _Nullable __counted_by(n)
exr_sc_alloc_f32(const exr_allocator *a, size_t n) {
    size_t bytes;
    if (exr_mul_ovf(n, sizeof(float), &bytes)) return NULL;
    __unsafe { return __unsafe_forge_bidi_indexable(float *, exr_malloc(a, bytes ? bytes : 1), bytes ? bytes : 0); }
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
static inline void exr_sc_spec_clear(exr_spectral_image *img) {
    int s;
    img->width = 0;
    img->height = 0;
    img->type = (exr_spectrum_type)0;
    img->num_wavelengths = 0;
    (void)_Take(img->wavelengths);
    for (s = 0; s < 4; ++s) img->stokes[s] = NULL;
    memset(img->units, 0, sizeof(img->units));
    memset(img->handedness, 0, sizeof(img->handedness));
    img->alloc.user = NULL;
    img->alloc.alloc = NULL;
    img->alloc.free = NULL;
}
static inline float *__counted_by(n)
exr_sc_spec_stokes(const exr_spectral_image *img, int32_t s, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe {
        float *p = img->stokes[s];
        return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0);
    }
}
static inline float *__counted_by(n)
exr_sc_spec_wavelengths(const exr_spectral_image *img, size_t n) {
    (void)n; /* bound only under Safe C */
    float *p = img->wavelengths;
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0); }
}
static float *_Owned _Nullable __counted_by(n)
exr_sc_calloc_f32(const exr_allocator *a, size_t n);
static inline void exr_sc_spec_set_stokes(exr_spectral_image *img, int32_t s,
                                                  float *_Owned _Nullable p) {
    img->stokes[s] = p;
}

static inline int exr_sc_spec_alloc_stokes(exr_spectral_image *img,
                                                    const exr_allocator *a,
                                                    int32_t s, size_t bytes) {
    float *_Owned _Nullable p = exr_sc_calloc_f32(a, bytes / sizeof(float));
    if (!p) return 0;
    exr_sc_spec_set_stokes(img, s, p);
    return 1;
}
static inline void exr_sc_spec_release(exr_spectral_image *img) {
    int s;
    exr_safec_free(&img->alloc, _Take(img->wavelengths));
    for (s = 0; s < 4; ++s) exr_safec_free(&img->alloc, _Take(img->stokes[s]));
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

/* Reader input-state accessors (the reader's buffers are legacy fields). */
static inline const uint8_t *_Nullable exr_sc_reader_mem(const exr_reader *r) {
    return r->mem;
}

static inline uint64_t *__counted_by(n)
exr_sc_part_offsets(const exr_int_part *part, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint64_t *, part->offsets,
                                         n * sizeof(uint64_t)); }
}
static inline uint8_t *__counted_by(n)
exr_sc_buffer_data(exr_input_buffer *b, size_t n) {
    return exr_sc_raw_bytes(b->data, n);
}
static inline uint8_t *_Owned _Nullable
exr_sc_buffer_take_data(exr_input_buffer *b) {
    return _Take(b->data);
}
static inline void exr_sc_buffer_set_data(exr_input_buffer *b,
                                                   uint8_t *_Owned _Nullable __counted_by(cap) p,
                                                   size_t cap) {
    uint8_t *_Owned _Nullable q = _Take(p);
    (void)_Take(b->data);
    _Set(b->data, b->capacity, q, cap);
}
static inline void exr_sc_buffer_zero(exr_input_buffer *b) {
    b->size = 0;
    b->target = 0;
    b->offset = 0;
    b->stamp = 0;
    (void)_Take(b->data);
    _Set(b->data, b->capacity, NULL, 0);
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
int exr_sc_reader_pending_is_prefix(const exr_reader *r);
int exr_sc_reader_range_is_pending(const exr_reader *r, int i);
exr_result exr_sc_reader_input_reserve(exr_reader *r, int idx, size_t n);
exr_result exr_sc_reader_input_fill(exr_reader *r, int idx, size_t n);
void exr_sc_reader_prefix_to_mem(exr_reader *r);

static inline void exr_sc_reader_clear_pending(exr_reader *r) {
    r->have_pending = 0;
    r->pending_buffer = NULL;
}
static inline exr_context *_Nullable exr_sc_reader_context(const exr_reader *r) {
    return r->context;
}

static inline uint8_t *_Nullable exr_sc_buffer_ptr(const exr_input_buffer *b) {
    return b->data;
}

static inline const exr_channel *_Nullable __counted_by_or_null(n)
exr_sc_layout_channels(const exr_zstd_layout *l, size_t n) {
    (void)n; /* bound only under Safe C */
    return l->channels;
}
static inline int exr_sc_layout_has_counts(const exr_zstd_layout *l) {
    return l->counts != NULL;
}
static inline int exr_sc_layout_has_cum(const exr_zstd_layout *l) {
    return l->cum != NULL;
}
static inline int32_t exr_sc_layout_count_at(const exr_zstd_layout *l,
                                                     size_t idx) {
    __unsafe { return l->counts[idx]; }
}
static inline const uint8_t *__counted_by(4)
exr_sc_layout_cum_entry(const exr_zstd_layout *l, size_t byte_off) {
    (void)byte_off; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, l->cum + byte_off, 4); }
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

static inline const uint64_t *__counted_by(n)
exr_sc_dp_offsets(const exr_int_part *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint64_t *, p->offsets,
                                         n * sizeof(uint64_t)); }
}

static inline uint8_t *__counted_by(n)
exr_sc_buffer_bytes(const exr_buffer *b, size_t n) {
    return exr_sc_raw_bytes(b->data, n);
}

static inline void *_Nullable exr_sc_buffer_data_ptr(const exr_buffer *b) {
    return b->data;
}

static inline uintptr_t exr_sc_reader_op_addr(const exr_reader *r) {
    return (uintptr_t)r->read_operation;
}
static inline void exr_sc_reader_set_context(exr_reader *r,
                                                      exr_context *_Owned _Nullable ctx) {
    r->context = ctx;
}

static inline void *_Nullable exr_sc_reader_operation(const exr_reader *r) {
    return r->read_operation;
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
uint8_t *__counted_by(n)
exr_sc_dp_plane_c(const exr_part *p, int c, size_t n);

static inline void *_Nullable exr_sc_plane_data_ptr(const exr_buffer *__counted_by(n) planes,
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

static inline int exr_sc_attr_has_items(const exr_attr_list *l) {
    return l->items != NULL;
}
static inline const uint8_t *_Nullable
exr_sc_attr_ptr(const exr_attr *at) {
    return at ? at->data : NULL;
}
static inline void exr_sc_attr_items_copy(exr_attr *__counted_by(ncap) dst, uint32_t ncap,
                                                   uint32_t n,
                                                   const exr_attr *__counted_by(n) src) {
    (void)ncap; /* bound only under Safe C */
    uint32_t k;
    for (k = 0; k < n; ++k) dst[k] = src[k];
}

static inline void exr_sc_attr_list_set_items(exr_attr_list *list,
                                                exr_attr *_Owned _Nullable __counted_by_or_null(capacity) items,
                                                uint32_t capacity) {
    _Set(list->items, list->capacity, items, capacity);
}

static inline void exr_sc_reader_free_prefix(exr_reader *r) {
    exr_safec_free(&r->alloc, _Take(r->prefix.data));
}
static inline void exr_sc_reader_drop_prefix(exr_reader *r) {
    exr_sc_reader_free_prefix(r);
    exr_sc_buffer_zero(&r->prefix);
    r->mem = NULL;
    r->mem_size = 0;
}

static inline exr_int_part *_Nullable exr_sc_reader_parts_ptr(const exr_reader *r) {
    return r->parts;
}
static inline void exr_sc_reader_set_parts(exr_reader *r, exr_int_part *_Owned _Nullable __counted_by_or_null(cap) p,
                                                    int32_t cap) {
    _Set(r->parts, r->parts_cap, p, cap);
}

static inline exr_context *_Nullable exr_sc_reader_codec_cache(const exr_reader *r) {
    return r->codec_cache;
}
static inline int exr_sc_streq(const char *__null_terminated a, const char *__null_terminated b) {
    return exr_strcmp(a, b) == 0;
}
static inline int exr_sc_strcmp(const char *__null_terminated a, const char *__null_terminated b) {
    return exr_strcmp(a, b);
}
static inline exr_context *exr_sc_reader_codec_context_ptr(exr_reader *r) {
    return &r->codec_context;
}
static inline void exr_sc_zero_block_info(exr_block_info *bi) {
    bi->part = 0;
    bi->is_tiled = 0;
    bi->is_deep = 0;
    bi->y0 = 0;
    bi->tile_x = 0;
    bi->tile_y = 0;
    bi->level_x = 0;
    bi->level_y = 0;
    bi->x0 = 0;
    bi->width = 0;
    bi->height = 0;
    bi->uncompressed_size = 0;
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
static inline char *_Nullable __null_terminated
exr_sc_attr_type_ptr(const exr_attr *at) {
    return at ? at->type_name : NULL;
}

static inline const char *__null_terminated
exr_sc_attr_name(const exr_attr *at) {
    return at->name;
}

/* Generic writer/legacy spans and conversions (audited trust spot). */

/* Free a NUL-terminated string field (the terminator scan would trap on an
 * empty string). */

static inline void exr_sc_int_part_free(const exr_allocator *a,
                                                 exr_int_part *p) {
    exr_sc_free_void(a, p->offsets);
    exr_sc_free_void(a, p->level_width);
    exr_sc_free_void(a, p->level_height);
    exr_sc_free_void(a, p->level_x_tiles);
    exr_sc_free_void(a, p->level_y_tiles);
    exr_header_free(a, &p->header);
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

static inline int32_t *_Nullable exr_sc_part_deep_counts_ptr(const exr_part *p) {
    return p->deep_sample_counts;
}

static inline int exr_sc_part_has_deep(const exr_part *p) {
    return p->deep_sample_counts != NULL && p->deep_images != NULL;
}

static inline int exr_sc_header_has_attrs(const exr_header *h) {
    return h->attrs != NULL;
}
static inline uint32_t exr_sc_header_attr_count(const exr_header *h) {
    return h->attrs ? h->attrs->count : 0;
}

static inline const char *__null_terminated
exr_sc_attr_name_c(const exr_attr *at) {
    return at->name;
}
static inline const char *__null_terminated
exr_sc_attr_type_c(const exr_attr *at) {
    return at->type_name;
}
static inline const char *__null_terminated
exr_sc_attr_name_nt(const exr_attr *at) {
    return at->name;
}
static inline uint32_t exr_sc_attr_size_v(const exr_attr *at) {
    return at->size;
}
static inline const uint8_t *_Nullable exr_sc_attr_data_c(const exr_attr *at) {
    return at->data;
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
static inline int exr_sc_cbuf_has_data(const exr_const_buffer *b) {
    return b->data != NULL;
}
static inline exr_part *_Nullable exr_sc_image_parts_ptr(const exr_image *img) {
    return img->parts;
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_header_name(const exr_header *h) {
    return h->name;
}
static inline const char *__counted_by(EXR_MAX_NAME)
exr_sc_ch_name(const exr_channel *__counted_by(n) chs, size_t n, size_t c) {
    (void)n; /* bound only under Safe C */
    return chs[c].name;
}

static inline const char *__null_terminated
exr_sc_attr_type_nt(const exr_attr *at) {
    return at->type_name;
}

static inline const uint8_t *__counted_by(n)
exr_sc_span_u8_c(const void *_Nullable base, size_t n) {
    return exr_sc_raw_cbytes(base, n);
}

static inline int exr_sc_ch_name_eq(const exr_channel *__counted_by(n) chs,
                                             size_t n, size_t c,
                                             const char *__null_terminated name) {
    (void)n; /* bound only under Safe C */
    return exr_streq_counted(chs[c].name, exr_strlen(name), name);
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

/* Pyramid table/slot helpers (defined in exr_trust_api.c). */
static inline void exr_sc_mip_zero(exr_mip_pyramid *p) {
    p->num_levels = 0;
    p->lw = NULL;
    p->lh = NULL;
    p->img = NULL;
    p->num_channels = 0;
    p->alloc.user = NULL;
    p->alloc.alloc = NULL;
    p->alloc.free = NULL;
}
static inline void exr_sc_rip_zero(exr_ripmap_pyramid *p) {
    p->num_x_levels = 0;
    p->num_y_levels = 0;
    p->lw = NULL;
    p->lh = NULL;
    p->img = NULL;
    p->num_channels = 0;
    p->alloc.user = NULL;
    p->alloc.alloc = NULL;
    p->alloc.free = NULL;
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

static inline void exr_sc_image_free(exr_image *img) {
    exr_image_free(img);
}
static inline uint8_t *__counted_by(n)
exr_sc_u8_mut_c(const uint8_t *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(uint8_t *, p, n); }
}

static inline int exr_sc_ch_name_eq1(const exr_channel *ch,
                                            const char *__null_terminated name) {
    return exr_streq_counted(ch->name, exr_strlen(name), name);
}

/* Core lifetime accessors (legacy header/part/image fields). */
static inline uint32_t exr_sc_attr_list_count_v(const exr_attr_list *l) {
    return l->count;
}
static inline uint32_t exr_sc_attr_list_capacity_v(const exr_attr_list *l) {
    return l->capacity;
}
static inline void exr_sc_attr_list_set_count(exr_attr_list *l, uint32_t n) {
    l->count = n;
}
/* Count is in-use entries; items is bounded by capacity. */
static inline void exr_sc_attr_list_inc_count(exr_attr_list *l) {
    l->count++;
}
static inline char *__null_terminated exr_sc_attr_name_ptr(const exr_attr *a) {
    return a->name;
}
static inline char *__null_terminated exr_sc_attr_type_ptr_mut(const exr_attr *a) {
    return a->type_name;
}
static inline uint8_t *_Nullable exr_sc_attr_data_ptr_mut(exr_attr *a) {
    return a->data;
}
static inline int exr_sc_attr_name_eq(const exr_attr *a, const char *__null_terminated name) {
    return exr_strcmp(a->name, name) == 0;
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
static inline void exr_sc_header_move_channels(exr_header *h, exr_channel *_Owned _Nullable __counted_by_or_null(nch) c, int32_t nch) {
    _Set(h->channels, h->num_channels, c, nch);
}

static inline void exr_sc_header_shallow_copy(exr_header *dst, const exr_header *src) {
    *dst = *src;
}
static inline void exr_sc_header_set_data_window(exr_header *h, const exr_box2i *w) {
    h->data_window = *w;
}

static inline uint32_t exr_sc_attribute_size(const exr_attribute *a) {
    return a->size;
}
static inline const uint8_t *__counted_by(n)
exr_sc_attribute_bytes(const exr_attribute *a, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const uint8_t *, a->data, n); }
}
static inline int exr_sc_attribute_type_eq(const exr_attribute *a, const char *__null_terminated type) {
    return exr_strcmp(a->type_name, type) == 0;
}
static inline const uint8_t *_Nullable exr_sc_preview_pixels(const exr_preview_image *p) {
    return p->pixels;
}

static inline void *_Nullable exr_sc_part_images_block_ptr(exr_part *p) {
    return p->images_block;
}

static inline int32_t exr_sc_image_num_parts(const exr_image *img) {
    return img->num_parts;
}
static inline const exr_allocator *exr_sc_image_alloc(const exr_image *img) {
    return &img->alloc;
}
static inline void exr_sc_image_zero(exr_image *img) {
    *img = (exr_image){0};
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
static inline exr_attr_list *_Owned _Nullable
exr_sc_header_take_attrs(exr_header *h) {
    return _Take(h->attrs);
}
static inline void exr_sc_attr_list_abort(const exr_allocator *a,
                                                   exr_attr_list *_Owned _Nullable dst,
                                                   uint32_t n) {
    if (!dst) return;
    exr_sc_attr_list_set_count(dst, n);
    exr_attr_list_free(a, _Take(dst));
}

static inline const exr_allocator *exr_sc_context_alloc(exr_context *ctx) {
    return &ctx->alloc;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif
