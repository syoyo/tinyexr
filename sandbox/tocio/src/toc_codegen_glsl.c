/*
 * tocio - GLSL/WebGL/Vulkan shader codegen. Emits a `vec4 OCIOMain(vec4)`
 * function plus a list of LUT texture descriptors the host uploads, following
 * OpenColorIO's GPU section model. 1D LUTs use an Nx1 sampler2D (portable
 * across ES3.0/330/450); 3D LUTs use sampler3D with hardware trilinear.
 *
 * Reimplemented from OpenColorIO's GPU path (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_codegen_sb.h"
#include "toc_codegen_common.h"

/* A CDL that does not clamp leaves negative values out of the power. */
#define CDL_POW "  c = mix(c, pow(max(c, vec3(0.0)), "
#define CDL_POW_END "), greaterThan(c, vec3(0.0)));\n"

static void emit_f(toc_sb *sb, float v) { cg_sb_decfloat(sb, v); }

static void emit_vec3(toc_sb *sb, float a, float b, float c) {
    cg_sb_puts(sb, "vec3(");
    emit_f(sb, a); cg_sb_putc(sb, ',');
    emit_f(sb, b); cg_sb_putc(sb, ',');
    emit_f(sb, c); cg_sb_putc(sb, ')');
}

static int sh_add_texture(toc_shader *sh, const toc_op *op, int idx) {
    toc_texture_desc *d = cg_shader_push_texture(sh);
    if (!d) return 0;
    /* sampler_name = ociolut<idx> */
    {
        char *p = d->sampler_name;
        const char *pre = "ociolut";
        int i = 0, v = idx;
        char tmp[12];
        int n = 0;
        while (pre[i]) p[i] = pre[i], ++i;
        if (v == 0) tmp[n++] = '0';
        while (v) { tmp[n++] = (char)('0' + v % 10); v /= 10; }
        while (n--) p[i++] = tmp[n];
        p[i] = 0;
    }
    if (op->kind == TOC_OP_LUT1D || op->kind == TOC_OP_LUT1D_HALF) {
        d->dim = TOC_TEX_2D;
        d->width = op->kind == TOC_OP_LUT1D_HALF ? 65536 : op->lut1d.length;
        d->height = 1;
        d->depth = 1;
        d->channels = op->lut1d.channels == 1 ? 1 : 3;
        cg_tex_borrow_lut(d, op);
        d->interp_linear = op->lut1d.interp != TOC_INTERP_NEAREST;
    } else {
        d->dim = TOC_TEX_3D;
        d->width = d->height = d->depth = op->lut3d.size;
        d->channels = 3;
        cg_tex_borrow_lut(d, op);
        d->interp_linear = 1;
    }
    return 1;
}

/* ACES Red Modifier + Gamut Compression as GLSL helper functions (emitted once
 * before OCIOMain when the pipeline uses them). Reproduces the interpreter math
 * with GLSL built-ins. */
static const char *const GLSL_ACES_SRC =
    "float tocRmHue(float r,float g,float b,float iw){\n"
    "  float a=2.0*r-(g+b),bb=1.7320508075688772*(g-b);\n"
    "  float knot=atan(bb,a)*iw+2.0;int j=int(knot);\n"
    "  if(j<0||j>=4)return 0.0;\n"
    "  vec4 c=j==0?vec4(0.25,0.0,0.0,0.0):j==1?vec4(-0.75,0.75,0.75,0.25):\n"
    "          j==2?vec4(0.75,-1.5,0.0,1.0):vec4(-0.25,0.75,-0.75,0.25);\n"
    "  float t=knot-float(j);return c.w+t*(c.z+t*(c.y+t*c.x));}\n"
    "float tocRmSat(vec3 c){float mn=min(c.r,min(c.g,c.b)),mx=max(c.r,max(c.g,c.b));\n"
    "  return (max(1e-10,mx)-max(1e-10,mn))/max(1e-2,mx);}\n"
    "vec3 tocRedmod(vec3 c,float scale,float pivot,float iw,bool inv,bool hr){\n"
    "  float fH=tocRmHue(c.r,c.g,c.b,iw);if(fH<=0.0)return c;\n"
    "  float r=c.r,g=c.g,b=c.b,oms=1.0-scale,nr;\n"
    "  if(inv){float mc=min(g,b),aa=fH*oms-1.0,bb=r-fH*(pivot+mc)*oms,cc=fH*pivot*mc*oms;\n"
    "    float disc=bb*bb-4.0*aa*cc;nr=disc>=0.0?(-bb-sqrt(disc))/(2.0*aa):r;}\n"
    "  else{float fS=tocRmSat(c);nr=r+fH*fS*(pivot-r)*oms;}\n"
    "  if(!hr)return vec3(nr,g,b);\n"
    "  if(g>=b)g=(g-b)/max(1e-10,r-b)*(nr-b)+b;else b=(b-g)/max(1e-10,r-g)*(nr-g)+g;\n"
    "  return vec3(nr,g,b);}\n"
    "float tocGcOne(float dist,float thr,float scale,float power,bool inv){\n"
    "  float ip=1.0/power,nd,p;\n"
    "  if(inv){if(dist>=thr+scale)return dist;nd=(dist-thr)/scale;p=pow(nd,power);\n"
    "    return thr+scale*pow(-(p/(p-1.0)),ip);}\n"
    "  nd=(dist-thr)/scale;p=pow(nd,power);return thr+scale*nd/pow(1.0+p,ip);}\n"
    "float tocGcApply(float v,float ach,float thr,float scale,float power,bool inv){\n"
    "  if(ach==0.0)return 0.0;float af=abs(ach),dist=(ach-v)/af;\n"
    "  if(dist<thr)return v;return ach-tocGcOne(dist,thr,scale,power,inv)*af;}\n"
    "vec3 tocGamutComp(vec3 c,vec3 thr,vec3 sc,float power,bool inv){\n"
    "  float ach=max(c.r,max(c.g,c.b));\n"
    "  return vec3(tocGcApply(c.r,ach,thr.x,sc.x,power,inv),\n"
    "              tocGcApply(c.g,ach,thr.y,sc.y,power,inv),\n"
    "              tocGcApply(c.b,ach,thr.z,sc.z,power,inv));}\n";

