/*
 * nanojpxl - Modular mode: MA tree, predictors, weighted predictor, channel
 * decoding and the single-channel palette.
 *
 * The tree, predictor and weighted-predictor functions are cut from jxldec
 * (MIT, see LICENSE); the stream decoding and palette follow the Lean model.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_internal.h"

static int32_t props_get_extra(const nj_pred_state *ps, uint32_t prop_extra);

static void pred_state_free(nj_ctx *ctx, nj_pred_state *ps) {
    (void)ctx;
    nj_memset(ps, 0, sizeof(*ps));
}

static void nj_dec_free(nj_dec *dec) { nj_memset(dec, 0, sizeof(*dec)); }

static void nj_ma_config_free(nj_ctx *ctx, nj_ma_config *ma) {
    (void)ctx;
    nj_memset(ma, 0, sizeof(*ma));
}

static const uint32_t nj_div_lookup[65] = {
    0u, 16777216u, 8388608u, 5592405u, 4194304u, 3355443u,
    2796202u, 2396745u, 2097152u, 1864135u, 1677721u, 1525201u,
    1398101u, 1290555u, 1198372u, 1118481u, 1048576u, 986895u,
    932067u, 883011u, 838860u, 798915u, 762600u, 729444u,
    699050u, 671088u, 645277u, 621378u, 599186u, 578524u,
    559240u, 541200u, 524288u, 508400u, 493447u, 479349u,
    466033u, 453438u, 441505u, 430185u, 419430u, 409200u,
    399457u, 390167u, 381300u, 372827u, 364722u, 356962u,
    349525u, 342392u, 335544u, 328965u, 322638u, 316551u,
    310689u, 305040u, 299593u, 294337u, 289262u, 284359u,
    279620u, 275036u, 270600u, 266305u, 262144u
};

static int ma_flat_grow(nj_ctx *ctx, nj_ma_flat **flat, uint32_t **bnode,
                        uint32_t *cap, uint32_t need) {
    uint32_t ncap = *cap ? *cap : 16;
    nj_ma_flat *nf;
    uint32_t *nb;

    if (need <= *cap) return 0;
    while (ncap < need) ncap *= 2;
    nf = (nj_ma_flat *)nj_realloc_array(ctx, *flat, *cap, ncap,
                                          sizeof(nj_ma_flat));
    if (!nf) return -1;
    *flat = nf;
    nb = (uint32_t *)nj_realloc_array(ctx, *bnode, *cap, ncap,
                                       sizeof(uint32_t));
    if (!nb) return -1;
    *bnode = nb;
    *cap = ncap;
    return 0;
}

static uint32_t ma_fold(const nj_ma_node *raw, uint32_t i, int fold,
                        int32_t channel, int32_t stream_idx) {
    if (!fold) return i;
    while (raw[i].property == 0 || raw[i].property == 1) {
        int32_t v = raw[i].property == 0 ? channel : stream_idx;
        i = raw[i].child + (v > raw[i].value ? 0u : 1u);
    }
    return i;
}

static int ma_flatten(nj_ctx *ctx, const nj_ma_node *raw,
                      uint32_t count, uint32_t root,
                      const nj_ma_leaf *leaves, int fold,
                      int32_t channel, int32_t stream_idx,
                      nj_ma_flat **out_flat, uint32_t *out_n) {
    nj_ma_flat *flat = NULL;
    uint32_t *bnode = NULL;
    uint32_t cap = 0, n = 0, fi;
    int rc = -1;

    if (ma_flat_grow(ctx, &flat, &bnode, &cap, 1) != 0) goto done;
    bnode[0] = ma_fold(raw, root, fold, channel, stream_idx);
    n = 1;

    for (fi = 0; fi < n; fi++) {
        uint32_t b = bnode[fi], base, side;

        if (raw[b].property < 0) {
            flat[fi].property = -1;
            flat[fi].u.leaf = leaves[raw[b].child];
            continue;
        }

        if (n > 4 * count + 4) {
            NJ_ERR(ctx, "modular: MA tree does not flatten");
            goto done;
        }
        if (ma_flat_grow(ctx, &flat, &bnode, &cap, n + 4) != 0) goto done;
        base = n;
        n += 4;
        flat[fi].property = raw[b].property;
        flat[fi].u.dec.split0 = raw[b].value;
        flat[fi].u.dec.child = base;

        for (side = 0; side < 2; side++) {
            uint32_t c = ma_fold(raw, raw[b].child + side, fold,
                                 channel, stream_idx);
            uint32_t slot = base + 2 * side;
            int32_t p, s;

            if (raw[c].property < 0) {
                p = 0;
                s = 0x7fffffff;
                bnode[slot] = c;
                bnode[slot + 1] = c;
            } else {
                p = raw[c].property;
                s = raw[c].value;
                bnode[slot] = ma_fold(raw, raw[c].child, fold,
                                      channel, stream_idx);
                bnode[slot + 1] = ma_fold(raw, raw[c].child + 1, fold,
                                          channel, stream_idx);
            }
            if (side == 0) {
                flat[fi].u.dec.prop1 = (int16_t)p;
                flat[fi].u.dec.split1 = s;
            } else {
                flat[fi].u.dec.prop2 = (int16_t)p;
                flat[fi].u.dec.split2 = s;
            }
        }
    }

    *out_flat = flat;
    *out_n = n;
    flat = NULL;
    rc = 0;

done:
    nj_free(ctx, bnode);
    nj_free(ctx, flat);
    return rc;
}

int nj_ma_config_read(nj_ctx *ctx, nj_br *br, nj_ma_config *ma,
                       size_t node_limit) {
    nj_dec tree_dec;
    nj_ma_node *raw = NULL;
    nj_ma_leaf *leaves = NULL;
    uint32_t cap = 0, count = 0;
    uint32_t lcap = 0;
    size_t nodes_left = 1;
    uint32_t ctx_count = 0;
    uint32_t *dq = NULL;
    uint32_t dq_head = 0, dq_tail = 0;
    int rc = -1;
    uint32_t i;

    nj_memset(ma, 0, sizeof(*ma));
    nj_memset(&tree_dec, 0, sizeof(tree_dec));

    if (nj_dec_init(ctx, &tree_dec, br, 6) != 0) return -1;
    nj_dec_begin(&tree_dec, br);

    while (nodes_left > 0) {
        uint32_t property;
        nj_ma_node node;

        if (count >= (1u << 26) || count > node_limit) {
            NJ_ERR(ctx, "modular: MA tree too large");
            goto done;
        }
        if (count == cap) {
            uint32_t ncap = cap ? cap * 2 : 16;
            nj_ma_node *nn = (nj_ma_node *)nj_realloc_array(
                ctx, raw, cap, ncap, sizeof(nj_ma_node));
            if (!nn) goto done;
            raw = nn;
            cap = ncap;
        }
        nodes_left--;

        nj_memset(&node, 0, sizeof(node));
        property = nj_dec_read(&tree_dec, br, 1);
        if (br->err || tree_dec.err) {
            NJ_ERR(ctx, "modular: truncated MA tree");
            goto done;
        }
        if (property > 256) {
            NJ_ERR(ctx, "modular: bad MA property %u", (unsigned)property);
            goto done;
        }
        if (property > 0) {
            node.property = (int32_t)(property - 1);
            node.value = nj_unpack_signed(nj_dec_read(&tree_dec, br, 0));
            nodes_left += 2;
        } else {
            uint32_t pred = nj_dec_read(&tree_dec, br, 2);
            uint32_t mul_log, mul_bits;
            nj_ma_leaf *leaf;
            if (pred > NJ_PRED_AVG_ALL) {
                NJ_ERR(ctx, "modular: bad predictor %u", (unsigned)pred);
                goto done;
            }
            if (ctx_count == lcap) {
                uint32_t ncap = lcap ? lcap * 2 : 16;
                nj_ma_leaf *nl = (nj_ma_leaf *)nj_realloc_array(
                    ctx, leaves, lcap, ncap, sizeof(nj_ma_leaf));
                if (!nl) goto done;
                leaves = nl;
                lcap = ncap;
            }

            leaf = &leaves[ctx_count];
            leaf->predictor = (uint8_t)pred;
            leaf->cluster = 0;
            leaf->offset = nj_unpack_signed(nj_dec_read(&tree_dec, br, 3));
            mul_log = nj_dec_read(&tree_dec, br, 4);
            if (mul_log > 30) {
                NJ_ERR(ctx, "modular: bad MA multiplier");
                goto done;
            }
            mul_bits = nj_dec_read(&tree_dec, br, 5);
            if (mul_bits > (1u << (31 - mul_log)) - 2) {
                NJ_ERR(ctx, "modular: bad MA multiplier bits");
                goto done;
            }
            leaf->multiplier = (mul_bits + 1) << mul_log;
            node.property = -1;
            node.child = ctx_count;
            ctx_count++;
        }
        raw[count++] = node;
    }
    if (nj_dec_finalize(&tree_dec) != 0) {
        NJ_ERR(ctx, "modular: bad MA tree ANS final state (state=0x%x)",
                (unsigned)tree_dec.state);
        goto done;
    }
    nj_dec_free(&tree_dec);
    nj_memset(&tree_dec, 0, sizeof(tree_dec));

    if (nj_dec_init(ctx, &ma->dec, br, ctx_count) != 0) goto done;

    if (ctx_count > ma->dec.num_dist) {
        NJ_ERR(ctx, "modular: MA leaf context out of range");
        goto done;
    }
    for (i = 0; i < ctx_count; i++) leaves[i].cluster = ma->dec.clusters[i];

    dq = (uint32_t *)nj_calloc(ctx, count + 2, sizeof(uint32_t));
    if (!dq) goto done;
    for (i = count; i > 0; i--) {
        uint32_t idx = i - 1;
        if (raw[idx].property >= 0) {
            uint32_t right, left;
            if (dq_tail - dq_head < 2) {
                NJ_ERR(ctx, "modular: malformed MA tree");
                goto done;
            }
            right = dq[dq_head++];
            left = dq[dq_head++];

            if (right != left + 1) {
                NJ_ERR(ctx, "modular: malformed MA tree (split children)");
                goto done;
            }
            raw[idx].child = left;
        }
        dq[dq_tail++] = idx;
    }
    if (dq_tail - dq_head != 1) {
        NJ_ERR(ctx, "modular: malformed MA tree (%u roots)",
                (unsigned)(dq_tail - dq_head));
        goto done;
    }

    for (i = 0; i < count; i++) {
        if (raw[i].property < 0) continue;
        if (raw[i].child <= i || raw[i].child + 1 >= count) {
            NJ_ERR(ctx, "modular: MA tree has a cycle at node %u",
                    (unsigned)i);
            goto done;
        }
    }
    if (ma_flatten(ctx, raw, count, dq[dq_head], leaves, 0, 0, 0,
                   &ma->flat, &ma->nflat) != 0)
        goto done;

    ma->raw = raw;
    ma->nraw = count;
    ma->root = dq[dq_head];
    ma->leaves = leaves;
    raw = NULL;
    leaves = NULL;
    ma->valid = 1;
    rc = 0;

done:
    nj_free(ctx, dq);
    nj_free(ctx, raw);
    nj_free(ctx, leaves);
    nj_dec_free(&tree_dec);
    if (rc != 0) nj_ma_config_free(ctx, ma);
    return rc;
}

static const nj_ma_leaf *ma_get_leaf(const nj_ma_config *ma,
                                      const nj_pred_state *ps,
                                      const nj_props *pr) {
    const nj_ma_flat *flat = ma->flat;
    const nj_ma_flat *f = flat;
    while (f->property >= 0) {
        int32_t prop0 = f->property;
        int32_t prop1 = f->u.dec.prop1;
        int32_t prop2 = f->u.dec.prop2;
        int32_t v0, v1, v2;
        uint32_t p0, off0, off1;

        v0 = prop0 < 16 ? pr->cache[prop0]
                        : props_get_extra(ps, (uint32_t)prop0 - 16);
        v1 = prop1 < 16 ? pr->cache[prop1]
                        : props_get_extra(ps, (uint32_t)prop1 - 16);
        v2 = prop2 < 16 ? pr->cache[prop2]
                        : props_get_extra(ps, (uint32_t)prop2 - 16);
        p0 = v0 <= f->u.dec.split0;
        off0 = v1 <= f->u.dec.split1;
        off1 = 2u | (uint32_t)(v2 <= f->u.dec.split2);
        f = &flat[f->u.dec.child + (p0 ? off1 : off0)];
    }
    return &f->u.leaf;
}

static int pred_state_reset(nj_ctx *ctx, nj_pred_state *ps, uint32_t width,
                            int need_neighbor_rows,
                            const nj_wp_header *wp,
                            const nj_mchan **prev_chans, uint32_t nprev) {
    pred_state_free(ctx, ps);

    ps->width = width;
    if (need_neighbor_rows) {
        ps->prev_row =
            (int32_t *)nj_calloc(ctx, width ? width : 1, sizeof(int32_t));
        ps->curr_row =
            (int32_t *)nj_calloc(ctx, width ? width : 1, sizeof(int32_t));
        if (!ps->prev_row || !ps->curr_row) return -1;
    }
    ps->prev_chans = prev_chans;
    ps->nprev = nprev;
    if (wp) {
        ps->use_sc = 1;
        ps->sc.width = width;
        ps->sc.wp = *wp;
        ps->sc.default_wp =
            wp->p1 == 16 && wp->p2 == 10 &&
            wp->p3a == 7 && wp->p3b == 7 && wp->p3c == 7 &&
            wp->p3d == 0 && wp->p3e == 0 &&
            wp->w0 == 13 && wp->w1 == 12 &&
            wp->w2 == 12 && wp->w3 == 12;
        ps->sc.true_err_row =
            (int32_t *)nj_calloc(ctx, width ? width : 1, sizeof(int32_t));
        ps->sc.subpred_err_row =
            (uint32_t *)nj_calloc(ctx, (size_t)(width ? width : 1) * 4,
                                   sizeof(uint32_t));
        if (!ps->sc.true_err_row || !ps->sc.subpred_err_row) return -1;
    }
    return 0;
}

static int32_t pred_nn(const nj_pred_state *ps) {
    return ps->x < ps->curr_len ? ps->curr_row[ps->x] : ps->n;
}

static int32_t pred_ne(const nj_pred_state *ps) {
    if (ps->prev_len == 0 || ps->x + 1 >= ps->width) return ps->n;
    return ps->prev_row[ps->x + 1];
}

static int32_t pred_nee(const nj_pred_state *ps) {
    if (ps->prev_len == 0 || ps->x + 2 >= ps->width) return pred_ne(ps);
    return ps->prev_row[ps->x + 2];
}

static int32_t pred_ww(const nj_pred_state *ps) {
    if (ps->x >= 2) return ps->curr_row[ps->x - 2];
    return ps->w;
}

static NJ_INLINE_HINT uint32_t sc_weight_one(uint32_t err_sum, uint32_t wn,
                                              const uint32_t *dl) {
    if (err_sum <= 62)
        return 4 + wn * dl[err_sum + 1];
    uint64_t v = ((uint64_t)err_sum + 1) >> 5;
    uint32_t shift = v > 1 ? nj_floor_log2_u64(v) : 0;
    uint32_t idx = (err_sum >> shift) + 1;
    if (idx > 64) idx = 64;
    return 4 + ((wn * dl[idx]) >> shift);
}

static NJ_INLINE_HINT void sc_predict(const nj_sc_pred *sc, int32_t n, int32_t nw, int32_t ne,
                       int32_t w, int32_t nn, nj_sc_result *out) {
    const uint32_t *dl = nj_div_lookup;
    int64_t te_w = sc->true_err_w, te_nw = sc->true_err_nw;
    int64_t te_n = sc->true_err_n, te_ne = sc->true_err_ne;
    int64_t n3, nw3, ne3, w3, nn3;

    uint32_t es0, es1, es2, es3;
    uint32_t wt0, wt1, wt2, wt3;
    uint32_t sum_weights;
    int log_weight = 0;
    int64_t s;

    int64_t sp0, sp1, sp2, sp3, pred;

    if ((te_w | te_n | te_nw | te_ne) == 0 && n == w && nw == w && ne == w &&
        (sc->default_wp || nn == n)) {
        w3 = (int64_t)w * 8;
        out->subpred[0] = w3;
        out->subpred[1] = w3;
        out->subpred[2] = w3;
        out->subpred[3] = w3;
        out->prediction = w3;
        out->max_error = 0;
        return;
    }

    es0 = sc->subpred_err_nw_ww[0] + sc->subpred_err_n_w[0] + sc->subpred_err_ne[0];
    es1 = sc->subpred_err_nw_ww[1] + sc->subpred_err_n_w[1] + sc->subpred_err_ne[1];
    es2 = sc->subpred_err_nw_ww[2] + sc->subpred_err_n_w[2] + sc->subpred_err_ne[2];
    es3 = sc->subpred_err_nw_ww[3] + sc->subpred_err_n_w[3] + sc->subpred_err_ne[3];

#define NJ_SC_WEIGHT(es, wn) (                                                   sc_weight_one((es), (wn), dl))

    if (sc->default_wp) {
        wt0 = NJ_SC_WEIGHT(es0, 13);
        wt1 = NJ_SC_WEIGHT(es1, 12);
        wt2 = NJ_SC_WEIGHT(es2, 12);
        wt3 = NJ_SC_WEIGHT(es3, 12);
    } else {
        wt0 = NJ_SC_WEIGHT(es0, sc->wp.w0);
        wt1 = NJ_SC_WEIGHT(es1, sc->wp.w1);
        wt2 = NJ_SC_WEIGHT(es2, sc->wp.w2);
        wt3 = NJ_SC_WEIGHT(es3, sc->wp.w3);
    }
#undef NJ_SC_WEIGHT

    sum_weights = wt0 + wt1 + wt2 + wt3;
    {
        uint32_t v = sum_weights >> 4;
        if (v > 1) log_weight = (int)nj_floor_log2_u64(v);
    }
    wt0 >>= log_weight; wt1 >>= log_weight;
    wt2 >>= log_weight; wt3 >>= log_weight;
    sum_weights = wt0 + wt1 + wt2 + wt3;

    n3 = (int64_t)n * 8;
    nw3 = (int64_t)nw * 8;
    ne3 = (int64_t)ne * 8;
    w3 = (int64_t)w * 8;
    nn3 = (int64_t)nn * 8;
    sp0 = w3 + ne3 - n3;
    if (sc->default_wp) {
        sp1 = n3 - (((te_w + te_n + te_ne) * 16) >> 5);
        sp2 = w3 - (((te_w + te_n + te_nw) * 10) >> 5);
        sp3 = n3 - (((te_nw + te_n + te_ne) * 7) >> 5);
    } else {
        sp1 = n3 - (((te_w + te_n + te_ne) * (int64_t)sc->wp.p1) >> 5);
        sp2 = w3 - (((te_w + te_n + te_nw) * (int64_t)sc->wp.p2) >> 5);
        sp3 = n3 - ((te_nw * (int64_t)sc->wp.p3a +
                     te_n * (int64_t)sc->wp.p3b +
                     te_ne * (int64_t)sc->wp.p3c +
                     (nn3 - n3) * (int64_t)sc->wp.p3d +
                     (nw3 - w3) * (int64_t)sc->wp.p3e) >> 5);
    }

    s = ((int64_t)sum_weights >> 1) - 1;
    s += sp0 * (int64_t)wt0;
    s += sp1 * (int64_t)wt1;
    s += sp2 * (int64_t)wt2;
    s += sp3 * (int64_t)wt3;
    pred = (s * (int64_t)dl[sum_weights > 64 ? 64 : sum_weights]) >> 24;

    if (((te_n ^ te_w) | (te_n ^ te_nw)) <= 0) {
        int64_t lo = n3 < w3 ? n3 : w3;
        int64_t hi = n3 > w3 ? n3 : w3;
        if (ne3 < lo) lo = ne3;
        if (ne3 > hi) hi = ne3;
        if (pred < lo) pred = lo;
        if (pred > hi) pred = hi;
    }

    out->subpred[0] = sp0;
    out->subpred[1] = sp1;
    out->subpred[2] = sp2;
    out->subpred[3] = sp3;
    out->prediction = pred;

    {
        int64_t max_error = te_w;
        int64_t a = te_n < 0 ? -te_n : te_n;
        int64_t b = max_error < 0 ? -max_error : max_error;
        if (a > b) max_error = te_n;
        a = te_nw < 0 ? -te_nw : te_nw;
        b = max_error < 0 ? -max_error : max_error;
        if (a > b) max_error = te_nw;
        a = te_ne < 0 ? -te_ne : te_ne;
        b = max_error < 0 ? -max_error : max_error;
        if (a > b) max_error = te_ne;
        out->max_error = (int32_t)max_error;
    }
}

static NJ_INLINE_HINT void sc_record(nj_sc_pred *sc, const nj_sc_result *pred, int32_t sample) {
    int64_t s = (int64_t)sample * 8;
    int64_t true_err = pred->prediction - s;
    uint32_t subpred_err[4];
    uint32_t x = sc->x;
    uint32_t next_x = x + 1;
    uint32_t *subpred_row = sc->subpred_err_row + (size_t)x * 4;
    int i;

    for (i = 0; i < 4; i++) {
        int64_t d = pred->subpred[i] - s;
        if (d < 0) d = -d;
        subpred_err[i] = (uint32_t)((d + 3) >> 3);
    }
    sc->true_err_row[x] = (int32_t)true_err;
    for (i = 0; i < 4; i++) subpred_row[i] = subpred_err[i];
    sc->x = next_x;

    if (next_x >= sc->width) {
        sc->y++;
        sc->x = 0;
        sc->true_err_w = 0;
        sc->true_err_n = sc->true_err_row[0];
        sc->true_err_nw = sc->true_err_n;
        for (i = 0; i < 4; i++) {
            sc->subpred_err_n_w[i] = sc->subpred_err_row[i];
            sc->subpred_err_nw_ww[i] = sc->subpred_err_n_w[i];
        }
        if (sc->width <= 1) {
            sc->true_err_ne = sc->true_err_n;
            for (i = 0; i < 4; i++) sc->subpred_err_ne[i] = sc->subpred_err_n_w[i];
        } else {
            sc->true_err_ne = sc->true_err_row[1];
            for (i = 0; i < 4; i++) sc->subpred_err_ne[i] = sc->subpred_err_row[4 + i];
        }
    } else {
        sc->true_err_w = (int32_t)true_err;
        sc->true_err_nw = sc->true_err_n;
        sc->true_err_n = sc->true_err_ne;
        for (i = 0; i < 4; i++) {
            sc->subpred_err_nw_ww[i] = sc->subpred_err_n_w[i];
            sc->subpred_err_n_w[i] = sc->subpred_err_ne[i];
            sc->subpred_err_n_w[i] += subpred_err[i];
        }
        if (next_x + 1 >= sc->width) {
            sc->true_err_ne = sc->true_err_n;
            for (i = 0; i < 4; i++) sc->subpred_err_ne[i] = sc->subpred_err_n_w[i];
        } else if (sc->y != 0) {
            sc->true_err_ne = sc->true_err_row[next_x + 1];
            for (i = 0; i < 4; i++)
                sc->subpred_err_ne[i] =
                    sc->subpred_err_row[(size_t)(next_x + 1) * 4 + i];
        }
    }
}

static int32_t chan_get(const nj_mchan *c, uint32_t x, uint32_t y) {
    return c->data[(size_t)y * c->stride + x];
}

static void props_compute(const nj_pred_state *ps, nj_props *pr,
                          int32_t channel, int32_t stream_idx) {
    int32_t w_nw = (int32_t)((uint32_t)ps->w - (uint32_t)ps->nw);
    if (ps->use_sc) {
        sc_predict(&ps->sc, ps->n, ps->nw, pred_ne(ps), ps->w, pred_nn(ps),
                   &pr->sc);
        pr->has_sc = 1;
    } else {
        pr->has_sc = 0;
        pr->sc.prediction = 0;
        pr->sc.max_error = 0;
    }

    pr->cache[0] = channel;
    pr->cache[1] = stream_idx;
    pr->cache[2] = (int32_t)ps->y;
    pr->cache[3] = (int32_t)ps->x;
    pr->cache[4] = (int32_t)(ps->n < 0 ? 0u - (uint32_t)ps->n : (uint32_t)ps->n);
    pr->cache[5] = (int32_t)(ps->w < 0 ? 0u - (uint32_t)ps->w : (uint32_t)ps->w);
    pr->cache[6] = ps->n;
    pr->cache[7] = ps->w;
    pr->cache[8] = (int32_t)((uint32_t)ps->w - (uint32_t)ps->prev_grad);
    pr->cache[9] = (int32_t)((uint32_t)w_nw + (uint32_t)ps->n);
    pr->cache[10] = w_nw;
    pr->cache[11] = (int32_t)((uint32_t)ps->nw - (uint32_t)ps->n);
    pr->cache[12] = (int32_t)((uint32_t)ps->n - (uint32_t)pred_ne(ps));
    pr->cache[13] = (int32_t)((uint32_t)ps->n - (uint32_t)pred_nn(ps));
    pr->cache[14] = (int32_t)((uint32_t)ps->w - (uint32_t)pred_ww(ps));
    pr->cache[15] = pr->sc.max_error;
}

static int32_t props_get_extra(const nj_pred_state *ps, uint32_t prop_extra) {
    uint32_t idx = prop_extra / 4;
    uint32_t sub = prop_extra % 4;
    const nj_mchan *ch;
    uint32_t x = ps->x, y = ps->y;
    int32_t c, g;

    if (idx >= ps->nprev) return 0;
    ch = ps->prev_chans[idx];
    if (x >= ch->w || y >= ch->h) return 0;
    c = chan_get(ch, x, y);
    if (sub == 0) return (int32_t)(c < 0 ? 0u - (uint32_t)c : (uint32_t)c);
    if (sub == 1) return c;

    if (x == 0 && y == 0) g = 0;
    else if (x == 0) g = chan_get(ch, 0, y - 1);
    else if (y == 0) g = chan_get(ch, x - 1, 0);
    else {
        int32_t nw = chan_get(ch, x - 1, y - 1);
        int32_t n = chan_get(ch, x, y - 1);
        int32_t w = chan_get(ch, x - 1, y);
        g = nj_gradient(n, w, nw);
    }
    if (sub == 2) {
        int64_t d = (int64_t)c - g;
        return (int32_t)(d < 0 ? -d : d);
    }
    return (int32_t)((uint32_t)c - (uint32_t)g);
}

static int32_t predict_sample(const nj_pred_state *ps, const nj_props *pr,
                              uint8_t predictor) {
    switch (predictor) {
        case NJ_PRED_ZERO: return 0;
        case NJ_PRED_WEST: return ps->w;
        case NJ_PRED_NORTH: return ps->n;
        case NJ_PRED_AVG_W_N:
            return (int32_t)(((int64_t)ps->w + ps->n) / 2);
        case NJ_PRED_SELECT: {
            int32_t n = ps->n, w = ps->w, nw = ps->nw;
            uint64_t dn = (uint64_t)(n > nw ? (int64_t)n - nw : (int64_t)nw - n);
            uint64_t dw = (uint64_t)(w > nw ? (int64_t)w - nw : (int64_t)nw - w);
            return dn < dw ? w : n;
        }
        case NJ_PRED_GRADIENT: return nj_gradient(ps->n, ps->w, ps->nw);
        case NJ_PRED_SELF_CORRECTING:
            return (int32_t)((pr->sc.prediction + 3) >> 3);
        case NJ_PRED_NORTH_EAST: return pred_ne(ps);
        case NJ_PRED_NORTH_WEST: return ps->nw;
        case NJ_PRED_WEST_WEST: return pred_ww(ps);
        case NJ_PRED_AVG_W_NW:
            return (int32_t)(((int64_t)ps->w + ps->nw) / 2);
        case NJ_PRED_AVG_N_NW:
            return (int32_t)(((int64_t)ps->n + ps->nw) / 2);
        case NJ_PRED_AVG_N_NE:
            return (int32_t)(((int64_t)ps->n + pred_ne(ps)) / 2);
        default: {
            int64_t n = ps->n, w = ps->w;
            int64_t nn = pred_nn(ps), ww = pred_ww(ps);
            int64_t nee = pred_nee(ps), ne = pred_ne(ps);
            return (int32_t)((6 * n - 2 * nn + 7 * w + ww + nee + 3 * ne + 8) / 16);
        }
    }
}

static void pred_record(nj_pred_state *ps, const nj_props *pr, int32_t sample) {
    if (ps->use_sc && pr->has_sc) sc_record(&ps->sc, &pr->sc, sample);

    ps->curr_row[ps->x] = sample;
    if (ps->x >= ps->curr_len) ps->curr_len = ps->x + 1;
    ps->x++;

    if (ps->x >= ps->width) {
        int32_t *tmp = ps->prev_row;
        uint32_t tlen = ps->prev_len;
        ps->y++;
        ps->x = 0;
        ps->prev_row = ps->curr_row;
        ps->prev_len = ps->curr_len;
        ps->curr_row = tmp;
        ps->curr_len = tlen;
        ps->prev_grad = 0;
        ps->n = ps->prev_row[0];
        ps->w = ps->n;
        ps->nw = ps->n;
    } else {
        ps->prev_grad = pr->cache[9];
        ps->w = sample;
        if (ps->prev_len == 0) {
            ps->nw = sample;
            ps->n = sample;
        } else {
            ps->nw = ps->n;
            ps->n = ps->prev_row[ps->x];
        }
    }
}

static void wp_header_read(nj_br *br, nj_wp_header *wp) {
    wp->p1 = 16; wp->p2 = 10;
    wp->p3a = 7; wp->p3b = 7; wp->p3c = 7; wp->p3d = 0; wp->p3e = 0;
    wp->w0 = 13; wp->w1 = 12; wp->w2 = 12; wp->w3 = 12;
    if (nj_br_bool(br)) return;
    wp->p1 = nj_br_read(br, 5);
    wp->p2 = nj_br_read(br, 5);
    wp->p3a = nj_br_read(br, 5);
    wp->p3b = nj_br_read(br, 5);
    wp->p3c = nj_br_read(br, 5);
    wp->p3d = nj_br_read(br, 5);
    wp->p3e = nj_br_read(br, 5);
    wp->w0 = nj_br_read(br, 4);
    wp->w1 = nj_br_read(br, 4);
    wp->w2 = nj_br_read(br, 4);
    wp->w3 = nj_br_read(br, 4);
}

/* ---- stream header ---- */
static nanojpxl_result status(const nj_ctx *ctx) {
    return ctx->out_of_memory ? NANOJPXL_ERROR_WORKSPACE
                              : NANOJPXL_ERROR_CORRUPT;
}

