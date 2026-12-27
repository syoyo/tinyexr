/* ACES 2.0 parameter-blob helpers for the AOT-C and GLSL codegen
 * differential generators. The blob is built deterministically by
 * toc_aces2_init and serialized as 32-bit words (same layout as struct
 * toc_aces2 in toc_internal.h). */
#ifndef TOCIO_ACES2_CODEGEN_VEC_H
#define TOCIO_ACES2_CODEGEN_VEC_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tocio.h"
#include "toc_internal.h"
#include "toc_safec.h"

static const float ACES2_VEC_LIM[8] = {
    0.64f, 0.33f, 0.30f, 0.60f, 0.15f, 0.06f, 0.3127f, 0.3290f
};

static void emit_aces2_codegen_recipe(FILE *out, const char *prefix, size_t id,
                                      float peak, int inv, int stage) {
    toc_allocator a = *toc_default_allocator();
    int bad = 0;
    toc_aces2 *t = toc_aces2_init(&a, peak, ACES2_VEC_LIM, stage, &bad);
    size_t n = sizeof(toc_aces2) / 4, i;
    uint32_t *w = (uint32_t *)t;
    if (!t || bad) { fprintf(stderr, "aces2 blob init failed\n"); exit(1); }
    fprintf(out, "%s %zu aces2full %zu", prefix, id, n);
    for (i = 0; i < n; ++i) fprintf(out, " %08x", w[i]);
    fprintf(out, " %d %d\n", inv, stage);
    toc_sc_free_aces2(&a, t);
}

static toc_op_list *build_aces2_codegen_list(float peak, int inv, int stage) {
    toc_op_list *list = (toc_op_list *)calloc(1, sizeof(toc_op_list));
    int bad = 0;
    toc_aces2 *t;
    toc_op *op;
    if (!list) return NULL;
    list->alloc = *toc_default_allocator();
    t = toc_aces2_init(&list->alloc, peak, ACES2_VEC_LIM, stage, &bad);
    if (!t || bad || !toc_op_list_own(list, toc_sc_aces2_as_floats(t))) {
        if (t) toc_sc_free_aces2(&list->alloc, t);
        toc_op_list_free(list);
        return NULL;
    }
    op = toc_op_list_push(list, TOC_OP_ACES_OUTPUT);
    if (!op) { toc_op_list_free(list); return NULL; }
    op->aces.t = toc_sc_aces2_as_void(t);
    op->aces.inverse = inv;
    op->aces.stage = stage;
    return list;
}

#endif
