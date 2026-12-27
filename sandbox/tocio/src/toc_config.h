/*
 * tocio - checked cores of the YAML parser, the config model and the hosted
 * loader. Their legacy entry points (`T **` out parameters, which strict Safe
 * C rejects) are plain-C forwarders in toc_yaml_api.c, toc_config_api.c and
 * toc_stdio_api.c. Not a legacy header: include after toc_internal.h.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CONFIG_H_
#define TOCIO_CONFIG_H_

#include "../../../src/safec.h"
#include "toc_internal.h"

/* Unannotated pointers below are nonnull (what Safe C assumes); the pragma
 * states it for stock clang's nullability-completeness check. */
#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* Checked cores of toc_node_map_get / toc_node_scalar (toc_yaml.c; the
 * legacy declarations in toc_internal.h carry no contract). Results borrow
 * from the node tree. */
const toc_node *_Nullable toc_yaml_map_get(const toc_node *_Nullable n,
                                           const char *_Nullable __null_terminated key);
const char *_Nullable __null_terminated toc_yaml_scalar(const toc_node *_Nullable n);

/* Parse YAML text into a node tree allocated from `ar` (toc_yaml_parse). On
 * error returns NULL, sets *rc and (optionally) *err_line. */
toc_node *_Nullable toc_yaml_parse_tree(const toc_arena *ar,
                                        const char *__counted_by(len) text,
                                        size_t len, toc_result *rc,
                                        int *_Nullable err_line);

/* toc_config_parse: the parsed config, or NULL with *rc set. */
toc_config *_Owned _Nullable
toc_config_parse_new(const char *__counted_by(len) yaml, size_t len,
                     const toc_allocator *_Nullable a, toc_result *rc);

/* Step through a view's comma-separated `looks` scalar (n bytes): store the
 * next entry's offset and length and move *pos past it. Returns 0 when no entry
 * is left. The string is only read, since a config may be shared by threads. */
int toc_cfg_view_looks_next(const toc_node *lk, size_t n, size_t *pos,
                            size_t *start, size_t *len, int *inverse);
/* Same scan over an explicit byte span (offsets are relative to `s`). */
int toc_cfg_view_looks_next_in(const char *__counted_by(n) s, size_t n,
                               size_t *pos, size_t *start, size_t *len, int *inverse);
/* The `|`-separated look alternatives in lk[0..n); option `idx` spans
 * [start, start + len) within that string. */
size_t toc_cfg_looks_num_options(const toc_node *lk, size_t n);
void toc_cfg_looks_option(const toc_node *lk, size_t n, size_t idx,
                          size_t *start, size_t *len);
/* The NamedTransform (from the config's `named_transforms` list) whose name or
 * alias is `name`, or NULL. */
const toc_node *_Nullable toc_cfg_find_named_transform(const toc_config *cfg,
                                                       const char *__null_terminated name);
/* The Look (from the config's `looks` list) whose name or alias is the entry
 * [start, start + len) of `lk`. */
const toc_node *_Nullable toc_cfg_find_look(const toc_config *cfg,
                                            const toc_node *lk, size_t start,
                                            size_t len);
/* Look whose name or alias matches the byte span `name[0..len)`. */
const toc_node *_Nullable toc_cfg_find_look_span(const toc_config *cfg,
                                                 const char *__counted_by(len) name,
                                                 size_t len);

#ifndef TOC_FREESTANDING
/* toc_config_load_file without the reader install: read and parse `path`.
 * Returns NULL with *rc set; *parsed is 1 once the text reached the parser. */
toc_config *_Owned _Nullable
toc_stdio_load_config(const char *__null_terminated path,
                      const toc_allocator *_Nullable a, toc_result *rc,
                      int *parsed);
/* The default reader's base directory for a config loaded from `path`
 * (arena-owned), or NULL when out of memory. */
char *_Nullable toc_stdio_config_dir(toc_config *cfg,
                                     const char *__null_terminated path);
/* The default reader: load `name` relative to `dir`. Returns the bytes
 * (allocated with `a`, NUL-terminated) and their count in *len, or NULL with
 * *rc set. */
char *_Owned _Nullable __counted_by(*len)
toc_stdio_read_rel(const char *_Nullable __null_terminated dir,
                   const char *__null_terminated name, const toc_allocator *a,
                   size_t *len, toc_result *rc);
#endif

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CONFIG_H_ */
