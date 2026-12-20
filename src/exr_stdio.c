/*
 * TinyEXR - optional stdio convenience layer.
 *
 * This is the ONLY translation unit in the library that uses <stdio.h>. The rest
 * of the core does all I/O through caller callbacks (exr_data_source /
 * exr_data_sink), so it can build freestanding. Link this TU for the convenient
 * path-based helpers; omit it for embedded/WASM targets.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if !defined(_WIN32)
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200112L
#endif
#endif

#include "exr_reader_decls.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

#include <stdio.h>

#if defined(_WIN32)
#define EXR_FSEEK _fseeki64
#define EXR_FTELL _ftelli64
typedef __int64 exr_file_offset;
#else
#include <sys/types.h>
#define EXR_FSEEK fseeko
#define EXR_FTELL ftello
typedef off_t exr_file_offset;
#endif

#include "exr_stdio_trust.h"

static exr_result checked_file_size(FILE *fp, const exr_context *_Nullable context,
                                    uint64_t *out) {
    exr_file_offset sz;
    uint64_t lim = exr_context_max_file_bytes(context);
    if (stdio_trust_fseek(fp, 0, SEEK_END) != 0) return EXR_ERROR_IO;
    sz = (exr_file_offset)stdio_trust_ftell(fp);
    if (sz < 0 || stdio_trust_fseek(fp, 0, SEEK_SET) != 0) return EXR_ERROR_IO;
    if (lim && (uint64_t)sz > lim)
        return EXR_ERROR_LIMIT_EXCEEDED;
    *out = (uint64_t)sz;
    return EXR_SUCCESS;
}

/* ---- whole-file load --------------------------------------------------- */

exr_result exr_load_from_file_ctx(exr_context *context, const char *path,
                                  const exr_allocator *alloc, exr_image *out) {
    exr_reader *_Owned _Nullable r = NULL;
    exr_result rc;
    if (!path || !out) return EXR_ERROR_INVALID_ARGUMENT;
    stdio_trust_zero_image(out);
    r = exr_reader_open_file_ctx(context, path, alloc, &rc);
    if (rc != EXR_SUCCESS) {
        if (r) exr_sc_reader_close(_Take(r));
        return rc;
    }
    if (!r) return EXR_ERROR_IO;
    {
        const exr_allocator a = *exr_sc_reader_alloc(r);
        rc = exr_load_reader_core(r, &a, out);
    }
    if (rc != EXR_SUCCESS) exr_image_free(out);
    exr_sc_reader_close(_Take(r));
    return rc;
}

exr_result exr_load_from_file(const char *path, const exr_allocator *alloc,
                              exr_image *out) {
    return exr_load_from_file_ctx(NULL, path, alloc, out);
}

/* The stdio source owns only a FILE and a small callback wrapper. */
typedef struct file_source {
    FILE *_Owned fp;
    exr_allocator alloc;
    uint64_t position;
} file_source;

#define EXR_STDIO_TRUST2 1
#include "exr_stdio_trust.h"

static exr_result file_source_read(void *user, uint64_t off, uint64_t len, void *dst) {
    file_source *source = stdio_trust_source(user);
    exr_file_offset pos = (exr_file_offset)off;
    if (len > SIZE_MAX || len > UINT64_MAX - off) return EXR_ERROR_LIMIT_EXCEEDED;
    if (pos < 0 || (uint64_t)pos != off) return EXR_ERROR_IO;
    if (source->position != off && stdio_trust_fseek(source->fp, (long long)pos, SEEK_SET) != 0)
        return EXR_ERROR_IO;
    if (stdio_trust_fread(dst, (size_t)len, source->fp) != (size_t)len) {
        source->position = UINT64_MAX; return EXR_ERROR_IO;
    }
    source->position = off + len;
    return EXR_SUCCESS;
}

static void file_source_close(void *user) {
    stdio_trust_close_source_borrowed(stdio_trust_source(user));
}

