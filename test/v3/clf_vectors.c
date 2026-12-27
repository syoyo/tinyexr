/* CLF differential vectors: C parse (+apply) vs Lean loadClf.
 * Line format:
 *   clf ok ops <n> [matrix <16> <4> | range <4> <4> <4> <4> <cl> <ch>]*
 *       <in...> | <out...> || <src_hex>
 *   clf params ops 1 aces2 <38 scalars> <inverse> <stage> <363 reach entries> | || <src_hex>
 *   clf fail parse|unsupported|noninvertible || <src_hex>
 * Hex: float bits or source bytes. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tocio.h"
#include "toc_internal.h"
#include "toc_aces2_recipe.h"
#include "../../sandbox/tocio/tests/golden/clf_inv_golden.h"

static uint64_t rng_state;
static uint64_t splitmix64(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static float randf(void) { return (float)(splitmix64() % 4000u) / 1000.0f - 1.0f; }

static toc_op_list *new_list(void) {
    toc_op_list *list = calloc(1, sizeof(toc_op_list));
    list->alloc = *toc_default_allocator();
    return list;
}

static void print_hex_src(FILE *out, const char *src, size_t len) {
    for (size_t i = 0; i < len; i++) fprintf(out, "%02x", (unsigned char)src[i]);
}

static void print_f32bits(FILE *out, const float *v, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint32_t u;
        memcpy(&u, v + i, 4);
        fprintf(out, " %08x", u);
    }
}

static uint32_t f32_bits(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static void emit_ok(FILE *out, const toc_op_list *list, const char *src,
                    size_t len, const float *in_img, const float *out_img,
                    size_t npix) {
    fprintf(out, "clf %s ops %zu", npix ? "ok" : "params", list->count);
    for (size_t k = 0; k < list->count; k++) {
        const toc_op *op = &list->ops[k];
        if (op->kind == TOC_OP_MATRIX) {
            fprintf(out, " matrix");
            print_f32bits(out, op->u.matrix.m, 16);
            print_f32bits(out, op->u.matrix.off, 4);
        } else if (op->kind == TOC_OP_RANGE) {
            fprintf(out, " range");
            print_f32bits(out, op->u.range.scale, 4);
            print_f32bits(out, op->u.range.offset, 4);
            print_f32bits(out, op->u.range.min, 4);
            print_f32bits(out, op->u.range.max, 4);
            fprintf(out, " %d %d", op->u.range.clamp_lo, op->u.range.clamp_hi);
        } else if (op->kind == TOC_OP_LUT1D) {
            fprintf(out, " lut1d %d %d", op->lut1d.length, op->lut1d.hue_adjust);
            print_f32bits(out, &op->lut1d.domain_min, 1);
            print_f32bits(out, &op->lut1d.domain_max, 1);
            print_f32bits(out, op->lut1d.data, (size_t)op->lut1d.length * 3);
        } else if (op->kind == TOC_OP_LUT3D) {
            fprintf(out, " lut3d %d %d", op->lut3d.size, op->lut3d.interp);
            print_f32bits(out, op->lut3d.domain_min, 3);
            print_f32bits(out, op->lut3d.domain_max, 3);
            print_f32bits(out, op->lut3d.data,
                          (size_t)op->lut3d.size * (size_t)op->lut3d.size *
                              (size_t)op->lut3d.size * 3);
        } else if (op->kind == TOC_OP_EXPONENT) {
            fprintf(out, " exponent");
            print_f32bits(out, op->u.exponent.e, 4);
            fprintf(out, " %d", op->u.exponent.mirror);
        } else if (op->kind == TOC_OP_EXP_LINEAR) {
            fprintf(out, " explin");
            print_f32bits(out, op->u.exp_linear.scale, 4);
            print_f32bits(out, op->u.exp_linear.offset, 4);
            print_f32bits(out, op->u.exp_linear.gamma, 4);
            print_f32bits(out, op->u.exp_linear.breakpoint, 4);
            print_f32bits(out, op->u.exp_linear.slope, 4);
            fprintf(out, " %d %d", op->u.exp_linear.inverse, op->u.exp_linear.mirror);
        } else if (op->kind == TOC_OP_LOG) {
            fprintf(out, " log");
            print_f32bits(out, &op->u.log.base, 1);
            fprintf(out, " %d", op->u.log.inverse);
            print_f32bits(out, op->u.log.log_slope, 3);
            print_f32bits(out, op->u.log.log_offset, 3);
            print_f32bits(out, op->u.log.lin_slope, 3);
            print_f32bits(out, op->u.log.lin_offset, 3);
        } else if (op->kind == TOC_OP_LOG_CAMERA) {
            fprintf(out, " logcam");
            print_f32bits(out, &op->u.logcam.base, 1);
            fprintf(out, " %d", op->u.logcam.inverse);
            print_f32bits(out, op->u.logcam.log_slope, 3);
            print_f32bits(out, op->u.logcam.log_offset, 3);
            print_f32bits(out, op->u.logcam.lin_slope, 3);
            print_f32bits(out, op->u.logcam.lin_offset, 3);
            print_f32bits(out, op->u.logcam.lin_break, 3);
            print_f32bits(out, op->u.logcam.linear_slope, 3);
            print_f32bits(out, op->u.logcam.linear_offset, 3);
        } else if (op->kind == TOC_OP_ACES_OUTPUT) {
            fputc(' ', out);
            emit_aces2_recipe(out, op);
            if (op->aces.stage != TOC_ACES2_RGB_TO_JMH) {
                const toc_aces2 *t = (const toc_aces2 *)op->aces.t;
                print_f32bits(out, t->reach_m, TOC_ACES2_TSIZE);
            }
        } else if (op->kind == TOC_OP_FIXEDFUNC) {
            fprintf(out, " fixedfunc %d %d", op->u.fixedfunc.style,
                    (int)op->u.fixedfunc.nparams);
            print_f32bits(out, op->u.fixedfunc.params,
                          (size_t)op->u.fixedfunc.nparams);
        } else if (op->kind == TOC_OP_CDL) {
            fprintf(out, " cdl");
            print_f32bits(out, op->u.cdl.slope, 3);
            print_f32bits(out, op->u.cdl.offset, 3);
            print_f32bits(out, op->u.cdl.power, 3);
            print_f32bits(out, &op->u.cdl.saturation, 1);
            fprintf(out, " %d", op->u.cdl.clamp);
        } else if (op->kind == TOC_OP_LUT1D_HALF) {
            fprintf(out, " lut1dhalf %d", op->lut1d.hue_adjust);
            for (int i = 0; i < 65536; ++i)
                fprintf(out, " %08x", f32_bits(op->lut1d.data[(size_t)i * 3]));
        } else if (op->kind == TOC_OP_CURVE) {
            int j;
            fprintf(out, " curve %d", op->lut1d.length);
            for (j = 0; j < 8; ++j) fprintf(out, " %d", op->u.curve.off[j]);
            for (j = 0; j < 8; ++j) fprintf(out, " %d", op->u.curve.n[j]);
            for (j = 0; j < 3; ++j) fprintf(out, " %d", op->u.curve.rev[j]);
            fprintf(out, " %d", op->u.curve.mode);
            print_f32bits(out, op->lut1d.data, (size_t)op->lut1d.length);
        } else {
            fprintf(out, " other%d", (int)op->kind);
        }
    }
    fprintf(out, " ");
    print_f32bits(out, in_img, npix * 4);
    fprintf(out, " |");
    print_f32bits(out, out_img, npix * 4);
    fprintf(out, " || ");
    print_hex_src(out, src, len);
    fprintf(out, "\n");
}

static void emit_fail(FILE *out, const char *src, size_t len, toc_result rc) {
    fprintf(out, "clf fail %s || ",
            rc == TOC_ERROR_UNSUPPORTED ? "unsupported" :
            rc == TOC_ERROR_NONINVERTIBLE ? "noninvertible" : "parse");
    print_hex_src(out, src, len);
    fprintf(out, "\n");
}

/* CLF <Reference> resolution through the config file-reader hook. */
static const char *ref_inner_clf =
    "<ProcessList id=\"inner\" name=\"inner\" version=\"2.0\">\n"
    "<Matrix inBitDepth=\"32f\" outBitDepth=\"32f\">\n"
    "<Array dim=\"3 3\">1.2 0 0 0 0.8 0 0 0 1</Array>\n"
    "</Matrix>\n</ProcessList>\n";
