/*
 * tocio - audited adapters for the strict Safe C codegens (toc_codegen_c.c,
 * toc_codegen_glsl.c, toc_codegen_metal.c) over legacy declarations.
 *
 * The toc_sb string builder (toc_strbuf.c) and the toc_shader struct are
 * declared in legacy headers, so they carry no ownership contract. The cg_*
 * wrappers state it: the builder owns its buffer, string arguments are
 * borrowed for the call and none is freed or kept.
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

__unsafe static inline void cg_sb_init(toc_sb *sb, const toc_allocator *a) {
    toc_sb_init(sb, a);
}
__unsafe static inline void cg_sb_free(toc_sb *sb) { toc_sb_free(sb); }
__unsafe static inline int cg_sb_puts(toc_sb *sb, const char *__null_terminated s _Noescape) {
    return toc_sb_puts(sb, s);
}
__unsafe static inline int cg_sb_putc(toc_sb *sb, char c) { return toc_sb_putc(sb, c); }
__unsafe static inline int cg_sb_int(toc_sb *sb, long v) { return toc_sb_int(sb, v); }
__unsafe static inline int cg_sb_hexfloat(toc_sb *sb, float v) {
    return toc_sb_hexfloat(sb, v);
}
__unsafe static inline int cg_sb_decfloat(toc_sb *sb, float v) {
    return toc_sb_decfloat(sb, v);
}

/* ---- toc_shader (legacy struct; textures holds num_textures descriptors) -- */

/* Start an emit: zero *sh and set its allocator. */
__unsafe static inline void cg_shader_init(toc_shader *sh, const toc_allocator *a) {
    __unsafe {
        memset(__unsafe_forge_bidi_indexable(char *, (void *)sh, sizeof(*sh)), 0,
               sizeof(*sh));
    }
    sh->alloc = *a;
}

/* Grow sh->textures by one zeroed descriptor and return it; NULL (sh
 * unchanged) when out of memory. The new array holds num_textures + 1
 * descriptors (the forged spans are those sizes); the old one is freed. */
__unsafe static inline toc_texture_desc *_Nullable cg_shader_push_texture(toc_shader *sh) {
    size_t n = sh->num_textures, bytes;
    void *__single raw;
    if (toc_sc_mul_ovf(n + 1, sizeof(toc_texture_desc), &bytes)) return NULL;
    raw = toc_malloc(&sh->alloc, bytes);
    if (!raw) return NULL;
    __unsafe {
        char *nb = __unsafe_forge_bidi_indexable(char *, raw, bytes);
        if (sh->textures) {
            memcpy(nb, __unsafe_forge_bidi_indexable(const char *, (const void *)sh->textures,
                                                     n * sizeof(toc_texture_desc)),
                   n * sizeof(toc_texture_desc));
            toc_free(&sh->alloc, (void *)sh->textures);
        }
        memset(nb + n * sizeof(toc_texture_desc), 0, sizeof(toc_texture_desc));
        sh->textures = (toc_texture_desc *)raw;
        sh->num_textures = n + 1;
        toc_texture_desc *nt = __unsafe_forge_bidi_indexable(toc_texture_desc *, raw, bytes);
        return &nt[n];
    }
}

/* Finish an emit: move the builder's text into sh->source (0 when out of
 * memory). */
__unsafe static inline int cg_shader_take_source(toc_shader *sh, toc_sb *sb) {
    sh->source = toc_sb_take(sb, NULL);
    return sh->source != NULL;
}

/* Free what toc_emit_glsl / toc_emit_metal allocated into *sh. */
__unsafe static inline void cg_shader_release(toc_shader *sh) {
    toc_free(&sh->alloc, (void *)sh->source);
    toc_free(&sh->alloc, (void *)sh->textures);
    sh->source = NULL;
    sh->textures = NULL;
    sh->num_textures = 0;
}

/* The default allocator (static storage, never freed). */
__unsafe static inline const toc_allocator *_Static cg_default_allocator(void) {
    return toc_default_allocator();
}

/* Point a texture descriptor at its LUT op's samples (borrowed from the op
 * list, as toc_texture_desc.data documents). */
__unsafe static inline void cg_tex_borrow_lut(toc_texture_desc *d, const toc_op *op) {
    d->data = op->kind == TOC_OP_LUT1D ? op->lut1d.data : op->lut3d.data;
}

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_CODEGEN_SB_H_ */