static nanojpxl_result read_header(nj_br *br, nj_header *h) {
    uint32_t i;
    h->use_global_tree = nj_br_bool(br);
    wp_header_read(br, &h->wp);
    h->ntransforms = nj_br_u32(br, 0, 0, 1, 0, 2, 4, 18, 8);
    if (h->ntransforms > NJ_MAX_TRANSFORMS) return NANOJPXL_ERROR_UNSUPPORTED;
    for (i = 0; i < h->ntransforms; ++i) {
        nj_palette *p = &h->transforms[i];
        if (nj_br_read(br, 2) != 1) return NANOJPXL_ERROR_UNSUPPORTED;
        if (nj_br_u32(br, 0, 3, 8, 6, 72, 10, 1096, 13) != 0 ||
            nj_br_u32(br, 1, 0, 3, 0, 4, 0, 1, 13) != 1)
            return NANOJPXL_ERROR_UNSUPPORTED;
        p->colours = nj_br_u32(br, 0, 8, 256, 10, 1280, 12, 5376, 16);
        p->deltas = nj_br_u32(br, 0, 0, 1, 8, 257, 10, 1281, 16);
        p->predictor = nj_br_read(br, 4);
        if (p->predictor > NJ_PRED_AVG_ALL) return NANOJPXL_ERROR_CORRUPT;
    }
    return br->err ? NANOJPXL_ERROR_CORRUPT : NANOJPXL_OK;
}