/* The hosted adapter owns FILE until the reader takes the callback. */
static exr_reader *_Owned _Nullable file_open_reader(
    exr_context *_Nullable context, const char *path, const exr_allocator *alloc,
    exr_result *status) {
    FILE *_Owned _Nullable fp;
    uint64_t size;
    file_source *_Owned _Nullable owner;
    exr_data_source source;
    exr_reader *_Owned _Nullable r;

    if (!alloc) alloc = exr_default_allocator();
    if (!alloc || !path || !exr_allocator_valid(alloc)) {
        *status = EXR_ERROR_INVALID_ARGUMENT;
        return NULL;
    }
    fp = stdio_trust_fopen(path, "rb");
    if (!fp) {
        *status = EXR_ERROR_IO;
        return NULL;
    }
    *status = checked_file_size(fp, context, &size);
    if (*status != EXR_SUCCESS || !size) {
        (void)stdio_trust_fclose(fp);
        if (*status == EXR_SUCCESS) *status = EXR_ERROR_INVALID_FILE;
        return NULL;
    }
    owner = stdio_trust_alloc_source(alloc);
    if (!owner) {
        (void)stdio_trust_fclose(fp);
        *status = EXR_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    owner->fp = fp;
    owner->alloc = *alloc;
    owner->position = 0;
    stdio_trust_fill_source(&source, owner, size);
    r = exr_sc_own_reader(exr_reader_open_source_core(&source, alloc, status));
    if (*status != EXR_SUCCESS || !r) {
        if (*status == EXR_SUCCESS) *status = EXR_ERROR_IO;
        if (r) exr_sc_reader_close(_Take(r));
        stdio_trust_close_source(_Take(owner));
        return NULL;
    }
    stdio_trust_reader_attach(r, owner, file_source_close);
    (void)_Take(owner); /* the reader owns it via owned_source */
    return r;
}

exr_reader *_Owned _Nullable exr_reader_open_file_ctx(
    exr_context *context, const char *path, const exr_allocator *alloc, exr_result *status) {
    exr_result ignored;
    if (status) return file_open_reader(context, path, alloc, status);
    return file_open_reader(context, path, alloc, &ignored);
}

exr_reader *_Owned _Nullable exr_reader_open_file(const char *path,
    const exr_allocator *alloc, exr_result *status) {
    exr_result ignored;
    if (status) return file_open_reader(NULL, path, alloc, status);
    return file_open_reader(NULL, path, alloc, &ignored);
}

exr_result exr_spectral_load_part_from_file(const char *path, int32_t part,
                                             const exr_allocator *alloc,
                                             exr_spectral_image *out) {
    exr_reader *_Owned _Nullable r = NULL;
    exr_result rc;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    stdio_trust_zero_spectral(out);
    r = exr_reader_open_file(path, alloc, &rc);
    if (rc != EXR_SUCCESS) {
        if (r) exr_sc_reader_close(_Take(r));
        return rc;
    }
    if (!r) return EXR_ERROR_IO;
    rc = exr_spectral_read_part_core(r, part, out);
    exr_sc_reader_close(_Take(r));
    return rc;
}

exr_result exr_spectral_load_from_file(const char *path,
                                       const exr_allocator *alloc,
                                       exr_spectral_image *out) {
    return exr_spectral_load_part_from_file(path, -1, alloc, out);
}

/* ---- whole-file save --------------------------------------------------- */

static exr_result write_all(const char *path, const void *_Nullable data, size_t size) {
    FILE *_Owned _Nullable fp = stdio_trust_fopen(path, "wb");
    if (!fp) return EXR_ERROR_IO;
    if (size && stdio_trust_fwrite(data, size, fp) != size) {
        (void)stdio_trust_fclose(fp);
        return EXR_ERROR_IO;
    }
    if (stdio_trust_fclose(fp) != 0) return EXR_ERROR_IO;
    return EXR_SUCCESS;
}

exr_result exr_save_to_file_ctx(exr_context *context, const char *path,
                                 const exr_image *img,
                                 exr_compression compression) {
    exr_out_buf ob = {0};
    const exr_allocator *a = exr_default_allocator();
    exr_result rc;
    if (!a) return EXR_ERROR_OUT_OF_MEMORY;
    if (!path || !img) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_save_to_memory_ob(context, a, img, compression, &ob);
    if (!EXR_OK(rc)) {
        exr_safec_free(a, _Take(ob.data));
        return rc;
    }
    rc = write_all(path, ob.data, ob.size);
    exr_safec_free(a, _Take(ob.data));
    return rc;
}

exr_result exr_save_to_file(const char *path, const exr_image *img,
                            exr_compression compression) {
    return exr_save_to_file_ctx(NULL, path, img, compression);
}

exr_result exr_writer_finalize_to_file(exr_writer *w, const char *path) {
    exr_out_buf ob = {0};
    exr_result rc;
    if (!w || !path) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_writer_finalize_ob(w, &ob);
    if (!EXR_OK(rc)) {
        exr_safec_free(exr_writer_allocator(w), _Take(ob.data));
        return rc;
    }
    rc = write_all(path, ob.data, ob.size);
    exr_safec_free(exr_writer_allocator(w), _Take(ob.data));
    return rc;
}

/* ---- file-backed streaming sink ---------------------------------------- */

static exr_result file_sink_write(void *user, const void *data, size_t len) {
    FILE *fp = stdio_trust_file(user);
    if (len && stdio_trust_fwrite(data, len, fp) != len) return EXR_ERROR_IO;
    return EXR_SUCCESS;
}
static exr_result file_sink_seek(void *user, uint64_t off) {
    FILE *fp = stdio_trust_file(user);
    exr_file_offset pos = (exr_file_offset)off;
    if (pos < 0 || (uint64_t)pos != off || stdio_trust_fseek(fp, (long long)pos, SEEK_SET) != 0)
        return EXR_ERROR_IO;
    return EXR_SUCCESS;
}
static exr_result file_sink_close(void *user) {
    FILE *fp = stdio_trust_file(user);
    return (stdio_trust_fclose_borrowed(fp) == 0) ? EXR_SUCCESS : EXR_ERROR_IO;
}

exr_result exr_writer_begin_stream_file(exr_writer *w, const char *path,
                                        exr_compression comp) {
    exr_data_sink sink;
    exr_result rc;
    FILE *_Owned _Nullable fp;
    if (!w || !path) return EXR_ERROR_INVALID_ARGUMENT;
    fp = stdio_trust_fopen(path, "wb+");
    if (!fp) return EXR_ERROR_IO;
    stdio_trust_fill_sink(&sink, fp, file_sink_write, file_sink_seek, file_sink_close);
    rc = exr_writer_begin_stream(w, &sink, comp);
    if (!EXR_OK(rc)) (void)stdio_trust_fclose(fp); /* ownership not transferred on failure */
    else (void)_Take(fp); /* the writer owns it via sink.user */
    return rc;
}
