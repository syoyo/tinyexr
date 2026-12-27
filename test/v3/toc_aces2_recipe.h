/*
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOC_ACES2_RECIPE_H
#define TOC_ACES2_RECIPE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "toc_internal.h"

/* Shared CLF and config differential record, in Tocio.aces2Scalars order.
 * Hue-indexed tables are separate from these 38 initialization values. */
static void emit_aces2_recipe(FILE *out, const toc_op *op) {
    const toc_aces2 *t = (const toc_aces2 *)op->aces.t;
    const float scalars[] = {
        t->ts_n, t->ts_n_r, t->ts_g, t->ts_t_1, t->ts_c_t, t->ts_s_2,
        t->ts_u_2, t->ts_m_2, t->ts_fwd_limit, t->ts_inv_limit, t->ts_log_peak,
        t->cc_sat, t->cc_sat_thr, t->cc_compr, t->cc_scale, t->limit_J_max,
        t->model_gamma_inv, t->mid_J, t->focus_dist, t->lower_hull_gamma_inv
    };
    fputs("aces2", out);
    for (int i = 0; i < 38; ++i) {
        const float *v = i < 20 ? &scalars[i] :
                         i < 29 ? &t->out.rgb_to_cam[i-20] : &t->out.cone_to_aab[i-29];
        uint32_t bits;
        memcpy(&bits, v, sizeof bits);
        fprintf(out, " %08x", bits);
    }
    fprintf(out, " %d %d", op->aces.inverse, op->aces.stage);
}

#endif