nanojpxl_result nj_stream_setup(nj_ctx *ctx, nj_br *br, nj_ma_config *global,
                                nj_ma_config *local, nj_header *h,
                                nj_channels *cl, nj_ma_config **tree) {
    nanojpxl_result r = read_header(br, h);
    uint64_t samples = 0;
    uint32_t i, k;
    if (r != NANOJPXL_OK) return r;
    for (i = 0; i < h->ntransforms; ++i) {
        uint32_t size = h->transforms[i].colours + h->transforms[i].deltas;
        nj_mchan t;
        if (size > (1u << 17)) return NANOJPXL_ERROR_UNSUPPORTED;
        for (k = cl->n; k > 0; --k) {
            cl->chans[k] = cl->chans[k - 1];
            cl->is_table[k] = cl->is_table[k - 1];
        }
        nj_memset(&t, 0, sizeof(t));
        t.w = size;
        t.h = 1;
        t.stride = size;
        t.data = (int32_t *)nj_calloc(ctx, size ? size : 1u, sizeof(int32_t));
        if (!t.data) return NANOJPXL_ERROR_WORKSPACE;
        cl->chans[0] = t;
        cl->is_table[0] = 1;
        cl->n++;
    }
    if (h->use_global_tree) {
        if (!global || !global->valid) return NANOJPXL_ERROR_CORRUPT;
        *tree = global;
        return NANOJPXL_OK;
    }
    for (i = 0; i < cl->n; ++i)
        samples += (uint64_t)cl->chans[i].w * cl->chans[i].h;
    if (nj_ma_config_read(ctx, br, local,
                          (size_t)NJ_MIN(1024 + samples,
                                         (uint64_t)1 << 20)) != 0)
        return status(ctx);
    *tree = local;
    return NANOJPXL_OK;
}

