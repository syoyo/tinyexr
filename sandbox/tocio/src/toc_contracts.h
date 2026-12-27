/*
 * tocio - Safe C contracts for functions declared in the legacy
 * toc_internal.h: the same functions, re-declared with their bounds
 * so strict files call them directly. Annotations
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

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

/* ---- struct field annotations (types redeclarations) ---------------------
 * Redeclarations of the legacy structs with their documented invariants
 * (see toc_safec.h), believed under the types pragma above. Layout is
 * unchanged. Guarded by __SAFE_C__: other compilers keep the legacy
 * definitions from toc_internal.h/tocio.h. Field order/types must match
 * the originals exactly. */
#ifdef __SAFE_C__
struct toc_arena_block {
    struct toc_arena_block *_Nullable next;
    size_t used, cap;
};
struct toc_arena {
    toc_allocator alloc;
    toc_arena_block *_Nullable head;
};
struct toc_sb {
    toc_allocator alloc;
    char *_Nullable __counted_by_or_null(cap) buf;
    size_t len, cap;
    int oom;
};
struct toc_node {
    toc_node_kind kind;
    const char *_Nullable _Unchecked tag;
    const char *_Nullable _Unchecked scalar;
    struct toc_node *_Nullable *_Nullable _Unchecked items;
    size_t n_items;
    const char *_Nullable *_Nullable _Unchecked keys;
    struct toc_node *_Nullable *_Nullable _Unchecked vals;
    size_t n_pairs;
};
struct toc_config {
    toc_arena ar;
    toc_node *_Nullable root;
    toc_file_reader reader;
    void *_Nullable reader_user;
    toc_allocator alloc;
};
struct toc_lut1d {
    int length;
    int channels;
    float domain_min, domain_max;
    const float *_Nullable data;
    int interp;
    int hue_adjust;
};
struct toc_lut3d {
    int size;
    float domain_min[3], domain_max[3];
    const float *_Nullable data;
    int interp;
};
struct toc_op {
    toc_op_kind kind;
    union {
        struct { float m[16]; float off[4]; } matrix;
        struct {
            float scale[4], offset[4], min[4], max[4];
            int clamp_lo, clamp_hi;
        } range;
        struct { float e[4]; int mirror; } exponent;
        struct {
            float scale[4], offset[4], gamma[4], breakpoint[4], slope[4];
            int inverse;
            int mirror;
        } exp_linear;
        struct {
            float log_slope[3], log_offset[3];
            float lin_slope[3], lin_offset[3];
            float base;
            int inverse;
        } log;
        struct {
            float log_slope[3], log_offset[3];
            float lin_slope[3], lin_offset[3];
            float lin_break[3];
            float linear_slope[3];
            float linear_offset[3];
            float base;
            int inverse;
        } logcam;
        struct {
            float slope[3], offset[3], power[3];
            float saturation;
            float luma[3];
            int clamp;
            int inverse;
        } cdl;
        struct { int style; float params[14]; int nparams; } fixedfunc;
        struct { int off[8], n[8], rev[3], mode; } curve;
    } u;
    toc_lut1d lut1d;
    toc_lut3d lut3d;
    struct { const void *_Nullable t; int inverse, stage; } aces;
};
struct toc_op_list {
    toc_op *_Nullable ops;
    size_t count, cap;
    float **owned;
    size_t owned_count, owned_cap;
    toc_allocator alloc;
    int build_depth, build_files, build_steps;
};
#endif /* __SAFE_C__ */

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
const toc_node *_Nullable toc_node_map_get(const toc_node *_Nullable n, const char *_Nullable __null_terminated key);
const char *_Nullable __null_terminated toc_node_scalar(const toc_node *_Nullable n);
toc_aces2 *_Nullable toc_aces2_init(const toc_allocator *_Nullable a, float peak,
                                    const float *__counted_by(8) lim, int stage,
                                    int *bad);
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
toc_result toc_builtin_expand(toc_op_list *list, const char *style, int invert);
toc_result toc_lower_fixedfunc(toc_op_list *list, const toc_node *node, int invert);
toc_result toc_lower_grading_primary_values(toc_op_list *list, int lin, int video, int invert,
    const float bright[_Nonnull 4], const float contrast[_Nonnull 4],
    const float gamma[_Nonnull 4], const float offset[_Nonnull 4],
    const float expo[_Nonnull 4], const float lift[_Nonnull 4],
    const float gain[_Nonnull 4], float sat, float pivot, float black, float white,
    int has_pivot, int has_lo, int has_hi, float lo, float hi);

/* Push the ops of an exposure/contrast step (style 0 linear, 1 video, 2 log).
 * The CLF ExposureContrast node and the YAML transform share it. */
toc_result toc_push_exposure_contrast(toc_op_list *list, int style, float exposure,
                                      float contrast, float gamma, float pivot,
                                      float step, float gray, int invert);
/* Push a fixed-function op from a style id and its parameters (NULL or a short
 * list means the style's defaults). The CLF FixedFunction node uses this. */
toc_result toc_push_fixedfunc(toc_op_list *list, int id,
                              const float *_Nullable __counted_by_or_null(nv) vals,
                              size_t nv);
/* Style id of one of OpenColorIO's CTF fixed-function names ("RedMod03Fwd",
 * ...), or -1 when the name is not one of them. Case is ignored. */
int toc_ff_style_for_clf(const char *__counted_by(vn) name, size_t vn);
void toc_lut3d_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);
void toc_aces2_apply_pixel(const toc_op *op, float *__counted_by(ch) px, int ch);

void toc_sb_init(toc_sb *sb, const toc_allocator *a);
int toc_sb_putc(toc_sb *sb, char c);
int toc_sb_putn(toc_sb *sb, const char *__counted_by(n) s, size_t n);
void toc_sb_free(toc_sb *sb);

void toc_sc_free_clf_buf(const toc_allocator *a, char *_Owned _Nullable p);

/* CLF <Reference> reader hook and owning output buffer; strict types. */
#ifdef __SAFE_C__
typedef struct {
    char *_Owned _Nullable __counted_by_or_null(len) data;
    size_t len;
} toc_clf_file;
typedef toc_result (*toc_clf_reader)(void *_Nullable user,
    const char *__null_terminated name _Noescape, const toc_allocator *a,
    toc_clf_file *out);
toc_result toc_sc_clf_load_ref(toc_op_list *list,
    const char *__null_terminated name _Noescape, toc_clf_file *_Empties file,
    toc_clf_reader _Nullable reader, void *_Nullable user, int depth);
toc_result toc_clf_load_r(toc_op_list *list, const char *__counted_by(len) data, size_t len,
                          toc_clf_reader _Nullable reader, void *_Nullable user, int depth);
toc_result toc_load_lutfile_r(toc_op_list *list,
                              const char *_Nullable __null_terminated name _Noescape,
                              const char *_Nullable __counted_by_or_null(len) data,
                              size_t len, int invert, toc_clf_reader _Nullable reader,
                              void *_Nullable user, int depth);
#endif

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CONTRACTS_H_ */
