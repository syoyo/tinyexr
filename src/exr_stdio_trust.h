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

#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* macOS stdio headers model fopen's ownership contract, so there the
 * wrapper is plain checked; on Linux glibc it is not modelled in Safe C
 * 0.5.x and the audited raw trust wrapper is required. */
FILE *_Owned _Nullable stdio_trust_fopen(const char *path,
                                                     const char *mode);
int stdio_trust_fclose(FILE *_Owned _Nullable fp);

int stdio_trust_fclose_borrowed(FILE *fp);

int stdio_trust_fseek(FILE *fp, long long off, int whence);

long long stdio_trust_ftell(FILE *fp);

size_t stdio_trust_fread(void *_Nullable dst, size_t len, FILE *fp);

size_t stdio_trust_fwrite(const void *_Nullable src, size_t len, FILE *fp);

FILE *stdio_trust_file(void *user);

void stdio_trust_fill_sink(exr_data_sink *sink, FILE *fp,
    exr_result (*write_fn)(void *, const void *, size_t),
    exr_result (*seek_fn)(void *, uint64_t),
    exr_result (*close_fn)(void *));

void stdio_trust_set_sink_user(exr_data_sink *sink, FILE *fp);

/* Checked: a compound literal zeroes the struct without a void * cast. */
static inline void stdio_trust_zero_image(exr_image *img) {
    *img = (exr_image){0};
}
void stdio_trust_zero_spectral(exr_spectral_image *img);


#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_STDIO_TRUST_H */

#ifdef EXR_STDIO_TRUST2
#ifndef EXR_STDIO_TRUST2_H
#define EXR_STDIO_TRUST2_H
#ifdef __SAFE_C__
#pragma clang safe_c types /* defined in plain C: see safe-c-abi-check */
#endif

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

file_source *stdio_trust_source(void *user);

file_source *_Owned _Nullable
stdio_trust_alloc_source(const exr_allocator *_Nullable a);

void stdio_trust_reader_attach(exr_reader *r, file_source *owner,
                                                      void (*close_fn)(void *));

void stdio_trust_set_source_user(exr_data_source *source,
                                                      file_source *owner);

exr_result file_source_read(void *user, uint64_t off, uint64_t len, void *dst);
void stdio_trust_fill_source(exr_data_source *source,
                                                  file_source *owner, uint64_t size);

void stdio_trust_close_source(file_source *_Owned _Nullable source);

void stdio_trust_close_source_borrowed(file_source *source);


#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* EXR_STDIO_TRUST2_H */
#endif /* EXR_STDIO_TRUST2 */