nanojpxl_result nj_decode_plain(nj_ctx *ctx, nj_br *br, nj_ma_config *global,
                                uint32_t stream, nj_mchan *chans, uint32_t n) {
    nj_header h;
    nj_ma_config local, *tree = global;
    uint64_t samples = 0;
    uint32_t i;
    nanojpxl_result r;
    if (n > NJ_MAX_TRANSFORMS + 1u) return NANOJPXL_ERROR_UNSUPPORTED;
    for (i = 0; i < n; ++i)
        samples += (uint64_t)chans[i].w * chans[i].h;
    if (samples == 0) return NANOJPXL_OK; /* nothing is coded */
    r = read_header(br, &h);
    if (r != NANOJPXL_OK) return r;
    if (h.ntransforms) return NANOJPXL_ERROR_UNSUPPORTED;
    if (h.use_global_tree) {
        if (!global || !global->valid) return NANOJPXL_ERROR_CORRUPT;
    } else {
        nj_memset(&local, 0, sizeof(local));
        if (nj_ma_config_read(ctx, br, &local,
                              (size_t)NJ_MIN(1024 + samples,
                                             (uint64_t)1 << 20)) != 0)
            return status(ctx);
        tree = &local;
    }
    return nj_decode_channels(ctx, br, tree, &h.wp, stream, chans, n);
}