static const char *ref_nest_clf =
    "<ProcessList id=\"nest\" name=\"nest\" version=\"2.0\">\n"
    "<Reference inBitDepth=\"32f\" outBitDepth=\"32f\" path=\"inner.ctf\"/>\n"
    "</ProcessList>\n";
static const char *ref_outer_src = NULL;
static size_t ref_outer_len = 0;
static toc_result ref_vector_reader(void *user, const char *name,
                                    const toc_allocator *a, char **data,
                                    size_t *len) {
    const char *txt = NULL;
    size_t n;
    (void)user;
    if (strcmp(name, "outer.clf") == 0) {
        txt = ref_outer_src;
        n = ref_outer_len;
    } else if (strcmp(name, "inner.ctf") == 0) txt = ref_inner_clf;
    else if (strcmp(name, "nest.ctf") == 0) txt = ref_nest_clf;
    else return TOC_ERROR_IO;
    if (!txt) return TOC_ERROR_IO;
    n = strlen(txt);
    *data = (char *)toc_malloc(a, n + 1);
    if (!*data) return TOC_ERROR_OUT_OF_MEMORY;
    memcpy(*data, txt, n + 1);
    *len = n;
    return TOC_SUCCESS;
}
static void run_one_ref(FILE *out, const char *src, size_t len) {
    static const char *cfg_txt =
        "ocio_profile_version: 2.5\n"
        "colorspaces:\n"
        "  - !<ColorSpace>\n"
        "    name: lin\n"
        "  - !<ColorSpace>\n"
        "    name: ref\n"
        "    from_reference: !<FileTransform> {src: outer.clf}\n";
    toc_config *cfg = NULL;
    toc_op_list *list = NULL;
    toc_result rc = toc_config_parse(cfg_txt, strlen(cfg_txt), NULL, &cfg);
    float img[16], in_copy[16];
    if (!TOC_OK(rc)) { emit_fail(out, src, len, rc); return; }
    ref_outer_src = src;
    ref_outer_len = len;
    toc_config_set_file_reader(cfg, ref_vector_reader, NULL);
    rc = toc_processor_from_colorspaces(cfg, "lin", "ref", NULL, &list);
    ref_outer_src = NULL;
    if (TOC_OK(rc)) {
        for (int i = 0; i < 16; i++) img[i] = randf();
        memcpy(in_copy, img, sizeof(img));
        toc_apply(list, img, 4, 4);
        emit_ok(out, list, src, len, in_copy, img, 4);
    } else {
        emit_fail(out, src, len, rc);
    }
    if (list) toc_op_list_free(list);
    toc_config_free(cfg);
}

static void run_one(FILE *out, const char *src, size_t len) {
    toc_op_list *list = new_list();
    toc_result rc = toc_load_clf(list, src, len);
    if (TOC_OK(rc)) {
        float img[16], in_copy[16];
        for (int i = 0; i < 16; i++) img[i] = randf();
        if (strstr(src, "<InverseLUT1D")) {
            img[0] = img[1] = img[2] = 0.0f;
            img[4] = img[5] = img[6] = 1.0f;
            img[8] = img[9] = img[10] = 0.5f;
        }
        memcpy(in_copy, img, sizeof(img));
        toc_apply(list, img, 4, 4);
        emit_ok(out, list, src, len, in_copy, img, 4);
    } else {
        emit_fail(out, src, len, rc);
    }
    toc_op_list_free(list);
}

/* --- generators --- */

static void wrap(char *buf, size_t *len, const char *body) {
    sprintf(buf, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 "<ProcessList xmlns=\"urn:AMP:CLF\" id=\"t\">\n");
    *len = strlen(buf);
    strcat(buf, body);
    *len = strlen(buf);
    strcat(buf, "</ProcessList>\n");
    *len = strlen(buf);
}

