/*
 * tocio - wrappers for the strict Safe C codegens (toc_codegen_c.c,
 * toc_codegen_glsl.c, toc_codegen_metal.c) over the string builder and
 * shader struct.
 *
 * The builder/shader storage helpers live in the plain-C toc_platform.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_CODEGEN_SB_H_
#define TOCIO_CODEGEN_SB_H_

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_codegen.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

static inline void cg_sb_init(toc_sb *sb, const toc_allocator *a) {
    toc_sb_init(sb, a);
}
static inline void cg_sb_free(toc_sb *sb) { toc_sb_free(sb); }
int cg_sb_puts(toc_sb *sb, const char *__null_terminated s _Noescape);
static inline int cg_sb_putc(toc_sb *sb, char c) { return toc_sb_putc(sb, c); }
int cg_sb_int(toc_sb *sb, long v);
int cg_sb_hexfloat(toc_sb *sb, float v);
int cg_sb_decfloat(toc_sb *sb, float v);

/* ---- toc_shader (legacy struct; textures holds num_textures descriptors) -- */

/* Start an emit: zero *sh and set its allocator. */
void cg_shader_init(toc_shader *sh, const toc_allocator *a);

/* Grow sh->textures by one zeroed descriptor and return it; NULL (sh
 * unchanged) when out of memory. */
toc_texture_desc *_Nullable cg_shader_push_texture(toc_shader *sh);

/* Finish an emit: move the builder's text into sh->source (0 when out of
 * memory). */
int cg_shader_take_source(toc_shader *sh, toc_sb *sb);

/* Free what toc_emit_glsl / toc_emit_metal allocated into *sh. */
void cg_shader_release(toc_shader *sh);

/* The default allocator (static storage, never freed). */
static inline const toc_allocator *_Static cg_default_allocator(void) {
    return toc_default_allocator();
}

/* Point a texture descriptor at its LUT op's samples (borrowed from the op
 * list, as toc_texture_desc.data documents). */
void cg_tex_borrow_lut(toc_texture_desc *d, const toc_op *op);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CODEGEN_SB_H_ */