/* ---- channel decoding ---- */
static int uses_weighted(const nj_ma_config *ma) {
    uint32_t i;
    for (i = 0; i < ma->nraw; ++i) {
        const nj_ma_node *n = &ma->raw[i];
        if (n->property == 15) return 1;
        if (n->property < 0 &&
            ma->leaves[n->child].predictor == NJ_PRED_SELF_CORRECTING)
            return 1;
    }
    return 0;
}

/* Does the tree look at anything but the channel, the stream and the weighted
 * predictor's error? If not, the other properties need not be computed. */
static int uses_neighbour_properties(const nj_ma_config *ma) {
    uint32_t i;
    for (i = 0; i < ma->nraw; ++i) {
        const int32_t p = ma->raw[i].property;
        if (p >= 0 && p != 0 && p != 1 && p != 15) return 1;
    }
    return 0;
}

/* ---- libjxl's gradient lookup ----
 *
 * When, for a channel and stream, every remaining split is on property 9
 * (W + N - NW, values within +-8192) and every leaf is a plain gradient leaf,
 * libjxl looks the context up from the property computed in 64 bits and
 * clamped, not wrapped to 32 bits like everywhere else. Sample differences
 * only overflow with 32-bit floats. Returns 1, 0 or -1 (no workspace). */
static int ma_gradient_lookup(nj_ctx *ctx, const nj_ma_config *ma,
                              int32_t channel, int32_t stream) {
    const size_t mark = ctx->used;
    uint8_t *reach = (uint8_t *)nj_calloc(ctx, ma->nraw ? ma->nraw : 1, 1);
    uint32_t i;
    int ok = 1;
    if (!reach) return -1;
    if (ma->root < ma->nraw) reach[ma->root] = 1;
    for (i = ma->root; ok && i < ma->nraw; ++i) { /* children come later */
        const nj_ma_node *n = &ma->raw[i];
        if (!reach[i]) continue;
        if (n->property < 0) {
            const nj_ma_leaf *l = &ma->leaves[n->child];
            ok = l->predictor == NJ_PRED_GRADIENT && l->offset == 0 &&
                 l->multiplier == 1;
        } else if (n->property < 2) {
            const int32_t v = n->property == 0 ? channel : stream;
            reach[n->child + (v > n->value ? 0u : 1u)] = 1;
        } else {
            ok = n->property == 9 && n->value >= -8193 && n->value <= 8190;
            reach[n->child] = reach[n->child + 1u] = 1;
        }
    }
    nj_release(ctx, mark);
    return ok;
}