static void gen_matrix(FILE *out, int mode) {
    static const int shapes[6][2] = {{3,3},{3,4},{4,4},{4,5},{3,3},{4,4}};
    int mode2 = (int)(splitmix64() % 3u);
    int rows, cols;
    char dim[32];
    char *buf = malloc(65536);
    if (mode == 2) { /* bad shape -> UNSUPPORTED */
        sprintf(dim, "%d %d", 2 + (int)(splitmix64() % 2u), 2 + (int)(splitmix64() % 2u));
        rows = cols = 0;
        (void)rows; (void)cols;
    } else if (mode2 == 2) { /* legacy 3-dim form */
        int c = 3 + (int)(splitmix64() % 2u);
        sprintf(dim, "%d %d 3", c, c);
        rows = 3; cols = c;
    } else {
        rows = shapes[mode2][0]; cols = shapes[mode2][1];
        sprintf(dim, "%d %d", rows, cols);
    }
    char body[32768];
    char *p = body;
    if (splitmix64() & 1) p += sprintf(p, "<Description>generated matrix</Description>\n");
    if (splitmix64() & 1) p += sprintf(p, "<!-- a comment -->\n");
    const char *depths[] = {"16f", "8i", "10i", "12i", "16i", "32f"};
    const char *bd_in = depths[splitmix64() % 6u];
    const char *bd_out = depths[splitmix64() % 6u];
    p += sprintf(p, "<Matrix inBitDepth=\"%s\" outBitDepth=\"%s\">\n", bd_in, bd_out);
    p += sprintf(p, "<Array dim=\"%s\">\n", dim);
    int n = rows * cols;
    int emit = mode == 1 ? n - 1 : n;
    for (int i = 0; i < emit; i++) p += sprintf(p, "%.6f ", randf());
    p += sprintf(p, "\n</Array>\n");
    if ((splitmix64() & 1) && mode != 2)
        p += sprintf(p, "<Offset>%.6f %.6f %.6f</Offset>\n", randf(), randf(), randf());
    p += sprintf(p, "</Matrix>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

static void gen_range(FILE *out, int mode) {
    /* mode: 0 full pairs, 1 min only, 2 max only, 3 noClamp full, 4 invalid (no pair) */
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    const char *extra = mode == 3 ? " style=\"noClamp\"" : "";
    p += sprintf(p, "<Range%s>\n", extra);
    float mnI = randf(), mxI = mnI + 0.5f + randf();
    float mnO = randf(), mxO = mnO + 0.5f + randf();
    if (mode == 0 || mode == 3) {
        p += sprintf(p, "<minInValue>%.6f</minInValue>\n", mnI);
        p += sprintf(p, "<minOutValue>%.6f</minOutValue>\n", mnO);
    }
    if (mode != 1 && mode != 4) {
        p += sprintf(p, "<maxInValue>%.6f</maxInValue>\n", mxI);
        p += sprintf(p, "<maxOutValue>%.6f</maxOutValue>\n", mxO);
    }
    if (mode == 1) { /* min only */
        p += sprintf(p, "<minInValue>%.6f</minInValue>\n", mnI);
        p += sprintf(p, "<minOutValue>%.6f</minOutValue>\n", mnO);
    }
    p += sprintf(p, "</Range>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

/* FixedFunction: every CLF style name in both directions, one in capitals, a
 * long parameter list (past a 64-byte attribute buffer), a wrong parameter
 * count, a bad name, a missing style, a parameters list that is not a number
 * list, the self-closing form and child elements. ACES 2.0 has its own cases below. */
static void fixed_one(FILE *out, char *buf, const char *body) {
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
}

/* The output and gamut stages still need cusp tables for pixel evaluation.
 * Compare their initialization values and reach table in the meantime. */
static void gen_aces2(FILE *out) {
    static const struct {
        const char *style, *params;
        int stage, inverse; /* -1 stage requires PARSE */
    } cases[] = {
        {"ACESOutputTransform20Fwd", "100 0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329", 0, 0},
        {"ACESOutputTransform20Inv", "1000 0.68 0.32 0.265 0.69 0.15 0.06 0.3127 0.329", 0, 1},
        {"RGB_TO_JMh_20", "0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329", 1, 0},
        {"rgb_to_jmh_20", "0.68 0.32 0.265 0.69 0.15 0.06 0.3127 0.329", 1, 0},
        {"ToneScaleCompress20Fwd", "1", 2, 0},
        {"ToneScaleCompress20Inv", "10000", 2, 1},
        {"ToneScaleCompress20Fwd", "100", 2, 0},
        {"ToneScaleCompress20Inv", "100", 2, 1},
        {"ToneScaleCompress20Fwd", "1000", 2, 0},
        {"ToneScaleCompress20Inv", "1000", 2, 1},
        {"GamutCompress20Fwd", "500 0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329", 3, 0},
        {"GamutCompress20Inv", "4000 0.68 0.32 0.265 0.69 0.15 0.06 0.3127 0.329", 3, 1},
        {"GamutCompress20Fwd", "1 0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329", -1, 0},
        {"GamutCompress20Fwd", "1000 0.15 0.06 0.3 0.6 0.64 0.33 0.3127 0.329", -1, 0},
        {"ACESOutputTransform20Fwd", "1000 0.3 0.3 0.3 0.3 0.3 0.3 0.3127 0.329", -1, 0},
        {"ToneScaleCompress20Fwd", "0", -1, 0},
        {"ToneScaleCompress20Inv", "10001", -1, 0},
        {"ToneScaleCompress20Fwd", "100.5", -1, 0},
        {"ToneScaleCompress20Inv", "100 200", -1, 0},
        {"ACESOutputTransform20Fwd", "100", -1, 0},
        {"RGB_TO_JMh_20", "100 0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329", -1, 0},
        {"RGB_TO_JMh_20", "0.5 0.5 0.5 0.5 0.5 0.5 0.3127 0.329", -1, 0},
        /* Independent primaries, but white coincides with red. */
        {"RGB_TO_JMh_20", "1 1 0 1 0 0.5 1 1", -1, 0},
        {"GamutCompress20Inv", "100 0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0", -1, 0}
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        char src[1024], body[512];
        size_t len;
        snprintf(body, sizeof body, "<FixedFunction style=\"%s\" params=\"%s\"/>\n",
                 cases[i].style, cases[i].params);
        wrap(src, &len, body);
        toc_op_list *list = new_list();
        toc_result rc = toc_load_clf(list, src, len);
        if (cases[i].stage < 0 && rc == TOC_ERROR_PARSE) {
            emit_fail(out, src, len, rc);
        } else if (TOC_OK(rc) && list->count == 1 && list->ops[0].kind == TOC_OP_ACES_OUTPUT &&
                   list->ops[0].aces.stage == cases[i].stage &&
                   list->ops[0].aces.inverse == cases[i].inverse) {
            if (cases[i].stage == TOC_ACES2_RGB_TO_JMH) {
                static const float input[] = {
                    0,0,0,0, -1,-1,-1,0.1f, 1,0,0,0.2f, 0,1,0,0.3f, 0,0,1,0.4f,
                    1,1,1,0.5f, 0.5f,0.4f,0.3f,0.6f, 0.2f,0.6f,0.9f,0.7f,
                    1,0.5f,0.25f,0.8f, 0.05f,0.1f,0.15f,0.9f, 4,-0.1f,2,1,
                    /* Both sides of the hue wrap for Rec.709 and P3-D65. */
                    1,0,0.262f,1, 1,0,0.263f,1, 1,0,0.280f,1, 1,0,0.281f,1
                };
                float img[sizeof input / sizeof input[0]];
                size_t n = sizeof input / (4 * sizeof input[0]);
                memcpy(img, input, sizeof img);
                toc_apply(list, img, n, 4);
                emit_ok(out, list, src, len, input, img, n);
            } else if (cases[i].stage == TOC_ACES2_TONESCALE || cases[i].stage == TOC_ACES2_GAMUT_COMPRESS) {
                /* J, M, hue in degrees, alpha. Exercise both wrapped neighbours,
                 * fractional lookup, neutral bypass, negative J and the hue cap. */
                static const float edges[] = {
                    0,0,0,0, -1,5,120,0.1f, 0,10,90,0.2f, 50,0,45,0.3f,
                    10,5,0,0.4f, 20,15,0.25f,0.5f, 32,12,60.5f,0.6f,
                    45,20,119.875f,0.7f, 60,25,180,0.8f, 72,35,270.75f,0.9f,
                    85,42,359,1, 95,60,359.9999f,1, 1,0.1f,360,1,
                    30,8,-0.125f,1, 75,30,720.5f,1, 150,120,-810,1,
                    50,10,8000000,1, 100,20,-8000000,1
                };
                enum { edge_count = sizeof edges / (4 * sizeof edges[0]),
                       samples = edge_count + 2 * TOC_ACES2_NOMINAL };
                float input[samples * 4], img[samples * 4];
                memcpy(input, edges, sizeof edges);
                /* Exercise both the knot and the midpoint for every interval. */
                for (int k = edge_count; k < samples; ++k) {
                    input[4*k] = 25.0f;
                    input[4*k+1] = 8.0f;
                    input[4*k+2] = 0.5f * (float)(k - edge_count);
                    input[4*k+3] = 0.5f;
                }
                memcpy(img, input, sizeof img);
                toc_apply(list, img, samples, 4);
                emit_ok(out, list, src, len, input, img, samples);
            } else {
                static const float input[] = {0,0,0,0, 0.18f,0.18f,0.18f,1, 1,0,0,1, 0,1,0,1,
                    0,0,1,1, 0.5f,0.4f,0.3f,1, 0.2f,0.6f,0.9f,1, 4,1,0.2f,1};
                float img[sizeof input / sizeof input[0]];
                size_t n = sizeof input / (4 * sizeof input[0]);
                memcpy(img, input, sizeof img);
                toc_apply(list, img, n, 4);
                emit_ok(out, list, src, len, input, img, n);
            }
        } else {
            fprintf(stderr, "unexpected ACES result %d for %s", (int)rc, body);
            toc_op_list_free(list);
            exit(1);
        }
        toc_op_list_free(list);
    }
}

static void gen_fixed(FILE *out) {
    static const char *const names[] = {
        "redmod03fwd", "redmod03rev", "redmod10fwd", "redmod10rev",
        "glow03fwd", "glow03rev", "glow10fwd", "glow10rev",
        "darktodim10", "dimtodark10", "gamutcomp13fwd", "gamutcomp13rev",
        "surround", "rec2100surroundfwd", "rec2100surroundrev",
        "rgb_to_hsv", "hsv_to_rgb", "xyz_to_xyy", "xyy_to_xyz",
        "xyz_to_uvy", "uvy_to_xyz", "xyz_to_luv", "luv_to_xyz"};
    char *buf = malloc(65536);
    char body[4096];
    for (size_t s = 0; s < sizeof names / sizeof names[0]; ++s) {
        sprintf(body,
                "<FixedFunction style=\"%s\">\n<Description>skip</Description>\n"
                "</FixedFunction>\n",
                names[s]);
        fixed_one(out, buf, body);
    }
    /* OpenColorIO's exact counts: 7 for the gamut compression, 1 for the
     * surround. A long value (past 63 characters) and a comma-separated list
     * must read the same. */
    {
        static const char *const cases[] = {
            "<FixedFunction style=\"gamutcomp13fwd\" params=\"0.8 0.9 0.95 0.8 0.9 "
            "0.95 1.2\">\n</FixedFunction>\n",
            "<FixedFunction style=\"gamutcomp13rev\" params=\"0.799999999 0.899999999 "
            "0.949999999 0.800000001 0.900000002 0.950000003 1.200000004\">\n"
            "</FixedFunction>\n", /* a value past 63 characters */
            "<FixedFunction style=\"GAMUTCOMP13FWD\" params=\"0.8,0.9,0.95,0.8,0.9,0.95,1.2\"/>\n",
            "<FixedFunction style=\"surround\" params=\"0.5\"/>\n",
            "<FixedFunction style=\"rec2100surroundfwd\" params=\"2.5\"/>\n",
            /* wrong counts and lists that are not numbers: PARSE (the glow and
             * the dark-to-dim styles take no parameters at all) */
            "<FixedFunction style=\"darktodim10\" params=\"0.9811\"/>\n",
            "<FixedFunction style=\"glow03fwd\" params=\"0.075 0.1\"/>\n",
            "<FixedFunction style=\"surround\"/>\n",
            "<FixedFunction style=\"surround\" params=\"\"/>\n",
            "<FixedFunction style=\"rgb_to_hsv\" params=\"1 2 3 4 5 6 7 8 9 10 11 12 13 "
            "14 15\"/>\n",
            "<FixedFunction style=\"rgb_to_hsv\" params=\"1.0 x 2.0\"/>\n",
            "<FixedFunction params=\"1.0\"/>\n",
            /* a name that is not a fixed function: UNSUPPORTED */
            "<FixedFunction style=\"ACES\">\n<Descriptor>SKIP</Descriptor>\n"
            "</FixedFunction>\n"};
        for (size_t s = 0; s < sizeof cases / sizeof cases[0]; ++s) fixed_one(out, buf, cases[s]);
    }
    /* a self-closing element and a child that is skipped */
    fixed_one(out, buf, "<FixedFunction style=\"rgb_to_hsv\"/>\n");
    fixed_one(out, buf, "<FixedFunction style=\"luv_to_xyz\">\n"
                        "<DynamicParameter paramName=\"x\" value=\"1\"/>\n"
                        "</FixedFunction>\n");
    free(buf);
}

/* ExposureContrast: every style name (both directions, one in capital letters),
 * plus a style OpenColorIO does not have and a child that lacks a required
 * value. */
static void gen_ec(FILE *out) {
    static const char *const styles[6] = {"linear", "linearRev", "video",
                                          "videoRev", "log", "logRev"};
    char *buf = malloc(65536);
    for (int s = 0; s < 6; ++s) {
        char body[4096];
        float exposure = randf() * 1.5f;
        float contrast = 0.6f + (randf() + 1.0f) * 0.5f;
        float gamma = 0.8f + (randf() + 1.0f) * 0.2f;
        float pivot = 0.05f + (randf() + 1.0f) * 0.3f;
        size_t len;
        sprintf(body,
                "<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" "
                "style=\"%s\">\n"
                "<ECParams exposure=\"%.6f\" contrast=\"%.6f\" gamma=\"%.6f\" "
                "pivot=\"%.6f\"/>\n</ExposureContrast>\n",
                s == 5 ? "LOGREV" : styles[s], exposure, contrast, gamma, pivot);
        wrap(buf, &len, body);
        run_one(out, buf, len);
    }
    {
        char body[] = "<ExposureContrast style=\"gamma\">\n"
                      "<ECParams exposure=\"0\" contrast=\"1\" pivot=\"0.18\"/>\n"
                      "</ExposureContrast>\n";
        size_t len;
        wrap(buf, &len, body);
        run_one(out, buf, len); /* UNSUPPORTED */
    }
    {
        char body[] = "<ExposureContrast style=\"linear\">\n"
                      "<ECParams exposure=\"0\" contrast=\"1\"/>\n"
                      "</ExposureContrast>\n";
        size_t len;
        wrap(buf, &len, body);
        run_one(out, buf, len); /* PARSE: no pivot */
    }
    free(buf);
}

static void gen_grading_primary(FILE *out) {
    static const char *const styles[6] = {"linear", "linearRev", "video",
                                          "videoRev", "log", "logRev"};
    char *buf = malloc(65536);
    for (int s = 0; s < 6; ++s) {
        char body[4096];
        float b = (float)(splitmix64() % 100u) * 0.001f;
        float c = 0.8f + (float)(splitmix64() % 50u) * 0.01f;
        float g = 0.8f + (float)(splitmix64() % 50u) * 0.01f;
        float o = (float)(splitmix64() % 100u) * 0.001f - 0.05f;
        float e = (float)(splitmix64() % 100u) * 0.01f - 0.5f;
        float l = (float)(splitmix64() % 100u) * 0.001f - 0.05f;
        float gn = 0.8f + (float)(splitmix64() % 50u) * 0.01f;
        float sat = 0.7f + (float)(splitmix64() % 60u) * 0.01f;
        float pv = 0.1f + (float)(splitmix64() % 30u) * 0.01f;
        sprintf(body,
                "<GradingPrimary style=\"%s\">\n"
                "<Brightness rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Contrast rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Gamma rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Offset rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Exposure rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Lift rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Gain rgb=\"%.6f %.6f %.6f\" master=\"%.6f\"/>\n"
                "<Saturation master=\"%.6f\"/>\n"
                "<Pivot contrast=\"%.6f\" black=\"0.0\" white=\"1.0\"/>\n"
                "<Clamp black=\"0.0\" white=\"1.0\"/>\n"
                "</GradingPrimary>\n",
                styles[s], b, b * 0.7f, b * 1.2f, b, c, c, c, c, g, g, g, g,
                o, o, o, o, e, e, e, e, l, l, l, l, gn, gn, gn, gn, sat, pv);
        size_t len;
        wrap(buf, &len, body);
        run_one(out, buf, len);
    }
    {
        static const char *cases[] = {
            "<GradingPrimary style=\"LOG\"/>\n",
            "<GradingPrimary style=\"linear\"><Contrast rgb=\"1 1\" master=\"1\"/></GradingPrimary>\n",
            "<GradingPrimary style=\"linear\"><Saturation/></GradingPrimary>\n",
            "<GradingPrimary/>\n",
            "<GradingPrimary style=\"other\"/>\n"};
        for (int k = 0; k < 5; ++k) {
            size_t len;
            wrap(buf, &len, cases[k]);
            run_one(out, buf, len);
        }
    }
    free(buf);
}

static void gen_grading_curves(FILE *out) {
    char *buf = malloc(65536);
    static const char *const styles[6] = {"log", "linear", "video",
                                          "logRev", "linearRev", "videoRev"};
    for (int s = 0; s < 6; ++s) {
        char body[4096];
        float y = 0.45f + (float)(splitmix64() % 40u) * 0.01f;
        sprintf(body,
                "<GradingRGBCurve style=\"%s\">\n"
                "<Red><ControlPoints>0 0 0.5 %.6f 1 1</ControlPoints></Red>\n"
                "<Green><ControlPoints>0 0 1 1</ControlPoints>"
                "<Slopes>1 1</Slopes></Green>\n"
                "<Master><ControlPoints>0 0 0.25 0.2 0.75 0.8 1 1</ControlPoints></Master>\n"
                "</GradingRGBCurve>\n",
                styles[s], y);
        size_t len;
        wrap(buf, &len, body);
        run_one(out, buf, len);
    }
    {
        static const char *cases[] = {
            "<GradingRGBCurve style=\"linear\" bypassLinToLog=\"true\">"
            "<Blue><ControlPoints>0 0 1 1.2</ControlPoints></Blue></GradingRGBCurve>\n",
            "<GradingRGBCurve style=\"LOG\"/>\n",
            "<GradingRGBCurve style=\"linear\"><Green><ControlPoints>0 0 1</ControlPoints></Green></GradingRGBCurve>\n",
            "<GradingRGBCurve style=\"linear\"><Red><Slopes>1 1</Slopes></Red></GradingRGBCurve>\n",
            "<GradingRGBCurve style=\"other\"/>\n",
            "<GradingRGBCurve/>\n",
            "<GradingHueCurve style=\"log\" version=\"2.5\">"
            "<HueSat><ControlPoints>0 1 0.25 1.3 0.5 0.8 0.75 1.1 1 1</ControlPoints></HueSat>"
            "<SatLum><ControlPoints>0 0 0.5 0.1 1 0</ControlPoints></SatLum>"
            "</GradingHueCurve>\n",
            "<GradingHueCurve style=\"video\" hsy_transform=\"none\">"
            "<HueHue><ControlPoints>0 0 0.5 0.5 1 1</ControlPoints></HueHue>"
            "</GradingHueCurve>\n",
            "<GradingHueCurve style=\"LINEARREV\"/>",
            "<GradingHueCurve style=\"other\"/>\n",
            "<GradingHueCurve/>\n"};
        for (int k = 0; k < 11; ++k) {
            size_t len;
            wrap(buf, &len, cases[k]);
            run_one(out, buf, len);
        }
    }
    free(buf);
}

static void gen_grading_tone(FILE *out) {
    char *buf = malloc(65536);
    static const char *const styles[6] = {"log", "linear", "video",
                                          "logRev", "linearRev", "videoRev"};
    for (int s = 0; s < 6; ++s) {
        float v = 0.9f + (float)(splitmix64() % 20u) * 0.01f;
        char body[4096];
        sprintf(body,
                "<GradingTone style=\"%s\">\n"
                "<Shadows rgb=\"%.6f %.6f %.6f\" master=\"1.0\" start=\"0.5\" pivot=\"-7\"/>\n"
                "<Midtones rgb=\"%.6f %.6f %.6f\" master=\"1.0\" center=\"0.4\" width=\"0.6\"/>\n"
                "<Highlights rgb=\"%.6f %.6f %.6f\" master=\"1.0\" start=\"0.3\" pivot=\"1\"/>\n"
                "<SContrast master=\"1.2\"/>\n"
                "</GradingTone>\n",
                styles[s], v, v, v, v, v, v, v, v, v);
        size_t len;
        wrap(buf, &len, body);
        run_one(out, buf, len);
    }
    {
        static const char *cases[] = {
            "<GradingTone style=\"LOG\"/>\n",
            "<GradingTone style=\"linear\"><Blacks rgb=\"0.9 0.9 0.9\" master=\"1\" start=\"0.4\" width=\"0.5\"/></GradingTone>\n",
            "<GradingTone style=\"linear\"><Shadows rgb=\"1.1 1.1 1.1\" master=\"1\" start=\"0.5\" pivot=\"0.6\"/></GradingTone>\n",
            "<GradingTone style=\"linear\"><Midtones rgb=\"1.1 1.1 1.1\" master=\"1\" center=\"0.4\"/></GradingTone>\n",
            "<GradingTone style=\"linear\"><Midtones rgb=\"1 1 1\" master=\"1\" center=\"0.4\" width=\"0.6\"/>"
            "<Midtones rgb=\"1 1 1\" master=\"1\" center=\"0.4\" width=\"0.6\"/></GradingTone>\n",
            "<GradingTone style=\"other\"/>\n",
            "<GradingTone/>\n"};
        for (int k = 0; k < 7; ++k) {
            size_t len;
            wrap(buf, &len, cases[k]);
            run_one(out, buf, len);
        }
    }
    free(buf);
}

static void gen_unknown(FILE *out) {
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    p += sprintf(p, "<SomethingCustom><Child>a</Child><Other>1 2 3</Other></SomethingCustom>\n");
    /* a real Matrix after the skipped unknown node */
    p += sprintf(p, "<Matrix>\n<Array dim=\"3 3\">\n");
    for (int i = 0; i < 9; i++) p += sprintf(p, "%.6f ", randf());
    p += sprintf(p, "\n</Array>\n</Matrix>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

static void gen_noprocess(FILE *out) {
    const char *src = "<?xml version=\"1.0\"?>\n<NotCLF/>\n";
    run_one(out, src, strlen(src));
}

static void gen_sequence(FILE *out) {
    char *buf = malloc(65536);
    char body[65536];
    char *p = body;
    /* Matrix then Range */
    p += sprintf(p, "<Matrix>\n<Array dim=\"3 3\">\n");
    for (int i = 0; i < 9; i++) p += sprintf(p, "%.6f ", randf());
    p += sprintf(p, "\n</Array>\n</Matrix>\n");
    p += sprintf(p, "<Range>\n<minInValue>0.0</minInValue>\n<maxInValue>1.0</maxInValue>\n"
                    "<minOutValue>0.0</minOutValue>\n<maxOutValue>1.0</maxOutValue>\n</Range>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}


/* Parameter values stay inside OpenColorIO's GammaOpData bounds (basic gamma
 * 0.01..100, monCurve gamma 1..10 and offset 0..0.9) so that both nodes are
 * exercised on the accepting path; the Gamma generators add the refusals. */
static void gen_exponent(FILE *out, int mode) {
    const char *styles[] = {"basicFwd", "basicRev", "basicMirrorFwd",
        "monCurveFwd", "monCurveRev", "monCurveMirrorFwd",
        "basicPassThruFwd", "weirdStyle"};
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    float u = (randf() + 1.0f) * 0.5f; /* [0, 1) */
    int mon = strstr(styles[mode % 8], "monCurve") != NULL;
    float e = mon ? 1.0f + 3.0f * u : 0.02f + 5.0f * u;
    p += sprintf(p, "<Exponent style=\"%s\">\n", styles[mode % 8]);
    if (mode % 8 == 7) {
        p += sprintf(p, "</Exponent>\n"); /* no style match -> UNSUPPORTED */
    } else if (mode == 8) {
        p += sprintf(p, "</Exponent>\n"); /* no params element -> identity */
    } else if (mode == 9) {
        p += sprintf(p, "<Exponent/>\n"); /* self-closing -> identity */
    } else {
        if (splitmix64() & 1)
            p += sprintf(p, "<ExponentParams exponent=\"%.6f\" channel=\"R\"/>\n", e);
        else
            p += sprintf(p, "<ExponentParams exponent=\"%.6f\"/>\n", e);
        if (mon)
            p += sprintf(p, "<ExponentParams offset=\"%.6f\"/>\n", 0.9f * u);
        p += sprintf(p, "</Exponent>\n");
    }
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

/* The `Gamma` node: same styles as `Exponent` with `<GammaParams>` children,
 * the `gamma`/`exponent` attribute names, the identity forms, the channel
 * attribute, and the refusals (bounds, a missing gamma or offset, an offset on
 * a basic style, an unknown style). */
static void gen_gamma(FILE *out, int mode) {
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    float u = (randf() + 1.0f) * 0.5f; /* [0, 1) */
    const char *attr = (splitmix64() & 1) ? "gamma" : "exponent";
    int mon = mode == 4 || mode == 5 || mode == 6;
    float e = mon ? 1.0f + 3.0f * u : 0.02f + 5.0f * u;
    switch (mode) {
    case 7: p += sprintf(p, "<Gamma style=\"basicFwd\"/>\n"); break;
    case 8: p += sprintf(p, "<Gamma style=\"monCurveRev\"/>\n"); break;
    case 9: p += sprintf(p, "<Gamma style=\"basicFwd\">\n</Gamma>\n"); break;
    case 10: /* offset on a basic style */
        p += sprintf(p, "<Gamma style=\"basicFwd\">\n"
                        "<GammaParams gamma=\"%.6f\" offset=\"0.1\"/>\n</Gamma>\n", e);
        break;
    case 11: /* gamma below the basic bound */
        p += sprintf(p, "<Gamma style=\"basicFwd\">\n"
                        "<GammaParams gamma=\"0.001\"/>\n</Gamma>\n");
        break;
    case 12: /* gamma below the monCurve bound */
        p += sprintf(p, "<Gamma style=\"monCurveFwd\">\n"
                        "<GammaParams gamma=\"0.5\" offset=\"0.1\"/>\n</Gamma>\n");
        break;
    case 13: /* offset above the monCurve bound */
        p += sprintf(p, "<Gamma style=\"monCurveFwd\">\n"
                        "<GammaParams gamma=\"2.4\" offset=\"1.5\"/>\n</Gamma>\n");
        break;
    case 14: /* parameter element without a gamma */
        p += sprintf(p, "<Gamma style=\"basicFwd\">\n"
                        "<GammaParams offset=\"0.1\"/>\n</Gamma>\n");
        break;
    case 15: /* monCurve without an offset */
        p += sprintf(p, "<Gamma style=\"monCurveFwd\">\n"
                        "<GammaParams gamma=\"2.4\"/>\n</Gamma>\n");
        break;
    case 16: p += sprintf(p, "<Gamma style=\"weirdStyle\">\n</Gamma>\n"); break;
    case 17: /* the other node's parameter element is not read here */
        p += sprintf(p, "<Gamma style=\"basicFwd\">\n"
                        "<ExponentParams exponent=\"2.2\"/>\n</Gamma>\n");
        break;
    default:
        p += sprintf(p, "<Gamma style=\"%s\">\n<",
                     mode == 0 ? "basicFwd" : mode == 1 ? "basicRev" :
                     mode == 2 ? "basicMirrorFwd" : mode == 3 ? "basicPassThruFwd" :
                     mode == 4 ? "monCurveFwd" : mode == 5 ? "monCurveRev" :
                     "monCurveMirrorFwd");
        p += sprintf(p, "GammaParams %s=\"%.6f\"", attr, e);
        if (mode == 6) p += sprintf(p, " channel=\"B\"");
        p += sprintf(p, "/>\n");
        if (mon) p += sprintf(p, "<GammaParams offset=\"%.6f\"/>\n", 0.9f * u);
        p += sprintf(p, "</Gamma>\n");
        break;
    }
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

static void gen_log(FILE *out, int mode) {
    const char *styles[] = {"log10", "log2", "antiLog10", "antiLog2",
        "linToLog", "logToLin", "cameraLinToLog", "cameraLogToLin"};
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    if (mode == 8) { /* self-closing simple log */
        p += sprintf(p, "<Log style=\"log10\"/>\n");
    } else if (mode == 9) { /* unknown style -> UNSUPPORTED */
        p += sprintf(p, "<Log style=\"linToLogEcho\"/>\n</Log>\n");
    } else {
        p += sprintf(p, "<Log style=\"%s\">\n", styles[mode % 8]);
        if (mode % 8 < 4) {
            p += sprintf(p, "</Log>\n");
        } else {
            p += sprintf(p, "<LogParams base=\"%.6f\" logSideSlope=\"%.6f\" "
                            "linearSlope=\"%.6f\"\n", 2.0f + randf(),
                         1.0f + randf(), 1.0f + randf());
            if (mode % 8 >= 6)
                p += sprintf(p, " linSideBreak=\"%.6f\"\n", randf() + 0.1f);
            p += sprintf(p, "/>\n</Log>\n");
        }
    }
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

static void gen_cdl(FILE *out, int mode) {
    const char *styles[] = {"Fwd", "Rev", "FwdNoClamp", "RevNoClamp", "xyzStyle"};
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    p += sprintf(p, "<ASC_CDL style=\"%s\">\n", styles[mode % 5]);
    p += sprintf(p, "<SOPNode>\n<Slope>%.6f %.6f %.6f</Slope>\n"
                    "<Offset>%.6f %.6f %.6f</Offset>\n"
                    "<Power>%.6f %.6f %.6f</Power>\n</SOPNode>\n",
                 1.0f + randf(), 1.0f + randf(), 1.0f + randf(),
                 randf(), randf(), randf(),
                 1.0f + randf(), 1.0f + randf(), 1.0f + randf());
    if (mode % 5 != 4 || (splitmix64() & 1))
        p += sprintf(p, "<SatNode>\n<Saturation>%.6f</Saturation>\n</SatNode>\n", randf());
    p += sprintf(p, "</ASC_CDL>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}


static void gen_lut1d(FILE *out, int mode) {
    char *buf = malloc(65536);
    char body[32768];
    char *p = body;
    int length = 2 + (int)(splitmix64() % 13u);
    int comps = (splitmix64() & 1) ? 1 : 3;
    if (mode == 4) comps = 2;              /* parse fail */
    if (mode == 5) length = 261;           /* > cap? no (1<<20) so still ok */
    const char *bd[] = {"16f", "8i", "10i", "16i"};
    p += sprintf(p, "<LUT1D outBitDepth=\"%s\">\n", bd[splitmix64() % 4u]);
    if (mode == 6) p += sprintf(p, "<Array dim=\"4 2 3\">\n");
    else p += sprintf(p, "<Array dim=\"%d %d\">\n", length, comps);
    int emit = length * comps;
    if (mode == 1) emit -= 1;               /* truncated -> PARSE */
    for (int i = 0; i < emit; i++) p += sprintf(p, "%.6f ", randf());
    p += sprintf(p, "\n</Array>\n</LUT1D>\n");
    if (mode == 2) p += sprintf(p, "<Array dim=\"2 1\">\n0.1 0.2\n</Array>\n"); /* double Array -> PARSE */
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}

static void gen_lut3d(FILE *out, int mode) {
    char *buf = malloc(6291456);
    char body[6291456];
    char *p = body;
    int N = 2 + (int)(splitmix64() % 3u);
    const char *interp = (splitmix64() & 1) ? "tetrahedral" : "trilinear";
    p += sprintf(p, "<LUT3D interpolation=\"%s\">\n", interp);
    if (mode == 5) p += sprintf(p, "<Array dim=\"%d %d %d\">\n", N, N, N);
    else p += sprintf(p, "<Array dim=\"%d %d %d 3\">\n", N, N, N);
    int total = N * N * N * 3;
    int emit = mode == 1 ? total - 3 : total;
    for (int i = 0; i < emit; i++) p += sprintf(p, "%.6f ", randf());
    p += sprintf(p, "\n</Array>\n</LUT3D>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(buf);
}


static void gen_inverse_lut1d(FILE *out) {
    static const char *cases[] = {
        /* Flat ends, interior reversal and a decreasing channel. */
        "<InverseLUT1D><Array dim=\"6 3\">0 1 0.2  0 0.7 0.2  0.6 0.8 0.2 "
        "0.4 0.5 0.2  1 0.1 0.2  1 0.1 0.2</Array></InverseLUT1D>",
        "<InverseLUT1D inBitDepth=\"8i\" outBitDepth=\"10i\">"
        "<Array dim=\"4 1\">240 128 128 16</Array></InverseLUT1D>",
        "<InverseLUT1D><Array dim=\"3 1\">-0.5 0.25 1.5</Array></InverseLUT1D>",
        "<InverseLUT1D><Array dim=\"2 1\">1 1</Array></InverseLUT1D>",
        "<InverseLUT1D><Array dim=\"2 3\">0 1</Array></InverseLUT1D>",
        "<InverseLUT1D halfDomain=\"true\"/>",
        "<InverseLUT1D hueAdjust=\"dw3\"><Array dim=\"2 3\">0 0 0 1 1 1</Array></InverseLUT1D>"
    };
    char buf[4096], body[2048];
    size_t len;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        wrap(buf, &len, cases[i]);
        run_one(out, buf, len);
    }
    char *p = body;
    p += sprintf(p, "<InverseLUT1D inBitDepth=\"8i\"><Array dim=\"256 1\">");
    for (int i = 0; i < 256; ++i) p += sprintf(p, "%d ", i);
    sprintf(p, "</Array></InverseLUT1D>");
    wrap(buf, &len, body);
    run_one(out, buf, len);
}

/* A paired refusal must not pass as a successful bake. For reference
 * fixtures also compare C pixels to the independent OpenColorIO results. */
static void check_inverse3d(FILE *out, const char *src, const float expected[4][3]) {
    toc_op_list *list = new_list();
    size_t len = strlen(src);
    toc_result rc = toc_load_clf(list, src, len);
    if (!TOC_OK(rc) || list->count != 1 || list->ops[0].kind != TOC_OP_LUT3D ||
        list->ops[0].lut3d.size != 48) {
        fprintf(stderr, "InverseLUT3D did not produce one 48^3 table (rc=%d)\n", (int)rc);
        toc_op_list_free(list);
        exit(1);
    }
    float input[16], img[16];
    for (int i = 0; i < 4; ++i) {
        memcpy(input + 4 * i, CLF_INV_PIXEL[i], sizeof(CLF_INV_PIXEL[i]));
        input[4 * i + 3] = 0.25f * (float)i;
    }
    memcpy(img, input, sizeof(img));
    toc_apply(list, img, 4, 4);
    if (expected) {
        for (int i = 0; i < 4; ++i)
            for (int c = 0; c < 3; ++c)
                if (!(fabsf(img[4 * i + c] - expected[i][c]) <= 2e-3f)) {
                    fprintf(stderr, "InverseLUT3D OpenColorIO mismatch at pixel %d channel %d\n", i, c);
                    toc_op_list_free(list);
                    exit(1);
                }
    }
    emit_ok(out, list, src, len, input, img, 4);
    toc_op_list_free(list);
}

/* Keep the 48^3 tables in a separate run. Each line includes all 331776
 * float values, the six domain bounds, interpolation and applied pixels. */
static void gen_inverse_lut3d(FILE *out) {
    const char *cases[] = {
        /* Identity with distinct input and output depth scales. */
        "<InverseLUT3D inBitDepth=\"8i\" outBitDepth=\"10i\"><Array dim=\"2 2 2 3\">"
        "0 0 0 0 0 255 0 255 0 0 255 255 "
        "255 0 0 255 0 255 255 255 0 255 255 255</Array></InverseLUT3D>",
        /* Singular Jacobian despite nonempty ranges on all three axes. */
        "<InverseLUT3D><Array dim=\"2 2 2 3\">"
        "0 0 0 0 0 0 0 1 0 0 1 0 1 0 1 1 0 1 1 1 1 1 1 1</Array></InverseLUT3D>",
        /* Non-unit output box and unreachable targets at its corners. */
        "<InverseLUT3D><Array dim=\"2 2 2 3\">"
        "-1 0 0 -1 0 2 -0.5 1 0 -0.5 1 2 1 0 0 1 0 2 1.5 1 0 1.5 1 2"
        "</Array></InverseLUT3D>"
    };
    char buf[4096];
    size_t len;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        wrap(buf, &len, cases[i]);
        check_inverse3d(out, buf, NULL);
    }
    size_t references = 0;
    for (size_t i = 0; i < sizeof CLF_INV_GOLDEN / sizeof CLF_INV_GOLDEN[0]; ++i) {
        const char *src = CLF_INV_GOLDEN[i].ctf;
        if (strstr(src, "<InverseLUT3D") && CLF_INV_GOLDEN[i].ok) {
            check_inverse3d(out, src, CLF_INV_GOLDEN[i].rgb);
            ++references;
        }
    }
    if (references < 3) {
        fprintf(stderr, "Missing InverseLUT3D reference fixtures\n");
        exit(1);
    }
}

static void gen_hue_adjust(FILE *out) {
    static const char *cases[] = {
        /* Forward LUT1D with hueAdjust="dw3" */
        "<ProcessList><LUT1D inBitDepth=\"32f\" outBitDepth=\"32f\" "
        "hueAdjust=\"dw3\"><Array dim=\"2 3\">"
        "0.1 0.0 0.2 0.9 0.4 1.0</Array></LUT1D></ProcessList>\n",
        /* Invalid hueAdjust value must be rejected */
        "<ProcessList><LUT1D hueAdjust=\"none\"><Array dim=\"2 1\">0 1"
        "</Array></LUT1D></ProcessList>\n"
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        char buf[2048];
        size_t len = strlen(cases[i]);
        memcpy(buf, cases[i], len);
        run_one(out, buf, len);
    }
    /* halfDomain + hueAdjust="dw3": 65536-entry analytic table */
    {
        char buf[900000], body[900000];
        char *p = body;
        p += sprintf(p, "<ProcessList><LUT1D inBitDepth=\"16f\" outBitDepth=\"32f\" "
                        "halfDomain=\"true\" hueAdjust=\"dw3\"><Array dim=\"65536 1\">\n");
        for (int i = 0; i < 65536; ++i)
            p += sprintf(p, "%.7g ", (i % 1000) / 1000.0);
        sprintf(p, "\n</Array></LUT1D></ProcessList>\n");
        size_t len;
        wrap(buf, &len, body);
        run_one(out, buf, len);
    }
}

static void gen_inverse_lut3d_errors(FILE *out) {
    char buf[4096];
    size_t len;
    wrap(buf, &len, "<InverseLUT3D><Array dim=\"2 2 2 3\">"
         "0 0 0 0 0 0 0 1 0 0 1 0 1 0 0 1 0 0 1 1 0 1 1 0</Array></InverseLUT3D>");
    run_one(out, buf, len);
    wrap(buf, &len, "<InverseLUT3D><Array dim=\"2 2 2 3\">0 1</Array></InverseLUT3D>");
    run_one(out, buf, len);
}

static void gen_deprecated(FILE *out) {
    char *buf = malloc(65536);
    const char *cases[] = {
        "<ACES style=\"RedMod03Rev\"/>\n",
        "<ACES inBitDepth=\"16i\" outBitDepth=\"16i\" style=\"Surround\">\n"
        "<ACESParams gamma=\"1.2\"/>\n</ACES>\n",
        "<Function style=\"HSV_to_RGB\"/>\n",
        "<ACES style=\"Surround\"><ACESParams gamma=\"bad\"/></ACES>\n",
        "<ACES style=\"Surround\"/>\n",
        "<Function style=\"surround\" params=\"0.5\"/>\n",
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        size_t len;
        wrap(buf, &len, cases[i]);
        run_one(out, buf, len);
    }
    free(buf);
}

static void gen_reference(FILE *out) {
    static const char *const bodies[] = {
        "<Reference inBitDepth=\"32f\" outBitDepth=\"32f\" path=\"inner.ctf\"/>\n",
        "<Reference inBitDepth=\"32f\" outBitDepth=\"32f\" path=\"nest.ctf\"/>\n",
        "<Reference inBitDepth=\"32f\" outBitDepth=\"32f\" path=\"missing.ctf\"/>\n",
        "<Reference inBitDepth=\"32f\" outBitDepth=\"32f\"/>\n",
        "<Reference inBitDepth=\"32f\" outBitDepth=\"32f\" path=\"inner.ctf\">\n</Reference>\n"};
    char *buf = malloc(65536);
    for (int k = 0; k < 5; ++k) {
        char body[4096];
        size_t len;
        snprintf(body, sizeof(body), "%s", bodies[k]);
        wrap(buf, &len, body);
        run_one_ref(out, buf, len);
    }
    free(buf);
}

static void gen_halfdomain(FILE *out) {
    char *body = malloc(600000);
    char *buf = malloc(650000);
    int n = snprintf(body, 600000,
                     "<LUT1D inBitDepth=\"16f\" outBitDepth=\"32f\" halfDomain=\"true\">\n"
                     "<Array dim=\"65536 1\">\n");
    for (int i = 0; i < 65536; ++i)
        n += snprintf(body + n, 600000 - n, "%.7g ", (i % 1000) / 1000.0);
    n += snprintf(body + n, 600000 - n, "\n</Array></LUT1D>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(body);
    free(buf);
}

static void gen_rawhalfs(FILE *out) {
    char *body = malloc(600000);
    char *buf = malloc(650000);
    int n = snprintf(body, 600000,
                     "<LUT1D inBitDepth=\"16f\" outBitDepth=\"32f\" rawHalfs=\"true\">\n"
                     "<Array dim=\"4 1\">0 15360 16384 31743</Array></LUT1D>\n");
    size_t len;
    wrap(buf, &len, body);
    run_one(out, buf, len);
    n = snprintf(body, 600000,
                 "<LUT1D inBitDepth=\"16f\" outBitDepth=\"32f\" "
                 "halfDomain=\"true\" rawHalfs=\"true\">\n"
                 "<Array dim=\"65536 1\">\n");
    for (unsigned i = 0; i < 65536; ++i) {
        unsigned v = i >= 0x8000u
            ? (0x8000u | ((i - 0x8000u) + 0x3c00u > 0x7bffu
                          ? 0x7bffu : (i - 0x8000u) + 0x3c00u))
            : (i + 0x3c00u > 0x7bffu ? 0x7bffu : i + 0x3c00u);
        n += snprintf(body + n, 600000 - n, "%u ", v);
    }
    n += snprintf(body + n, 600000 - n, "\n</Array></LUT1D>\n");
    wrap(buf, &len, body);
    run_one(out, buf, len);
    free(body);
    free(buf);
}

int main(int argc, char **argv) {
    FILE *out = stdout;
    if (argc > 1) {
        out = fopen(argv[1], "w");
        if (!out) return 1;
    }
    rng_state = 0xfeedface12345678ULL;
    toc_simd_init();
    /* file map for CLF <Reference> vectors (ClfCheck reads cfile lines) */
    fprintf(out, "cfile inner.ctf ");
    print_hex_src(out, ref_inner_clf, strlen(ref_inner_clf));
    fprintf(out, "\ncfile nest.ctf ");
    print_hex_src(out, ref_nest_clf, strlen(ref_nest_clf));
    fprintf(out, "\n");
    if (argc == 3 && strcmp(argv[2], "--inverse3d") == 0) {
        gen_inverse_lut3d(out);
        return fclose(out) != 0;
    }
    for (int s = 0; s < 72; s++) gen_matrix(out, 0);
    for (int s = 0; s < 8; s++) gen_matrix(out, 1);   /* truncated */
    for (int s = 0; s < 8; s++) gen_matrix(out, 2);   /* bad dim */
    for (int s = 0; s < 60; s++) gen_range(out, (int)(splitmix64() % 5u));
    gen_fixed(out);
    gen_aces2(out);
    gen_deprecated(out);
    for (int s = 0; s < 12; s++) gen_unknown(out);
    for (int s = 0; s < 4; s++) gen_noprocess(out);    /* PARSE */
    for (int s = 0; s < 16; s++) gen_sequence(out);
    for (int s = 0; s < 48; s++) gen_exponent(out, (int)(splitmix64() % 10u));
    for (int s = 0; s < 40; s++) gen_gamma(out, s < 18 ? s : (int)(splitmix64() % 7u));
    for (int s = 0; s < 48; s++) gen_log(out, (int)(splitmix64() % 10u));
    for (int s = 0; s < 40; s++) gen_cdl(out, (int)(splitmix64() % 5u));
    for (int s = 0; s < 48; s++) gen_lut1d(out, (int)(splitmix64() % 7u));
    for (int s = 0; s < 24; s++) gen_lut3d(out, (int)(splitmix64() % 6u));
    for (int s = 0; s < 3; s++) gen_ec(out);
    gen_grading_primary(out);
    gen_grading_curves(out);
    gen_grading_tone(out);
    gen_reference(out);
    gen_halfdomain(out);
    gen_rawhalfs(out);
    gen_inverse_lut1d(out);
    gen_hue_adjust(out);
    gen_inverse_lut3d_errors(out);
    {
        char buf[1024];
        fixed_one(out, buf, "<FixedFunction style=\"RGB_TO_HSV\"/>\n"
                            "<Function style=\"HSV_TO_RGB\"/>\n");
    }
    fclose(out);
    return 0;
}
