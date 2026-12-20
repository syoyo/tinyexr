/*
 * TinyEXR - stdio boundary trust helpers.
 *
 * Safe C has no ownership contract for fopen64/fseeko64 or the
 * callback user casts; these are the audited boundary. Included by
 * exr_stdio.c after <stdio.h> and the EXR_FSEEK/EXR_FTELL macros.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef EXR_STDIO_TRUST_H
#define EXR_STDIO_TRUST_H

#include "safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* macOS stdio headers model fopen's ownership contract, so there the
 * wrapper is plain checked; on Linux glibc it is not modelled in Safe C
 * 0.5.x and the audited whole-__unsafe wrapper is required. */
#if defined(__APPLE__)
static inline FILE *_Owned _Nullable stdio_trust_fopen(const char *path,
                                                     const char *mode) {
    return fopen(path, mode);
}
#else
__unsafe static inline FILE *_Owned _Nullable stdio_trust_fopen(const char *path,
                                                                 const char *mode) {
    return fopen(path, mode);
}
#endif
static inline int stdio_trust_fclose(FILE *_Owned _Nullable fp) {
    __unsafe { return fclose(fp); }
}
__unsafe static inline int stdio_trust_fclose_borrowed(FILE *fp) {
    return fclose(fp);
}
__unsafe static inline int stdio_trust_fseek(FILE *fp, long long off, int whence) {
    return EXR_FSEEK(fp, (exr_file_offset)off, whence);
}
__unsafe static inline long long stdio_trust_ftell(FILE *fp) {
    return (long long)EXR_FTELL(fp);
}
__unsafe static inline size_t stdio_trust_fread(void *_Nullable dst, size_t len, FILE *fp) {
    return fread(__unsafe_forge_bidi_indexable(void *, dst, len), 1, len, fp);
}
__unsafe static inline size_t stdio_trust_fwrite(const void *_Nullable src, size_t len, FILE *fp) {
    return fwrite(__unsafe_forge_bidi_indexable(const void *, src, len), 1, len, fp);
}
__unsafe static inline FILE *stdio_trust_file(void *user) {
    return __unsafe_forge_single(FILE *, user);
}
__unsafe static inline void stdio_trust_fill_sink(exr_data_sink *sink, FILE *fp,
    exr_result (*write_fn)(void *, const void *, size_t),
    exr_result (*seek_fn)(void *, uint64_t),
    exr_result (*close_fn)(void *)) {
    sink->user = (void *)fp;
    sink->write = write_fn;
    sink->seek = seek_fn;
    sink->close = close_fn;
}
__unsafe static inline void stdio_trust_set_sink_user(exr_data_sink *sink, FILE *fp) {
    sink->user = (void *)fp;
}
/* Checked: a compound literal zeroes the struct without a void * cast. */
static inline void stdio_trust_zero_image(exr_image *img) {
    *img = (exr_image){0};
}
__unsafe static inline void stdio_trust_zero_spectral(exr_spectral_image *img) {
    memset(img, 0, sizeof(*img));
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_STDIO_TRUST_H */

#ifdef EXR_STDIO_TRUST2
#ifndef EXR_STDIO_TRUST2_H
#define EXR_STDIO_TRUST2_H

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

__unsafe static inline file_source *stdio_trust_source(void *user) {
    return __unsafe_forge_single(file_source *, user);
}
__unsafe static inline file_source *_Owned _Nullable
stdio_trust_alloc_source(const exr_allocator *_Nullable a) {
    return (file_source *)exr_calloc(a, 1, sizeof(file_source));
}
__unsafe static inline void stdio_trust_reader_attach(exr_reader *r, file_source *owner,
                                                      void (*close_fn)(void *)) {
    r->owned_source = (void *)owner;
    r->close_source = close_fn;
}
__unsafe static inline void stdio_trust_set_source_user(exr_data_source *source,
                                                      file_source *owner) {
    source->user = (void *)owner;
}
static exr_result file_source_read(void *user, uint64_t off, uint64_t len, void *dst);
__unsafe static inline void stdio_trust_fill_source(exr_data_source *source,
                                                  file_source *owner, uint64_t size) {
    source->user = (void *)owner;
    source->read = file_source_read;
    source->total_size = size;
}
__unsafe static inline void stdio_trust_close_source(file_source *_Owned _Nullable source) {
    fclose(source->fp);
    exr_free(&source->alloc, source);
}
__unsafe static inline void stdio_trust_close_source_borrowed(file_source *source) {
    fclose(source->fp);
    exr_free(&source->alloc, source);
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_STDIO_TRUST2_H */
#endif /* EXR_STDIO_TRUST2 */
