/*
 * tocio - Safe C contracts for functions declared in the legacy
 * toc_internal.h: the same functions, re-declared with their bounds
 * so strict files call them without __unsafe wrappers. Annotations
 * match the definitions exactly.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CONTRACTS_H_
#define TOCIO_CONTRACTS_H_

#include "toc_internal.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

/* The three push builders are declared with array parameters in the legacy
 * toc_internal.h; these counted-pointer forms are their Safe C contracts.
 * Under other compilers __counted_by expands away and GCC's
 * -Warray-parameter fires on the mismatch, so skip them there (the legacy
 * declarations above are the ones that apply). */
#ifdef __SAFE_C__
toc_result toc_push_exp_linear(toc_op_list *list, const float *__counted_by(4) gamma,
                               const float *__counted_by(4) offset, int inverse,
                               int mirror);
toc_result toc_push_logcam(toc_op_list *list, float base,
                           const float *__counted_by(3) ls,
                           const float *__counted_by(3) lo,
                           const float *__counted_by(3) ns,
                           const float *__counted_by(3) no,
                           const float *__counted_by(3) brk,
                           const float *_Nullable __counted_by_or_null(3) lslope,
                           int inverse);
toc_result toc_push_cdl(toc_op_list *list, const float *__counted_by(3) sl,
                        const float *__counted_by(3) of,
                        const float *__counted_by(3) pw, float sat,
                        int clamp_val, int invert);
#endif

const toc_allocator *_Static toc_default_allocator(void);

void *_Owned _Nullable toc_malloc(const toc_allocator *a, size_t size);

toc_op *_Nullable toc_op_list_push(toc_op_list *list, toc_op_kind kind);
toc_result toc_invert_op(toc_op_list *_Nullable list, toc_op *op);
const toc_node *_Nullable toc_node_map_get(const toc_node *n, const char *key);
const char *_Nullable toc_node_scalar(const toc_node *n);
toc_aces2 *_Nullable toc_aces2_init(const toc_allocator *_Nullable a, float peak,
                                    const float lim[8]);
int toc_op_list_own(toc_op_list *list, float *data);
void toc_free(const toc_allocator *a, void *_Owned _Nullable ptr);
char *_Nullable toc_arena_strndup(toc_arena *ar, const char *s, size_t n);

void *_Owned _Nullable toc_arena_alloc(toc_arena *ar, size_t size);

void toc_arena_init(toc_arena *ar, const toc_allocator *a);
void toc_arena_free(toc_arena *ar);
const toc_node *_Nullable toc_cfg_find_colorspace(const toc_config *_Nullable cfg,
                                                  const char *_Nullable __null_terminated name);
int toc_cfg_cs_in_display_section(const toc_config *_Nullable cfg,
                                  const char *_Nullable __null_terminated name);
const char *_Nullable __null_terminated
toc_cfg_resolve_role(const toc_config *_Nullable cfg,
                     const char *_Nullable __null_terminated name);
int toc_cfg_is_data(const toc_node *_Nullable cs);
const toc_node *_Nullable toc_cfg_cs_transform(const toc_node *_Nullable cs,
                                               int want_to_ref,
                                               int *_Nullable out_invert);
const toc_node *_Nullable toc_cfg_find_view_transform(const toc_config *_Nullable cfg,
                                                      const char *_Nullable __null_terminated name);
const toc_node *_Nullable toc_cfg_default_view_transform(const toc_config *_Nullable cfg);
const toc_node *_Nullable toc_cfg_find_look(const toc_config *_Nullable cfg,
                                            const char *_Nullable __null_terminated name);
toc_result toc_builtin_expand(toc_op_list *list, const char *style, int invert);
toc_result toc_lower_fixedfunc(toc_op_list *list, const toc_node *node, int invert);
void toc_lut3d_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);
void toc_aces2_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);

void toc_sb_init(toc_sb *sb, const toc_allocator *a);
int toc_sb_putc(toc_sb *sb, char c);
int toc_sb_putn(toc_sb *sb, const char *__counted_by(n) s, size_t n);
void toc_sb_free(toc_sb *sb);

#endif /* TOCIO_CONTRACTS_H_ */