static NJ_INLINE_HINT int32_t saturated_gradient(int32_t n, int32_t w,
                                                 int32_t nw) {
    const int64_t v = (int64_t)n + w - nw;
    return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v;
}

/* ---- weighted-predictor fast path ----
 *
 * libjxl uses ANS, no LZ77 and only the gradient and weighted predictors from
 * effort 3 up. Such channels need no predictor state beyond the rows. When the
 * tree also splits only on the channel, the stream and the weighted
 * predictor's error (efforts 3 and 4), it is a table from the error to a leaf;
 * otherwise (higher efforts) it is walked with the properties filled in. */

#define WP_MAX_RANGE (1 << 15)

/* NJ_NO_FAST_PATHS leaves only the generic loop, as the reference that
 * test/fuzz_diff.c compares the fast paths with. */
#ifdef NJ_NO_FAST_PATHS
#define NJ_FAST_PATHS 0
#else
#define NJ_FAST_PATHS 1
#endif

typedef struct {
    int32_t lo, hi; /* errors outside behave like the nearest end */
} wp_range;

static int wp_fast_range(const nj_ma_config *ma, wp_range *r) {
    int32_t lo = 0, hi = 0;
    uint32_t i;
    int seen = 0;
    if (ma->nraw == 0 || ma->nraw > 0xffffu) return 0;
    for (i = 0; i < ma->nraw; ++i) {
        const nj_ma_node *n = &ma->raw[i];
        if (n->property < 0) {
            const uint8_t p = ma->leaves[n->child].predictor;
            if (p != NJ_PRED_GRADIENT && p != NJ_PRED_SELF_CORRECTING)
                return 0;
        } else if (n->property == 15) {
            if (n->value < -WP_MAX_RANGE || n->value > WP_MAX_RANGE) return 0;
            if (!seen || n->value < lo) lo = n->value;
            if (!seen || n->value + 1 > hi) hi = n->value + 1;
            seen = 1;
        } else if (n->property != 0 && n->property != 1) {
            return 0;
        }
    }
    r->lo = lo;
    r->hi = hi;
    return hi - lo < WP_MAX_RANGE;
}

typedef struct {
    uint32_t node;
    int32_t lo, hi;
} wp_item;

/* lut[e - r.lo] = node index of the leaf for error e. */
static void wp_fill(const nj_ma_config *ma, wp_range r, int32_t channel,
                    int32_t stream, wp_item *stack, uint16_t *lut) {
    uint32_t top = 0;
    stack[top].node = ma->root;
    stack[top].lo = r.lo;
    stack[top].hi = r.hi;
    ++top;
    while (top) {
        const wp_item it = stack[--top];
        const nj_ma_node *n = &ma->raw[it.node];
        int32_t e;
        if (n->property < 0) {
            for (e = it.lo; e <= it.hi; ++e)
                lut[e - r.lo] = (uint16_t)it.node;
        } else if (n->property != 15) {
            const int32_t v = n->property == 0 ? channel : stream;
            stack[top].node = n->child + (v > n->value ? 0u : 1u);
            stack[top].lo = it.lo;
            stack[top].hi = it.hi;
            ++top;
        } else {
            /* above the split: child; the rest: child + 1 */
            if (it.hi > n->value) {
                stack[top].node = n->child;
                stack[top].lo = it.lo > n->value ? it.lo : n->value + 1;
                stack[top].hi = it.hi;
                ++top;
            }
            if (it.lo <= n->value) {
                stack[top].node = n->child + 1u;
                stack[top].lo = it.lo;
                stack[top].hi = it.hi < n->value ? it.hi : n->value;
                ++top;
            }
        }
    }
}

/* Gradient and weighted predictors only, and no properties of other
 * channels. */
static int wp_fast_tree(const nj_ma_config *ma) {
    uint32_t i;
    for (i = 0; i < ma->nraw; ++i) {
        const nj_ma_node *n = &ma->raw[i];
        if (n->property >= 16) return 0;
        if (n->property < 0) {
            const uint8_t p = ma->leaves[n->child].predictor;
            if (p != NJ_PRED_GRADIENT && p != NJ_PRED_SELF_CORRECTING)
                return 0;
        }
    }
    return 1;
}

static uint32_t magnitude(int32_t v) {
    return v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
}

/* `lut` selects the table form; NULL walks the tree. Always inlined, so each
 * call site gets its own loop. */