/* gamut-compression scale (codegen-time constant; matches interpreter gc_scale). */
static float glsl_gc_scale(float lim, float thr, float power) {
    float ip, t, d;
    if (lim <= 1.0f || thr >= 1.0f) return 1.0f;
    ip = 1.0f / power;
    t = (lim - thr) / (1.0f - thr);
    d = toc_powf(toc_powf(t, power) - 1.0f, ip);
    return (d != 0.0f) ? (lim - thr) / d : 1.0f;
}


static const char *const GLSL_HUE_DW3 =
    "float tc_pick3(vec3 v,int k){return k==0?v.r:(k==1?v.g:v.b);}\n"
    "vec3 tc_hue_dw3(vec3 inC,vec3 outC){int mx,md,mn;float oc,hf,nc;"
    "if(inC.r>inC.g){if(inC.g>inC.b){mx=0;md=1;mn=2;}"
    "else if(inC.r>inC.b){mx=0;md=2;mn=1;}else{mx=2;md=0;mn=1;}}"
    "else{if(inC.g>inC.b){if(inC.r>inC.b){mx=1;md=0;mn=2;}"
    "else{mx=1;md=2;mn=0;}}else{mx=2;md=1;mn=0;}}"
    "oc=tc_pick3(inC,mx)-tc_pick3(inC,mn);"
    "hf=oc==0.0?0.0:(tc_pick3(inC,md)-tc_pick3(inC,mn))/oc;"
    "nc=tc_pick3(outC,mx)-tc_pick3(outC,mn);"
    "outC[md]=hf*nc+tc_pick3(outC,mn);return outC;}\n";

static const char *const GLSL_LUT1D_HALF =
    "float tc_half_f32(uint h){uint s=(h>>15)&1u,e=(h>>10)&31u,m=h&1023u;"
    "if(e==0u){float f=float(m)*5.9604644775390625e-8;return s!=0u?-f:f;}"
    "return uintBitsToFloat((s<<31)|((e+112u)<<23)|(m<<13));}\n"
    "uint tc_half_floor(float x){uint u=floatBitsToUint(x)&0x7fffffffu;"
    "uint ef=(u>>23)&0xffu;int e=int(ef)-127;uint mant=u&0x7fffffu;"
    "if(ef==255u||e>15)return 0x7bffu;"
    "if(e>=-14)return uint((e+15)<<10)|(mant>>13);"
    "if(e<-25)return 0u;uint sh=uint(-e-1);if(sh>23u)return 0u;"
    "return (mant|0x800000u)>>sh;}\n";

