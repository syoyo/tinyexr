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

#include "exr_contracts.h"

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

__unsafe static exr_result checked_file_size(FILE *fp, const exr_context *context,
                                    uint64_t *out) {
    exr_file_offset sz;
    uint64_t lim = exr_context_max_file_bytes(context);
    if (EXR_FSEEK(fp, 0, SEEK_END) != 0) return EXR_ERROR_IO;
    sz = EXR_FTELL(fp);
    if (sz < 0 || EXR_FSEEK(fp, 0, SEEK_SET) != 0) return EXR_ERROR_IO;
    if (lim && (uint64_t)sz > lim)
        return EXR_ERROR_LIMIT_EXCEEDED;
    *out = (uint64_t)sz;
    return EXR_SUCCESS;
}

/* ---- whole-file load --------------------------------------------------- */

__unsafe exr_result exr_load_from_file_ctx(exr_context *context, const char *path,
                                  const exr_allocator *alloc, exr_image *out) {
    exr_reader *_Owned _Nullable r = NULL;
    exr_result rc;
    if (!path || !out) return EXR_ERROR_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    r = exr_reader_open_file_ctx(context, path, alloc, &rc);
    if (rc != EXR_SUCCESS) return rc;
    rc = exr_load_reader(r, &r->alloc, out);
    if (rc != EXR_SUCCESS) exr_image_free(out);
    exr_reader_close(r);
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

__unsafe static exr_result file_source_read(void *user, uint64_t off, uint64_t len, void *dst) {
    file_source *source = (file_source *)user;
    exr_file_offset pos = (exr_file_offset)off;
    if (len > SIZE_MAX || len > UINT64_MAX - off) return EXR_ERROR_LIMIT_EXCEEDED;
    if (pos < 0 || (uint64_t)pos != off) return EXR_ERROR_IO;
    if (source->position != off && EXR_FSEEK(source->fp, pos, SEEK_SET) != 0)
        return EXR_ERROR_IO;
    void *bytes;
    __unsafe { bytes = __unsafe_forge_bidi_indexable(void *, dst, (size_t)len); }
    if (fread(bytes, 1, (size_t)len, source->fp) != (size_t)len) {
        source->position = UINT64_MAX; return EXR_ERROR_IO;
    }
    source->position = off + len;
    return EXR_SUCCESS;
}

__unsafe static void file_source_close(void *user) {
    file_source *source = (file_source *)user;
    fclose(source->fp);
    exr_free(&source->alloc, source);
}

/* The hosted adapter owns FILE until the reader takes the callback. */
__unsafe static exr_reader *_Owned _Nullable file_open_reader(
    exr_context *_Nullable context, const char *path, const exr_allocator *alloc,
    exr_result *status) {
    FILE *_Owned _Nullable fp;
    uint64_t size;
    file_source *owner;
    exr_data_source source;
    exr_reader *__single r = NULL;

    if (!alloc) alloc = exr_default_allocator();
    if (!path || !exr_allocator_valid(alloc)) {
        *status = EXR_ERROR_INVALID_ARGUMENT;
        return NULL;
    }
    fp = fopen(path, "rb");
    if (!fp) {
        *status = EXR_ERROR_IO;
        return NULL;
    }
    *status = checked_file_size(fp, context, &size);
    if (*status != EXR_SUCCESS || !size) {
        fclose(fp);
        if (*status == EXR_SUCCESS) *status = EXR_ERROR_INVALID_FILE;
        return NULL;
    }
    owner = (file_source *)exr_malloc(alloc, sizeof(*owner));
    if (!owner) {
        fclose(fp);
        *status = EXR_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    owner->fp = fp;
    owner->alloc = *alloc;
    owner->position = 0;
    source.user = owner;
    source.read = file_source_read;
    source.total_size = size;
    *status = exr_reader_open_source_ctx(context, &source, alloc, &r);
    if (*status != EXR_SUCCESS) {
        file_source_close(owner);
        return NULL;
    }
    r->owned_source = owner;
    r->close_source = file_source_close;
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

__unsafe exr_result exr_spectral_load_part_from_file(const char *path, int32_t part,
                                            const exr_allocator *alloc,
                                            exr_spectral_image *out) {
    exr_reader *_Owned _Nullable r = NULL;
    exr_result rc;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    memset(out, 0, sizeof(*out));
    r = exr_reader_open_file(path, alloc, &rc);
    if (rc != EXR_SUCCESS) return rc;
    rc = exr_spectral_read_part(r, part, out);
    exr_reader_close(r);
    return rc;
}

exr_result exr_spectral_load_from_file(const char *path,
                                       const exr_allocator *alloc,
                                       exr_spectral_image *out) {
    return exr_spectral_load_part_from_file(path, -1, alloc, out);
}

/* ---- whole-file save --------------------------------------------------- */

__unsafe static exr_result write_all(const char *path, const void *__sized_by(size) data, size_t size) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return EXR_ERROR_IO;
    if (size && fwrite(data, 1, size, fp) != size) {
        fclose(fp);
        return EXR_ERROR_IO;
    }
    if (fclose(fp) != 0) return EXR_ERROR_IO;
    return EXR_SUCCESS;
}

__unsafe exr_result exr_save_to_file_ctx(exr_context *context, const char *path,
                                const exr_image *img,
                                exr_compression compression) {
    void *__single data = NULL;
    size_t size = 0;
    exr_result rc;
    const exr_allocator *a = exr_default_allocator();

    if (!path || !img) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_save_to_memory_ctx(context, &data, &size, a, img, compression);
    if (!EXR_OK(rc)) return rc;
    const void *bytes;
    __unsafe { bytes = __unsafe_forge_bidi_indexable(const void *, data, size); }
    rc = write_all(path, bytes, size);
    exr_free(a, data);
    return rc;
}

exr_result exr_save_to_file(const char *path, const exr_image *img,
                            exr_compression compression) {
    return exr_save_to_file_ctx(NULL, path, img, compression);
}

__unsafe exr_result exr_writer_finalize_to_file(exr_writer *w, const char *path) {
    void *__single data = NULL;
    size_t size = 0;
    exr_result rc;
    if (!w || !path) return EXR_ERROR_INVALID_ARGUMENT;
    rc = exr_writer_finalize_to_memory(w, &data, &size);
    if (!EXR_OK(rc)) return rc;
    const void *bytes;
    __unsafe { bytes = __unsafe_forge_bidi_indexable(const void *, data, size); }
    rc = write_all(path, bytes, size);
    exr_free(exr_writer_allocator(w), data); /* freed with the writer allocator */
    return rc;
}

/* ---- file-backed streaming sink ---------------------------------------- */

__unsafe static exr_result file_sink_write(void *user, const void *__sized_by(len) data, size_t len) {
    FILE *fp = (FILE *)user;
    if (len && fwrite(data, 1, len, fp) != len) return EXR_ERROR_IO;
    return EXR_SUCCESS;
}
__unsafe static exr_result file_sink_seek(void *user, uint64_t off) {
    FILE *fp = (FILE *)user;
    exr_file_offset pos = (exr_file_offset)off;
    if (pos < 0 || (uint64_t)pos != off || EXR_FSEEK(fp, pos, SEEK_SET) != 0)
        return EXR_ERROR_IO;
    return EXR_SUCCESS;
}
__unsafe static exr_result file_sink_close(void *user) {
    FILE *fp = (FILE *)user;
    return (fclose(fp) == 0) ? EXR_SUCCESS : EXR_ERROR_IO;
}

__unsafe exr_result exr_writer_begin_stream_file(exr_writer *w, const char *path,
                                        exr_compression comp) {
    exr_data_sink sink;
    exr_result rc;
    FILE *fp;
    if (!w || !path) return EXR_ERROR_INVALID_ARGUMENT;
    fp = fopen(path, "wb+");
    if (!fp) return EXR_ERROR_IO;
    sink.user = fp;
    sink.write = file_sink_write;
    sink.seek = file_sink_seek;
    sink.close = file_sink_close; /* the writer calls this once at end_stream */
    rc = exr_writer_begin_stream(w, &sink, comp);
    if (!EXR_OK(rc)) fclose(fp); /* ownership not transferred on failure */
    return rc;
}