static NJ_INLINE_HINT nanojpxl_result wp_channel(
    nj_br *br_in, nj_ma_config *ma, const nj_sc_pred *initial,
    const uint16_t *lut, wp_range r, int32_t channel, int32_t stream,
    int saturate, nj_mchan *ch) {
    nj_dec *dec = &ma->dec;
    nj_br br = *br_in;
    nj_sc_pred sc = *initial;
    uint32_t state = dec->state;
    const uint32_t width = ch->w;
    uint32_t x, y;
    nj_props pr;

    nj_memset(&pr, 0, sizeof(pr));
    pr.cache[0] = channel;
    pr.cache[1] = stream;
    for (y = 0; y < ch->h; ++y) {
        int32_t *row = ch->data + (size_t)y * ch->stride;
        const int32_t *up = y ? row - ch->stride : NULL;
        const int32_t *up2 = y > 1 ? up - ch->stride : NULL;
        int32_t west = up ? up[0] : 0, nw = west, prev_grad = 0;
        for (x = 0; x < width; ++x) {
            const int32_t n = up ? up[x] : west;
            const int32_t ne = up && x + 1 < width ? up[x + 1] : n;
            const int32_t nn = up2 ? up2[x] : n;
            nj_sc_result res;
            const nj_ma_leaf *leaf;
            int32_t e, pred, value;
            uint32_t token, diff;

            sc_predict(&sc, n, nw, ne, west, nn, &res);
            if (lut) {
                e = res.max_error;
                e = e < r.lo ? r.lo : e > r.hi ? r.hi : e;
                leaf = &ma->leaves[ma->raw[lut[e - r.lo]].child];
            } else {
                const int32_t ww = x > 1 ? row[x - 2] : west;
                const int32_t grad = (int32_t)((uint32_t)west - (uint32_t)nw +
                                               (uint32_t)n);
                pr.cache[2] = (int32_t)y;
                pr.cache[3] = (int32_t)x;
                pr.cache[4] = (int32_t)magnitude(n);
                pr.cache[5] = (int32_t)magnitude(west);
                pr.cache[6] = n;
                pr.cache[7] = west;
                pr.cache[8] = (int32_t)((uint32_t)west - (uint32_t)prev_grad);
                pr.cache[9] = grad;
                pr.cache[10] = (int32_t)((uint32_t)west - (uint32_t)nw);
                pr.cache[11] = (int32_t)((uint32_t)nw - (uint32_t)n);
                pr.cache[12] = (int32_t)((uint32_t)n - (uint32_t)ne);
                pr.cache[13] = (int32_t)((uint32_t)n - (uint32_t)nn);
                pr.cache[14] = (int32_t)((uint32_t)west - (uint32_t)ww);
                pr.cache[15] = res.max_error;
                prev_grad = grad;
                if (saturate) pr.cache[9] = saturated_gradient(n, west, nw);
                leaf = ma_get_leaf(ma, NULL, &pr);
            }
            if (leaf->cluster >= dec->num_clusters)
                return NANOJPXL_ERROR_CORRUPT;
            token = nj_ans_read_symbol(&dec->ans[leaf->cluster], &br, &state);
            diff = (uint32_t)nj_unpack_signed(nj_read_uint(
                       &br, &dec->configs[leaf->cluster], token)) *
                       leaf->multiplier +
                   (uint32_t)leaf->offset;
            pred = leaf->predictor == NJ_PRED_GRADIENT
                       ? nj_gradient(n, west, nw)
                       : (int32_t)((res.prediction + 3) >> 3);
            value = (int32_t)(diff + (uint32_t)pred);
            row[x] = value;
            sc_record(&sc, &res, value);
            west = value;
            nw = up ? n : value; /* the first row has no row above */
        }
        if (br.err) return NANOJPXL_ERROR_CORRUPT;
    }
    dec->state = state;
    *br_in = br;
    return NANOJPXL_OK;
}

nanojpxl_result nj_decode_channels(nj_ctx *ctx, nj_br *br, nj_ma_config *ma,
                                   const nj_wp_header *wp, uint32_t stream,
                                   nj_mchan *chans, uint32_t n) {
    nj_dec *dec = &ma->dec;
    uint32_t width = 0, ci, x, y;
    const int weighted = uses_weighted(ma);
    const int full = uses_neighbour_properties(ma);
    nj_pred_state ps;
    nj_props pr;

    if (n == 0) return NANOJPXL_OK;
    for (ci = 0; ci < n; ++ci)
        if (chans[ci].w > width) width = chans[ci].w;
    nj_dec_begin(dec, br);

    /* one gradient leaf and only previous-value copies: no predictor state */
    if (NJ_FAST_PATHS && ma->nraw == 1 && ma->raw[0].property < 0) {
        const nj_ma_leaf *leaf = &ma->leaves[ma->raw[0].child];
        if (leaf->predictor == NJ_PRED_GRADIENT && leaf->offset == 0 &&
            nj_dec_is_rle(dec, width)) {
            nj_rle state = {0, 0, 0};
            for (ci = 0; ci < n; ++ci)
                if (chans[ci].w && chans[ci].h &&
                    nj_dec_gradient(dec, br, leaf->cluster, leaf->multiplier,
                                    &state, &chans[ci]) != 0)
                    return status(ctx);
            return nj_dec_finalize(dec) == 0 ? NANOJPXL_OK
                                             : NANOJPXL_ERROR_CORRUPT;
        }
    }
    nj_memset(&ps, 0, sizeof(ps));

    if (NJ_FAST_PATHS && !dec->use_prefix && !dec->lz77_enabled && weighted &&
        wp_fast_tree(ma)) {
        wp_range r = {0, 0};
        const int table = wp_fast_range(ma, &r);
        const size_t mark = ctx->used;
        wp_item *stack = NULL;
        uint16_t *lut = NULL;
        if (table) {
            stack = (wp_item *)nj_malloc(ctx,
                                         (size_t)ma->nraw * sizeof(*stack));
            lut = (uint16_t *)nj_malloc(
                ctx, (size_t)(r.hi - r.lo + 1) * sizeof(*lut));
            if (!stack || !lut) return NANOJPXL_ERROR_WORKSPACE;
        }
        for (ci = 0; ci < n; ++ci) {
            nj_mchan *ch = &chans[ci];
            const size_t row_mark = ctx->used;
            nanojpxl_result res;
            int sat;
            if (ch->w == 0 || ch->h == 0) continue;
            if (pred_state_reset(ctx, &ps, ch->w, 1, wp, NULL, 0) != 0)
                return NANOJPXL_ERROR_WORKSPACE;
            sat = ma_gradient_lookup(ctx, ma, (int32_t)ci, (int32_t)stream);
            if (sat < 0) return NANOJPXL_ERROR_WORKSPACE;
            if (table) {
                wp_fill(ma, r, (int32_t)ci, (int32_t)stream, stack, lut);
                res = wp_channel(br, ma, &ps.sc, lut, r, (int32_t)ci,
                                 (int32_t)stream, sat, ch);
            } else {
                res = wp_channel(br, ma, &ps.sc, NULL, r, (int32_t)ci,
                                 (int32_t)stream, sat, ch);
            }
            if (res != NANOJPXL_OK) return res;
            nj_release(ctx, row_mark);
        }
        nj_release(ctx, mark);
        return nj_dec_finalize(dec) == 0 ? NANOJPXL_OK
                                         : NANOJPXL_ERROR_CORRUPT;
    }
    for (ci = 0; ci < n; ++ci) {
        nj_mchan *ch = &chans[ci];
        const nj_mchan *prev[NJ_MAX_TRANSFORMS + 1u];
        uint32_t nprev = 0, k;
        size_t row_mark;
        int sat;
        if (ch->w == 0 || ch->h == 0) continue;
        sat = ma_gradient_lookup(ctx, ma, (int32_t)ci, (int32_t)stream);
        if (sat < 0) return NANOJPXL_ERROR_WORKSPACE;
        for (k = ci; k > 0; --k)
            if (chans[k - 1].w == ch->w && chans[k - 1].h == ch->h)
                prev[nprev++] = &chans[k - 1];
        /* The LZ77 window is allocated on first use and must outlive the
         * row buffers. */
        if (dec->lz77_enabled && nj_dec_prepare(dec) != 0)
            return NANOJPXL_ERROR_WORKSPACE;
        row_mark = ctx->used;
        if (pred_state_reset(ctx, &ps, ch->w, 1, weighted ? wp : NULL, prev,
                             nprev) != 0)
            return NANOJPXL_ERROR_WORKSPACE;
        for (y = 0; y < ch->h; ++y) {
            int32_t *row = ch->data + (size_t)y * ch->stride;
            for (x = 0; x < ch->w; ++x) {
                const nj_ma_leaf *leaf;
                uint32_t diff;
                int32_t value;
                if (full) {
                    props_compute(&ps, &pr, (int32_t)ci, (int32_t)stream);
                    if (sat)
                        pr.cache[9] = saturated_gradient(ps.n, ps.w, ps.nw);
                } else {
                    if (ps.use_sc) {
                        sc_predict(&ps.sc, ps.n, ps.nw, pred_ne(&ps), ps.w,
                                   pred_nn(&ps), &pr.sc);
                        pr.has_sc = 1;
                    } else {
                        pr.has_sc = 0;
                        pr.sc.prediction = 0;
                        pr.sc.max_error = 0;
                    }
                    pr.cache[0] = (int32_t)ci;
                    pr.cache[1] = (int32_t)stream;
                    pr.cache[15] = pr.sc.max_error;
                }
                leaf = ma_get_leaf(ma, &ps, &pr);
                diff = (uint32_t)nj_unpack_signed(nj_dec_read_clustered(
                           dec, br, leaf->cluster, width)) *
                           leaf->multiplier +
                       (uint32_t)leaf->offset;
                value = (int32_t)(diff + (uint32_t)predict_sample(
                                             &ps, &pr, leaf->predictor));
                row[x] = value;
                pred_record(&ps, &pr, value);
            }
            if (br->err || dec->err) return status(ctx);
        }
        nj_release(ctx, row_mark);
    }
    return nj_dec_finalize(dec) == 0 ? NANOJPXL_OK : NANOJPXL_ERROR_CORRUPT;
}