toc_result toc_emit_glsl(const toc_op_list *_Nullable ops, toc_glsl_target target,
                         const toc_allocator *_Nullable a, toc_shader *_Nullable out) {
    toc_sb sb;
    size_t k;
    int tex_idx = 0, need_hue = 0, need_half = 0;
    int vulkan = (target == TOC_GLSL_VULKAN450);
    if (!ops || !out) return TOC_ERROR_INVALID_ARGUMENT;
    const toc_op *opv = toc_sc_ops(ops, toc_sc_op_count(ops));
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        if (op->kind == TOC_OP_LUT1D || op->kind == TOC_OP_LUT1D_HALF) {
            if (op->lut1d.hue_adjust) need_hue = 1;
            if (op->kind == TOC_OP_LUT1D_HALF) need_half = 1;
        }
    }
    const toc_allocator *al = a ? a : cg_default_allocator();
    cg_shader_init(out, al);
    cg_sb_init(&sb, al);

    cg_sb_puts(&sb, "#version ");
    cg_sb_puts(&sb, target == TOC_GLSL_ES30 ? "300 es"
                     : target == TOC_GLSL_330 ? "330" : "450");
    cg_sb_putc(&sb, '\n');
    if (target == TOC_GLSL_ES30)
        cg_sb_puts(&sb, "precision highp float;\n");
    if (target == TOC_GLSL_ES30 && need_half)
        cg_sb_puts(&sb, "precision highp int;\n");
    if (target == TOC_GLSL_ES30)
        cg_sb_puts(&sb, "precision highp sampler3D;\n");
    cg_sb_puts(&sb,
                "// Generated by tocio. SPDX-License-Identifier: BSD-3-Clause\n"
                "// Color pipeline reimplemented from OpenColorIO "
                "(BSD-3-Clause).\n");
    if (need_hue) cg_sb_puts(&sb, GLSL_HUE_DW3);
    if (need_half) cg_sb_puts(&sb, GLSL_LUT1D_HALF);

    /* sampler declarations (one per LUT op) */
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        const char *__null_terminated styp;
        if (op->kind != TOC_OP_LUT1D && op->kind != TOC_OP_LUT1D_HALF &&
            op->kind != TOC_OP_LUT3D) continue;
        styp = (op->kind == TOC_OP_LUT3D) ? "sampler3D" : "sampler2D";
        if (vulkan) {
            cg_sb_puts(&sb, "layout(binding=");
            cg_sb_int(&sb, tex_idx);
            cg_sb_puts(&sb, ") ");
        }
        cg_sb_puts(&sb, "uniform ");
        cg_sb_puts(&sb, styp);
        cg_sb_puts(&sb, " ociolut");
        cg_sb_int(&sb, tex_idx);
        cg_sb_puts(&sb, ";\n");
        if (!sh_add_texture(out, op, tex_idx)) { cg_sb_free(&sb); return TOC_ERROR_OUT_OF_MEMORY; }
        ++tex_idx;
    }

    /* ACES Red-Mod / Gamut-Comp helper functions, if the pipeline uses them. */
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        int s = op->u.fixedfunc.style;
        if (op->kind == TOC_OP_FIXEDFUNC &&
            ((s >= TOC_FF_ACES_RED_MOD_03 && s <= TOC_FF_ACES_RED_MOD_10_INV) ||
             s == TOC_FF_ACES_GAMUTCOMP13 || s == TOC_FF_ACES_GAMUTCOMP13_INV)) {
            cg_sb_puts(&sb, GLSL_ACES_SRC);
            break;
        }
    }

    toc_emit_aces_prelude(&sb, TOC_DIALECT_GLSL, opv, toc_sc_op_count(ops));

    cg_sb_puts(&sb, "vec4 OCIOMain(vec4 inPixel){\n  vec4 v = inPixel;\n");
    tex_idx = 0;
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        switch (op->kind) {
            case TOC_OP_MATRIX: {
                const float *m = op->u.matrix.m, *o = op->u.matrix.off;
                int i;
                cg_sb_puts(&sb, "  v = mat4(");
                for (i = 0; i < 16; ++i) {
                    if (i) cg_sb_putc(&sb, ',');
                    emit_f(&sb, m[i]); /* GLSL mat4 is column-major == our m */
                }
                cg_sb_puts(&sb, ") * v + vec4(");
                emit_f(&sb, o[0]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[1]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[2]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[3]); cg_sb_puts(&sb, ");\n");
                break;
            }
            case TOC_OP_RANGE: {
                const float *s = op->u.range.scale, *o = op->u.range.offset;
                cg_sb_puts(&sb, "  v = v * vec4(");
                emit_f(&sb, s[0]); cg_sb_putc(&sb, ',');
                emit_f(&sb, s[1]); cg_sb_putc(&sb, ',');
                emit_f(&sb, s[2]); cg_sb_putc(&sb, ',');
                emit_f(&sb, s[3]); cg_sb_puts(&sb, ") + vec4(");
                emit_f(&sb, o[0]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[1]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[2]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[3]); cg_sb_puts(&sb, ");\n");
                if (op->u.range.clamp_lo || op->u.range.clamp_hi) {
                    int c;
                    cg_sb_puts(&sb, "  v = clamp(v, vec4(");
                    for (c = 0; c < 4; ++c) {
                        if (c) cg_sb_putc(&sb, ',');
                        emit_f(&sb, op->u.range.clamp_lo ? op->u.range.min[c] : -1e30f);
                    }
                    cg_sb_puts(&sb, "), vec4(");
                    for (c = 0; c < 4; ++c) {
                        if (c) cg_sb_putc(&sb, ',');
                        emit_f(&sb, op->u.range.clamp_hi ? op->u.range.max[c] : 1e30f);
                    }
                    cg_sb_puts(&sb, "));\n");
                }
                break;
            }
            case TOC_OP_EXPONENT:
                cg_sb_puts(&sb, op->u.exponent.mirror == 2
                                     ? "  v.rgb = mix(v.rgb, pow(max(v.rgb, vec3(0.0)), "
                                 : op->u.exponent.mirror
                                     ? "  v.rgb = sign(v.rgb) * pow(abs(v.rgb), "
                                     : "  v.rgb = pow(max(v.rgb, vec3(0.0)), ");
                emit_vec3(&sb, op->u.exponent.e[0], op->u.exponent.e[1],
                          op->u.exponent.e[2]);
                cg_sb_puts(&sb, op->u.exponent.mirror == 2
                                     ? "), greaterThan(v.rgb, vec3(0.0)));\n"
                                     : ");\n");
                break;
            case TOC_OP_LOG:
            case TOC_OP_LOG_CAMERA:
                toc_emit_shader_log(&sb, TOC_DIALECT_GLSL, op);
                break;
            case TOC_OP_EXP_LINEAR: {
                /* MonCurve on RGB (alpha preserved): power above the breakpoint,
                 * linear below, selected per channel. */
                const float *sc = op->u.exp_linear.scale, *of = op->u.exp_linear.offset;
                const float *gm = op->u.exp_linear.gamma, *bk = op->u.exp_linear.breakpoint;
                const float *sl = op->u.exp_linear.slope;
                int mir = op->u.exp_linear.mirror;
                if (mir) cg_sb_puts(&sb, "  { vec3 _s = sign(v.rgb); v.rgb = abs(v.rgb);\n");
                if (!op->u.exp_linear.inverse) {
                    cg_sb_puts(&sb, "  v.rgb = mix(v.rgb * ");
                    emit_vec3(&sb, sl[0], sl[1], sl[2]);
                    cg_sb_puts(&sb, ", pow(v.rgb * ");
                    emit_vec3(&sb, sc[0], sc[1], sc[2]);
                    cg_sb_puts(&sb, " + ");
                    emit_vec3(&sb, of[0], of[1], of[2]);
                    cg_sb_puts(&sb, ", ");
                    emit_vec3(&sb, gm[0], gm[1], gm[2]);
                    cg_sb_puts(&sb, "), greaterThan(v.rgb, ");
                    emit_vec3(&sb, bk[0], bk[1], bk[2]);
                    cg_sb_puts(&sb, "));\n");
                } else {
                    cg_sb_puts(&sb, "  v.rgb = mix(v.rgb / ");
                    emit_vec3(&sb, sl[0], sl[1], sl[2]);
                    cg_sb_puts(&sb, ", (pow(v.rgb, ");
                    emit_vec3(&sb, 1.0f / gm[0], 1.0f / gm[1], 1.0f / gm[2]);
                    cg_sb_puts(&sb, ") - ");
                    emit_vec3(&sb, of[0], of[1], of[2]);
                    cg_sb_puts(&sb, ") / ");
                    emit_vec3(&sb, sc[0], sc[1], sc[2]);
                    cg_sb_puts(&sb, ", greaterThan(v.rgb, ");
                    emit_vec3(&sb, bk[0] * sl[0], bk[1] * sl[1], bk[2] * sl[2]);
                    cg_sb_puts(&sb, "));\n");
                }
                if (mir) cg_sb_puts(&sb, "  v.rgb *= _s; }\n");
                break;
            }
            case TOC_OP_CDL: {
                const float *L = op->u.cdl.luma;
                float lr = L[0], lg = L[1], lb = L[2];
                if (lr == 0 && lg == 0 && lb == 0) {
                    lr = 0.2126f; lg = 0.7152f; lb = 0.0722f;
                }
                if (op->u.cdl.inverse) {
                    float sat = op->u.cdl.saturation;
                    float p0 = op->u.cdl.power[0], p1 = op->u.cdl.power[1],
                          p2 = op->u.cdl.power[2];
                    float s0 = op->u.cdl.slope[0], s1 = op->u.cdl.slope[1],
                          s2 = op->u.cdl.slope[2];
                    cg_sb_puts(&sb, "  { vec3 c = v.rgb;\n  float L = dot(c, ");
                    emit_vec3(&sb, lr, lg, lb);
                    cg_sb_puts(&sb, ");\n  c = L + (c - L) * ");
                    emit_f(&sb, sat != 0.0f ? 1.0f / sat : 0.0f);
                    cg_sb_puts(&sb, ";\n");
                    if (op->u.cdl.clamp)
                        cg_sb_puts(&sb, "  c = clamp(c, 0.0, 1.0);\n");
                    cg_sb_puts(&sb, op->u.cdl.clamp ? "  c = pow(c, " : CDL_POW);
                    emit_vec3(&sb, p0 != 0.0f ? 1.0f / p0 : 1.0f,
                              p1 != 0.0f ? 1.0f / p1 : 1.0f,
                              p2 != 0.0f ? 1.0f / p2 : 1.0f);
                    cg_sb_puts(&sb, op->u.cdl.clamp ? ");\n" : CDL_POW_END);
                    cg_sb_puts(&sb, "  c = (c - ");
                    emit_vec3(&sb, op->u.cdl.offset[0], op->u.cdl.offset[1],
                              op->u.cdl.offset[2]);
                    cg_sb_puts(&sb, ") * ");
                    emit_vec3(&sb, s0 != 0.0f ? 1.0f / s0 : 1.0f,
                              s1 != 0.0f ? 1.0f / s1 : 1.0f,
                              s2 != 0.0f ? 1.0f / s2 : 1.0f);
                    cg_sb_puts(&sb, ";\n  v.rgb = c; }\n");
                    break;
                }
                cg_sb_puts(&sb, "  { vec3 c = v.rgb * ");
                emit_vec3(&sb, op->u.cdl.slope[0], op->u.cdl.slope[1],
                          op->u.cdl.slope[2]);
                cg_sb_puts(&sb, " + ");
                emit_vec3(&sb, op->u.cdl.offset[0], op->u.cdl.offset[1],
                          op->u.cdl.offset[2]);
                cg_sb_puts(&sb, ";\n");
                if (op->u.cdl.clamp)
                    cg_sb_puts(&sb, "  c = clamp(c, 0.0, 1.0);\n");
                cg_sb_puts(&sb, op->u.cdl.clamp ? "  c = pow(c, " : CDL_POW);
                emit_vec3(&sb, op->u.cdl.power[0], op->u.cdl.power[1],
                          op->u.cdl.power[2]);
                cg_sb_puts(&sb, op->u.cdl.clamp ? ");\n" : CDL_POW_END);
                cg_sb_puts(&sb, "  float L = dot(c, ");
                emit_vec3(&sb, lr, lg, lb);
                cg_sb_puts(&sb, ");\n  c = L + ");
                emit_f(&sb, op->u.cdl.saturation);
                cg_sb_puts(&sb, " * (c - L);\n");
                if (op->u.cdl.clamp)
                    cg_sb_puts(&sb, "  c = clamp(c, 0.0, 1.0);\n");
                cg_sb_puts(&sb, "  v.rgb = c; }\n");
                break;
            }
            case TOC_OP_LUT1D: {
                int N = op->lut1d.length, ch;
                if (op->lut1d.hue_adjust) cg_sb_puts(&sb, "  vec3 inC=v.rgb;\n");
                static const char *__null_terminated const comp[3] = {"r", "g", "b"};
                float dmin = op->lut1d.domain_min, dmax = op->lut1d.domain_max;
                for (ch = 0; ch < 3; ++ch) {
                    cg_sb_puts(&sb, "  v.");
                    cg_sb_puts(&sb, comp[ch]);
                    cg_sb_puts(&sb, " = texture(ociolut");
                    cg_sb_int(&sb, tex_idx);
                    cg_sb_puts(&sb, ", vec2((clamp((v.");
                    cg_sb_puts(&sb, comp[ch]);
                    cg_sb_puts(&sb, " - ");
                    emit_f(&sb, dmin);
                    cg_sb_puts(&sb, ") / ");
                    emit_f(&sb, dmax - dmin);
                    cg_sb_puts(&sb, ", 0.0, 1.0) * ");
                    emit_f(&sb, (float)(N - 1));
                    cg_sb_puts(&sb, " + 0.5) / ");
                    emit_f(&sb, (float)N);
                    cg_sb_puts(&sb, ", 0.5)).");
                    cg_sb_puts(&sb, op->lut1d.channels == 1 ? "r" : comp[ch]);
                    cg_sb_puts(&sb, ";\n");
                }
                if (op->lut1d.hue_adjust)
                    cg_sb_puts(&sb, "  v.rgb=tc_hue_dw3(inC,v.rgb);\n");
                ++tex_idx;
                break;
            }
            case TOC_OP_LUT1D_HALF: {
                int ch;
                if (op->lut1d.length != 65536) { cg_sb_free(&sb); return TOC_ERROR_UNSUPPORTED; }
                cg_sb_puts(&sb, "  { vec3 inC=v.rgb, v2;\n");
                cg_sb_puts(&sb, "  float x=v.r; uint neg=floatBitsToUint(x)>>31;"
                               "uint h0=tc_half_floor(neg!=0u?-x:x);"
                               "uint b0=neg!=0u?(0x8000u|h0):h0;"
                               "uint b1=neg!=0u?(0x8000u|(h0<0x7bffu?h0+1u:h0)):"
                               "(h0<0x7bffu?h0+1u:h0);"
                               "float v0=tc_half_f32(b0),v1=tc_half_f32(b1);"
                               "float t=(v1!=v0)?(x-v0)/(v1-v0):0.0;"
                               "t=clamp(t,0.0,1.0);"
                               "v.r=texture(ociolut");
                cg_sb_int(&sb, tex_idx);
                cg_sb_puts(&sb, ",vec2((float(b0)+0.5)/65536.0,0.5)).");
                cg_sb_puts(&sb, op->lut1d.channels == 1 ? "r" : "r");
                cg_sb_puts(&sb, "+t*(texture(ociolut");
                cg_sb_int(&sb, tex_idx);
                cg_sb_puts(&sb, ",vec2((float(b1)+0.5)/65536.0,0.5)).");
                cg_sb_puts(&sb, op->lut1d.channels == 1 ? "r" : "r");
                cg_sb_puts(&sb, "-texture(ociolut");
                cg_sb_int(&sb, tex_idx);
                cg_sb_puts(&sb, ",vec2((float(b0)+0.5)/65536.0,0.5)).");
                cg_sb_puts(&sb, op->lut1d.channels == 1 ? "r" : "r");
                cg_sb_puts(&sb, ");\n");
                /* G and B channels use the same half-index rule */
                for (ch = 1; ch < 3; ++ch) {
                    const char *cn = ch == 1 ? "g" : "b";
                    const char *__null_terminated cc =
                        op->lut1d.channels == 1 ? "r" : (ch == 1 ? "g" : "b");
                    cg_sb_puts(&sb, "  x=v."); cg_sb_puts(&sb, cn);
                    cg_sb_puts(&sb, "; neg=floatBitsToUint(x)>>31;"
                                   "h0=tc_half_floor(neg!=0u?-x:x);"
                                   "b0=neg!=0u?(0x8000u|h0):h0;"
                                   "b1=neg!=0u?(0x8000u|(h0<0x7bffu?h0+1u:h0)):"
                                   "(h0<0x7bffu?h0+1u:h0);"
                                   "v0=tc_half_f32(b0);v1=tc_half_f32(b1);"
                                   "t=(v1!=v0)?(x-v0)/(v1-v0):0.0;t=clamp(t,0.0,1.0);"
                                   "v."); cg_sb_puts(&sb, cn);
                    cg_sb_puts(&sb, "=texture(ociolut");
                    cg_sb_int(&sb, tex_idx);
                    cg_sb_puts(&sb, ",vec2((float(b0)+0.5)/65536.0,0.5)).");
                    cg_sb_puts(&sb, cc);
                    cg_sb_puts(&sb, "+t*(texture(ociolut");
                    cg_sb_int(&sb, tex_idx);
                    cg_sb_puts(&sb, ",vec2((float(b1)+0.5)/65536.0,0.5)).");
                    cg_sb_puts(&sb, cc);
                    cg_sb_puts(&sb, "-texture(ociolut");
                    cg_sb_int(&sb, tex_idx);
                    cg_sb_puts(&sb, ",vec2((float(b0)+0.5)/65536.0,0.5)).");
                    cg_sb_puts(&sb, cc);
                    cg_sb_puts(&sb, ");\n");
                }
                if (op->lut1d.hue_adjust)
                    cg_sb_puts(&sb, "  v.rgb=tc_hue_dw3(inC,v.rgb);\n");
                cg_sb_puts(&sb, "  }\n");
                ++tex_idx;
                break;
            }
            case TOC_OP_LUT3D: {
                int N = op->lut3d.size;
                const float *dn = op->lut3d.domain_min;
                const float *dx = op->lut3d.domain_max;
                cg_sb_puts(&sb, "  { vec3 u = clamp((v.rgb - ");
                emit_vec3(&sb, dn[0], dn[1], dn[2]);
                cg_sb_puts(&sb, ") / ");
                emit_vec3(&sb, dx[0] - dn[0], dx[1] - dn[1], dx[2] - dn[2]);
                cg_sb_puts(&sb, ", 0.0, 1.0);\n  v.rgb = texture(ociolut");
                cg_sb_int(&sb, tex_idx);
                cg_sb_puts(&sb, ", (u * ");
                emit_f(&sb, (float)(N - 1));
                cg_sb_puts(&sb, " + 0.5) / ");
                emit_f(&sb, (float)N);
                cg_sb_puts(&sb, ").rgb; }\n");
                ++tex_idx;
                break;
            }
            case TOC_OP_FIXEDFUNC: {
                if (toc_is_aces_emit_op(op)) {
                    toc_emit_aces_op(&sb, TOC_DIALECT_GLSL, opv, k);
                    break;
                }
                int s = op->u.fixedfunc.style;
                if (s == TOC_FF_REC2100_SURROUND ||
                    s == TOC_FF_REC2100_SURROUND_INV) {
                    float g = op->u.fixedfunc.params[0];
                    float e = (s == TOC_FF_REC2100_SURROUND)
                                  ? (g - 1.0f) : (1.0f / g - 1.0f);
                    float mn = (s == TOC_FF_REC2100_SURROUND)
                                   ? TOC_SURROUND_MIN_LUM
                                   : toc_powf(TOC_SURROUND_MIN_LUM, g);
                    cg_sb_puts(&sb, "  { float Y = max(abs(0.2627*v.r+0.6780*v.g+0.0593*v.b),");
                    emit_f(&sb, mn);
                    cg_sb_puts(&sb, ");\n  v.rgb *= pow(Y,");
                    emit_f(&sb, e);
                    cg_sb_puts(&sb, "); }\n");
                } else if (s == TOC_FF_ACES_GLOW03 ||
                           s == TOC_FF_ACES_GLOW10) {
                    float gg = op->u.fixedfunc.params[0];
                    float gm = op->u.fixedfunc.params[1];
                    cg_sb_puts(&sb, "  { float YC=(v.r+v.g+v.b+1.75*sqrt(max(v.b*(v.b-v.g)+v.g*(v.g-v.r)+v.r*(v.r-v.b),0.0)))/3.0;\n"
                                     "  float mn=min(v.r,min(v.g,v.b));float mx=max(v.r,max(v.g,v.b));\n"
                                     "  float sat=(max(1e-10,mx)-max(1e-10,mn))/max(0.01,mx);\n"
                                     "  float x=(sat-0.4)*5.0;float sg=sign(x);float t=max(0.0,1.0-0.5*sg*x);\n"
                                     "  float s=(1.0+sg*(1.0-t*t))*0.5;\n"
                                     "  float GG="); emit_f(&sb, gg); cg_sb_puts(&sb, "*s;\n"
                                     "  float go;\n"
                                     "  if(YC>= "); emit_f(&sb, gm * 2.0f); cg_sb_puts(&sb, ")go=0.0;\n"
                                     "  else if(YC<= "); emit_f(&sb, gm * 2.0f / 3.0f); cg_sb_puts(&sb, ")go=GG;\n"
                                     "  else go=GG*("); emit_f(&sb, gm); cg_sb_puts(&sb, "/YC-0.5);\n"
                                     "  v.rgb *= 1.0+go; }\n");
                } else if (s == TOC_FF_ACES_GLOW03_INV ||
                           s == TOC_FF_ACES_GLOW10_INV) {
                    float gg = op->u.fixedfunc.params[0];
                    float gm = op->u.fixedfunc.params[1];
                    cg_sb_puts(&sb, "  { float YC=(v.r+v.g+v.b+1.75*sqrt(max(v.b*(v.b-v.g)+v.g*(v.g-v.r)+v.r*(v.r-v.b),0.0)))/3.0;\n"
                                     "  float mn=min(v.r,min(v.g,v.b));float mx=max(v.r,max(v.g,v.b));\n"
                                     "  float sat=(max(1e-10,mx)-max(1e-10,mn))/max(0.01,mx);\n"
                                     "  float x=(sat-0.4)*5.0;float sg=sign(x);float t=max(0.0,1.0-0.5*sg*x);\n"
                                     "  float s=(1.0+sg*(1.0-t*t))*0.5;\n"
                                     "  float GG="); emit_f(&sb, gg); cg_sb_puts(&sb, "*s;\n"
                                     "  float go;\n"
                                     "  if(YC>= "); emit_f(&sb, gm * 2.0f); cg_sb_puts(&sb, ")go=0.0;\n"
                                     "  else if(YC<= "); emit_f(&sb, (1.0f + gg) * gm * 2.0f / 3.0f); cg_sb_puts(&sb, ")go=-GG/(1.0+GG);\n"
                                     "  else go=GG*("); emit_f(&sb, gm); cg_sb_puts(&sb, "/YC-0.5)/(GG*0.5-1.0);\n"
                                     "  v.rgb *= 1.0+go; }\n");
                } else if (s == TOC_FF_ACES_DARKTODIM10) {
                    float g = op->u.fixedfunc.params[0];
                    cg_sb_puts(&sb, "  { float Y=max(1e-10,0.27222872*v.r+0.67408177*v.g+0.05368952*v.b);\n"
                                     "  v.rgb *= pow(Y,");
                    emit_f(&sb, g - 1.0f);
                    cg_sb_puts(&sb, "); }\n");
                } else if (s == TOC_FF_ACES_DARKTODIM10_INV) {
                    float g = op->u.fixedfunc.params[0];
                    cg_sb_puts(&sb, "  { float Y=max(1e-10,0.27222872*v.r+0.67408177*v.g+0.05368952*v.b);\n"
                                     "  v.rgb *= pow(Y,");
                    emit_f(&sb, 1.0f / g - 1.0f);
                    cg_sb_puts(&sb, "); }\n");
                } else if (s == TOC_FF_ACES_RED_MOD_03 ||
                           s == TOC_FF_ACES_RED_MOD_03_INV ||
                           s == TOC_FF_ACES_RED_MOD_10 ||
                           s == TOC_FF_ACES_RED_MOD_10_INV) {
                    int is03 = (s == TOC_FF_ACES_RED_MOD_03 ||
                                s == TOC_FF_ACES_RED_MOD_03_INV);
                    int inv = (s == TOC_FF_ACES_RED_MOD_03_INV ||
                               s == TOC_FF_ACES_RED_MOD_10_INV);
                    cg_sb_puts(&sb, "  v.rgb = tocRedmod(v.rgb, ");
                    emit_f(&sb, is03 ? 0.85f : 0.82f);
                    cg_sb_puts(&sb, ", 0.03, ");
                    emit_f(&sb, is03 ? 1.9098593171027443f : 1.6976527263135504f);
                    cg_sb_puts(&sb, inv ? ", true" : ", false");
                    cg_sb_puts(&sb, is03 ? ", true);\n" : ", false);\n");
                } else if (s == TOC_FF_ACES_GAMUTCOMP13 ||
                           s == TOC_FF_ACES_GAMUTCOMP13_INV) {
                    const float *pp = op->u.fixedfunc.params;
                    float pw = pp[6];
                    int inv = (s == TOC_FF_ACES_GAMUTCOMP13_INV);
                    cg_sb_puts(&sb, "  v.rgb = tocGamutComp(v.rgb, vec3(");
                    emit_f(&sb, pp[3]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, pp[4]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, pp[5]); cg_sb_puts(&sb, "), vec3(");
                    emit_f(&sb, glsl_gc_scale(pp[0], pp[3], pw)); cg_sb_putc(&sb, ',');
                    emit_f(&sb, glsl_gc_scale(pp[1], pp[4], pw)); cg_sb_putc(&sb, ',');
                    emit_f(&sb, glsl_gc_scale(pp[2], pp[5], pw)); cg_sb_puts(&sb, "), ");
                    emit_f(&sb, pw);
                    cg_sb_puts(&sb, inv ? ", true);\n" : ", false);\n");
                } else if (toc_emit_shader_color(&sb, s)) {
                    /* done */
                } else if (s == TOC_FF_LIN_TO_PQ) {
                    cg_sb_puts(&sb,
                        "  { vec3 Lm=pow(abs(v.rgb)*0.01,vec3(0.1593017578125));\n"
                        "  v.rgb=sign(v.rgb)*pow((0.8359375+18.8515625*Lm)/(1.0+18.6875*Lm),vec3(78.84375)); }\n");
                } else if (s == TOC_FF_PQ_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { vec3 Np=pow(min(abs(v.rgb),vec3(1.6)),vec3(0.012683313));\n"
                        "  vec3 nu=max(Np-0.8359375,vec3(0.0)),de=18.8515625-18.6875*Np;\n"
                        "  v.rgb=sign(v.rgb)*min(pow(nu/de,vec3(6.2773946))*100.0,vec3(65504.0)); }\n");
                } else if (s == TOC_FF_LIN_TO_HLG) {
                    cg_sb_puts(&sb,
                        "  { vec3 e=abs(v.rgb);\n"
                        "  v.rgb=sign(v.rgb)*mix(0.17883277*log(max(12.0*e-0.28466892,1e-10))+0.55991073,\n"
                        "            sqrt(3.0*e), lessThanEqual(e,vec3(0.083333333))); }\n");
                } else if (s == TOC_FF_HLG_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { vec3 e=abs(v.rgb);\n"
                        "  v.rgb=sign(v.rgb)*mix((exp((e-0.55991073)/0.17883277)+0.28466892)/12.0,\n"
                        "            e*e/3.0, lessThanEqual(e,vec3(0.5))); }\n");
                } else if (s == TOC_FF_LIN_TO_APPLE_LOG) {
                    cg_sb_puts(&sb,
                        "  { vec3 e=v.rgb,p=max(e+0.05641088,vec3(0.0));\n"
                        "  v.rgb=mix(0.08550479*log2(max(e+0.00964052,vec3(1e-10)))+0.69336945,\n"
                        "            47.28711236*p*p, lessThanEqual(e,vec3(0.01))); }\n");
                } else if (s == TOC_FF_APPLE_LOG_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { vec3 e=max(v.rgb,vec3(0.0));\n"
                        "  v.rgb=mix(exp2(min((e-0.69336945)/0.08550479,vec3(120.0)))-0.00964052,\n"
                        "            sqrt(e/47.28711236)-0.05641088, lessThanEqual(e,vec3(0.208555316))); }\n");
                } else if (s == TOC_FF_LIN_TO_CANON_LOG2) {
                    cg_sb_puts(&sb,
                        "  v.rgb=sign(v.rgb)*0.0726568315*log2(1.0+abs(v.rgb)*96.7770833)+0.092864125;\n");
                } else if (s == TOC_FF_CANON_LOG2_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { vec3 d=v.rgb-0.092864125;\n"
                        "  v.rgb=sign(d)*(exp2(abs(d)*13.7633307)-1.0)/96.7770833; }\n");
                } else if (s == TOC_FF_LIN_TO_CANON_LOG3) {
                    cg_sb_puts(&sb,
                        "  { vec3 a=abs(v.rgb);\n"
                        "  v.rgb=sign(v.rgb)*mix(0.11055882*log2(1.0+a*16.6480556)-0.00271682,\n"
                        "            a*2.19497756, lessThanEqual(a,vec3(0.0126)))+0.12512219; }\n");
                } else if (s == TOC_FF_CANON_LOG3_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { vec3 d=v.rgb-0.12512219,a=abs(d);\n"
                        "  v.rgb=sign(d)*mix((exp2((a+0.00271682)*9.04495906)-1.0)/16.6480556,\n"
                        "            a/2.19497756, lessThanEqual(a,vec3(0.02765672))); }\n");
                } else if (s == TOC_FF_LIN_TO_ADX) {
                    cg_sb_puts(&sb,
                        "  { vec3 y=min(log2(max(v.rgb,vec3(1e-10)))*0.301029996,vec3(4.8162678)),d=vec3(-1.0);\n"
                        "  d=max(d,(y-(-6.0))/16.3914068+(-0.19));\n"
                        "  d=max(d,(y-(-2.72171865))/11.1111111+(0.01));\n"
                        "  d=max(d,(y-(-2.52171864))/7.69230769+(0.028));\n"
                        "  d=max(d,(y-(-2.32171864))/4.87804878+(0.054));\n"
                        "  d=max(d,(y-(-2.12171865))/4.0+(0.095));\n"
                        "  d=max(d,(y-(-1.92171864))/2.66666667+(0.145));\n"
                        "  d=max(d,(y-(-1.72171864))/2.5+(0.22));\n"
                        "  d=max(d,(y-(-1.52171864))/2.0+(0.3));\n"
                        "  d=max(d,(y-(-1.12171865))/1.95172968+(0.5));\n"
                        "  d=max(d,(y-(-0.926545677))/1.81818182+(0.6));\n"
                        "  v.rgb=d; }\n");
                } else if (s == TOC_FF_ADX_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { vec3 d=v.rgb,y=vec3(4.8162678);\n"
                        "  y=min(y,(d-(-0.19))*16.3914068+(-6.0));\n"
                        "  y=min(y,(d-(0.01))*11.1111111+(-2.72171865));\n"
                        "  y=min(y,(d-(0.028))*7.69230769+(-2.52171864));\n"
                        "  y=min(y,(d-(0.054))*4.87804878+(-2.32171864));\n"
                        "  y=min(y,(d-(0.095))*4.0+(-2.12171865));\n"
                        "  y=min(y,(d-(0.145))*2.66666667+(-1.92171864));\n"
                        "  y=min(y,(d-(0.22))*2.5+(-1.72171864));\n"
                        "  y=min(y,(d-(0.3))*2.0+(-1.52171864));\n"
                        "  y=min(y,(d-(0.5))*1.95172968+(-1.12171865));\n"
                        "  y=min(y,(d-(0.6))*1.81818182+(-0.926545677));\n"
                        "  v.rgb=exp2(max(y,vec3(-10.0))*3.32192809); }\n");
                }
                break;
            }
            case TOC_OP_CURVE:
            case TOC_OP_ACES_OUTPUT:
                toc_emit_aces_op(&sb, TOC_DIALECT_GLSL, opv, k);
                break;
            case TOC_OP_NOOP: break;
            default: /* never leave an op out silently */
                cg_sb_free(&sb);
                cg_shader_release(out);
                return TOC_ERROR_UNSUPPORTED;
        }
    }
    cg_sb_puts(&sb, "  return v;\n}\n");
    if (sb.oom) { cg_sb_free(&sb); cg_shader_release(out); return TOC_ERROR_OUT_OF_MEMORY; }
    return cg_shader_take_source(out, &sb) ? TOC_SUCCESS : TOC_ERROR_OUT_OF_MEMORY;
}

void toc_shader_free(toc_shader *_Nullable sh) {
    if (!sh) return;
    cg_shader_release(sh);
}