/* ---- palette ---- */
static const int16_t delta_palette[72] = {
    0,   4,   11,  -13, -26, 0,   -9,  -27, -33, -16, -30, 12,
    29,  -28, -27, -4,  -57, -55, -35, -45, 41,  0,   -24, -2,
    -5,  0,   -30, -24, -36, -14, 17,  -45, -22, -15, -47, -53,
    -8,  -48, -57, -36, -38, -23, -39, -23, -25, -42, 24,  -55,
    26,  44,  -36, -25, -13, -27, -25, -48, -23, -35, -44, -42,
    -41, -20, 57,  -31, -52, -46, 0,   -32, -37, -35, -37, -37};

/* Value of an index outside the stored table, for samples of `depth` bits
 * (16 or 24; libjxl caps the depth at 24). */
static int32_t implicit_colour(int32_t index, uint32_t size, uint32_t depth) {
    const uint64_t max = ((uint64_t)1 << depth) - 1u;
    uint32_t idx;
    if (index < 0) {
        uint32_t di = (uint32_t)(-(index + 1)) % 143u;
        int32_t v = delta_palette[(di + 1u) >> 1];
        if ((di & 1u) == 0) v = -v;
        return (int32_t)((uint32_t)v << (depth - 8));
    }
    idx = (uint32_t)index - size;
    if (idx < 64u)
        return (int32_t)((idx % 4u) * max / 4u + (1u << (depth - 3)));
    return (int32_t)(((idx - 64u) % 5u) * max / 4u);
}

static nanojpxl_result palette_inverse(nj_ctx *ctx, const nj_palette *p,
                                       const nj_wp_header *wp,
                                       const nj_mchan *table,
                                       nj_mchan *index, uint32_t depth) {
    const int32_t size = (int32_t)(p->colours + p->deltas);
    const size_t mark = ctx->used;
    uint32_t x, y;
    nj_pred_state ps;
    nj_props pr;

    if (p->deltas == 0 && p->predictor == NJ_PRED_ZERO && table->w > 0) {
        const int32_t last = (int32_t)table->w - 1;
        for (y = 0; y < index->h; ++y) {
            int32_t *row = index->data + (size_t)y * index->stride;
            for (x = 0; x < index->w; ++x) {
                int32_t i = row[x];
                row[x] = table->data[i < 0 ? 0 : i > last ? last : i];
            }
        }
        return NANOJPXL_OK;
    }
    nj_memset(&ps, 0, sizeof(ps));
    if (pred_state_reset(ctx, &ps, index->w, 1,
                         p->predictor == NJ_PRED_SELF_CORRECTING ? wp : NULL,
                         NULL, 0) != 0)
        return NANOJPXL_ERROR_WORKSPACE;
    for (y = 0; y < index->h; ++y) {
        int32_t *row = index->data + (size_t)y * index->stride;
        for (x = 0; x < index->w; ++x) {
            const int32_t i = row[x];
            int32_t v = i >= 0 && i < size ? table->data[i]
                                           : implicit_colour(i, (uint32_t)size, depth);
            props_compute(&ps, &pr, 0, 0);
            if (i < (int32_t)p->deltas)
                v = (int32_t)((uint32_t)v + (uint32_t)predict_sample(
                                                &ps, &pr,
                                                (uint8_t)p->predictor));
            row[x] = v;
            pred_record(&ps, &pr, v);
        }
    }
    nj_release(ctx, mark);
    return NANOJPXL_OK;
}

nanojpxl_result nj_invert_transforms(nj_ctx *ctx, const nj_header *h,
                                     nj_channels *cl, uint32_t depth,
                                     nj_mchan *out) {
    uint32_t i = h->ntransforms, first = 0;
    while (i > 0) {
        nanojpxl_result r;
        --i;
        r = palette_inverse(ctx, &h->transforms[i], &h->wp, &cl->chans[first],
                            &cl->chans[first + 1], depth);
        if (r != NANOJPXL_OK) return r;
        ++first;
    }
    *out = cl->chans[first];
    return NANOJPXL_OK;
}
