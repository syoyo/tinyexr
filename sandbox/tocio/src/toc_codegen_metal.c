/*
 * tocio - Metal Shading Language (MSL) codegen for macOS/iOS GPU processing.
 * Emits a `float4 OCIOMain(float4 inPixel, <LUT textures>)` helper function plus
 * a list of LUT texture descriptors the host uploads and binds (mirrors the GLSL
 * backend / OpenColorIO's GPU model). LUT textures are appended as function
 * arguments; an in-shader `constexpr sampler` does the filtering.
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
#define CDL_POW "  c = select(c, pow(max(c, float3(0.0)), "
#define CDL_POW_END "), c > float3(0.0));\n"

static void emit_f(toc_sb *sb, float v) { cg_sb_decfloat(sb, v); }

static void emit_f3(toc_sb *sb, float a, float b, float c) {
    cg_sb_puts(sb, "float3(");
    emit_f(sb, a); cg_sb_putc(sb, ',');
    emit_f(sb, b); cg_sb_putc(sb, ',');
    emit_f(sb, c); cg_sb_putc(sb, ')');
}

static int mtl_add_texture(toc_shader *sh, const toc_op *op, int idx) {
    toc_texture_desc *d = cg_shader_push_texture(sh);
    if (!d) return 0;
    { /* sampler_name = ociolut<idx> */
        char *p = d->sampler_name;
        const char *pre = "ociolut";
        int i = 0, v = idx, n = 0;
        char tmp[12];
        while (pre[i]) { p[i] = pre[i]; ++i; }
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

/* ACES Red Modifier + Gamut Compression as MSL helper functions. */
static const char *const METAL_ACES_SRC =
    "static float tocRmHue(float r,float g,float b,float iw){\n"
    "  float a=2.0*r-(g+b),bb=1.7320508075688772*(g-b);\n"
    "  float knot=atan2(bb,a)*iw+2.0;int j=int(knot);\n"
    "  if(j<0||j>=4)return 0.0;\n"
    "  float4 c=j==0?float4(0.25,0.0,0.0,0.0):j==1?float4(-0.75,0.75,0.75,0.25):\n"
    "          j==2?float4(0.75,-1.5,0.0,1.0):float4(-0.25,0.75,-0.75,0.25);\n"
    "  float t=knot-float(j);return c.w+t*(c.z+t*(c.y+t*c.x));}\n"
    "static float tocRmSat(float3 c){float mn=min(c.r,min(c.g,c.b)),mx=max(c.r,max(c.g,c.b));\n"
    "  return (max(1e-10,mx)-max(1e-10,mn))/max(1e-2,mx);}\n"
    "static float3 tocRedmod(float3 c,float scale,float pivot,float iw,bool inv,bool hr){\n"
    "  float fH=tocRmHue(c.r,c.g,c.b,iw);if(fH<=0.0)return c;\n"
    "  float r=c.r,g=c.g,b=c.b,oms=1.0-scale,nr;\n"
    "  if(inv){float mc=min(g,b),aa=fH*oms-1.0,bb=r-fH*(pivot+mc)*oms,cc=fH*pivot*mc*oms;\n"
    "    float disc=bb*bb-4.0*aa*cc;nr=disc>=0.0?(-bb-sqrt(disc))/(2.0*aa):r;}\n"
    "  else{float fS=tocRmSat(c);nr=r+fH*fS*(pivot-r)*oms;}\n"
    "  if(!hr)return float3(nr,g,b);\n"
    "  if(g>=b)g=(g-b)/max(1e-10,r-b)*(nr-b)+b;else b=(b-g)/max(1e-10,r-g)*(nr-g)+g;\n"
    "  return float3(nr,g,b);}\n"
    "static float tocGcOne(float dist,float thr,float scale,float power,bool inv){\n"
    "  float ip=1.0/power,nd,p;\n"
    "  if(inv){if(dist>=thr+scale)return dist;nd=(dist-thr)/scale;p=pow(nd,power);\n"
    "    return thr+scale*pow(-(p/(p-1.0)),ip);}\n"
    "  nd=(dist-thr)/scale;p=pow(nd,power);return thr+scale*nd/pow(1.0+p,ip);}\n"
    "static float tocGcApply(float v,float ach,float thr,float scale,float power,bool inv){\n"
    "  if(ach==0.0)return 0.0;float af=abs(ach),dist=(ach-v)/af;\n"
    "  if(dist<thr)return v;return ach-tocGcOne(dist,thr,scale,power,inv)*af;}\n"
    "static float3 tocGamutComp(float3 c,float3 thr,float3 sc,float power,bool inv){\n"
    "  float ach=max(c.r,max(c.g,c.b));\n"
    "  return float3(tocGcApply(c.r,ach,thr.x,sc.x,power,inv),\n"
    "                tocGcApply(c.g,ach,thr.y,sc.y,power,inv),\n"
    "                tocGcApply(c.b,ach,thr.z,sc.z,power,inv));}\n";

static float metal_gc_scale(float lim, float thr, float power) {
    float ip, t, d;
    if (lim <= 1.0f || thr >= 1.0f) return 1.0f;
    ip = 1.0f / power;
    t = (lim - thr) / (1.0f - thr);
    d = toc_powf(toc_powf(t, power) - 1.0f, ip);
    return (d != 0.0f) ? (lim - thr) / d : 1.0f;
}


static const char *const METAL_HUE_DW3 =
    "float mt_pick3(float3 v,int k){return k==0?v.x:(k==1?v.y:v.z);}\n"
    "float3 mt_hue_dw3(float3 inC,float3 outC){int mx,md,mn;float oc,hf,nc;"
    "if(inC.x>inC.y){if(inC.y>inC.z){mx=0;md=1;mn=2;}"
    "else if(inC.x>inC.z){mx=0;md=2;mn=1;}else{mx=2;md=0;mn=1;}}"
    "else{if(inC.y>inC.z){if(inC.x>inC.z){mx=1;md=0;mn=2;}"
    "else{mx=1;md=2;mn=0;}}else{mx=2;md=1;mn=0;}}"
    "oc=mt_pick3(inC,mx)-mt_pick3(inC,mn);"
    "hf=oc==0.0?0.0:(mt_pick3(inC,md)-mt_pick3(inC,mn))/oc;"
    "nc=mt_pick3(outC,mx)-mt_pick3(outC,mn);"
    "outC[md]=hf*nc+mt_pick3(outC,mn);return outC;}\n";

static const char *const METAL_LUT1D_HALF =
    "float mt_half_f32(uint h){uint s=(h>>15)&1u,e=(h>>10)&31u,m=h&1023u;"
    "if(e==0u){float f=float(m)*5.9604644775390625e-8;return s!=0u?-f:f;}"
    "return as<float>((s<<31)|((e+112u)<<23)|(m<<13));}\n"
    "uint mt_half_floor(float x){uint u=as<uint>(x)&0x7fffffffu;"
    "uint ef=(u>>23)&0xffu;int e=int(ef)-127;uint mant=u&0x7fffffu;"
    "if(ef==255u||e>15)return 0x7bffu;"
    "if(e>=-14)return uint((e+15)<<10)|(mant>>13);"
    "if(e<-25)return 0u;uint sh=uint(-e-1);if(sh>23u)return 0u;"
    "return (mant|0x800000u)>>sh;}\n";

toc_result toc_emit_metal(const toc_op_list *_Nullable ops, const toc_allocator *_Nullable a,
                          toc_shader *_Nullable out) {
    toc_sb sb;
    size_t k;
    int tex_idx = 0, has_lut = 0, has_nearest = 0, need_hue = 0, need_half = 0;
    if (!ops || !out) return TOC_ERROR_INVALID_ARGUMENT;
    const toc_op *opv = toc_sc_ops(ops, toc_sc_op_count(ops));
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        if (op->kind == TOC_OP_LUT3D) has_lut = 1;
        else if (op->kind == TOC_OP_LUT1D || op->kind == TOC_OP_LUT1D_HALF) {
            has_lut = 1;
            if (op->lut1d.hue_adjust) need_hue = 1;
            if (op->kind == TOC_OP_LUT1D_HALF) need_half = 1;
            else if (op->lut1d.interp == TOC_INTERP_NEAREST) has_nearest = 1;
        }
    }
    const toc_allocator *al = a ? a : cg_default_allocator();
    cg_shader_init(out, al);
    cg_sb_init(&sb, al);

    cg_sb_puts(&sb,
                "#include <metal_stdlib>\nusing namespace metal;\n"
                "// Generated by tocio. SPDX-License-Identifier: BSD-3-Clause\n"
                "// Color pipeline reimplemented from OpenColorIO (BSD-3-Clause).\n");

    if (need_hue) cg_sb_puts(&sb, METAL_HUE_DW3);
    if (need_half) cg_sb_puts(&sb, METAL_LUT1D_HALF);

    /* ACES Red-Mod / Gamut-Comp helper functions, if the pipeline uses them. */
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        int s = op->u.fixedfunc.style;
        if (op->kind == TOC_OP_FIXEDFUNC &&
            ((s >= TOC_FF_ACES_RED_MOD_03 && s <= TOC_FF_ACES_RED_MOD_10_INV) ||
             s == TOC_FF_ACES_GAMUTCOMP13 || s == TOC_FF_ACES_GAMUTCOMP13_INV)) {
            cg_sb_puts(&sb, METAL_ACES_SRC);
            break;
        }
    }

    toc_emit_aces_prelude(&sb, TOC_DIALECT_METAL, opv, toc_sc_op_count(ops));

    /* Function signature: inPixel + one texture argument per LUT op. */
    cg_sb_puts(&sb, "float4 OCIOMain(float4 inPixel");
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        if (op->kind != TOC_OP_LUT1D && op->kind != TOC_OP_LUT1D_HALF &&
            op->kind != TOC_OP_LUT3D) continue;
        cg_sb_puts(&sb, op->kind == TOC_OP_LUT3D ? ",\n  texture3d<float> ociolut"
                                                  : ",\n  texture2d<float> ociolut");
        cg_sb_int(&sb, tex_idx);
        if (!mtl_add_texture(out, op, tex_idx)) {
            cg_sb_free(&sb); return TOC_ERROR_OUT_OF_MEMORY;
        }
        ++tex_idx;
    }
    cg_sb_puts(&sb, "){\n");
    if (has_lut)
        cg_sb_puts(&sb, "  constexpr sampler ocioL(filter::linear, address::clamp_to_edge);\n");
    if (has_nearest)
        cg_sb_puts(&sb, "  constexpr sampler ocioN(filter::nearest, address::clamp_to_edge);\n");
    cg_sb_puts(&sb, "  float4 v = inPixel;\n");

    tex_idx = 0;
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        switch (op->kind) {
            case TOC_OP_MATRIX: {
                const float *m = op->u.matrix.m, *o = op->u.matrix.off;
                int i;
                cg_sb_puts(&sb, "  v = float4x4(");
                for (i = 0; i < 4; ++i) { /* column-major == our m layout */
                    cg_sb_puts(&sb, i ? ",float4(" : "float4(");
                    emit_f(&sb, m[i * 4 + 0]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, m[i * 4 + 1]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, m[i * 4 + 2]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, m[i * 4 + 3]); cg_sb_putc(&sb, ')');
                }
                cg_sb_puts(&sb, ") * v + float4(");
                emit_f(&sb, o[0]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[1]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[2]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[3]); cg_sb_puts(&sb, ");\n");
                break;
            }
            case TOC_OP_RANGE: {
                const float *s = op->u.range.scale, *o = op->u.range.offset;
                cg_sb_puts(&sb, "  v = v * float4(");
                emit_f(&sb, s[0]); cg_sb_putc(&sb, ',');
                emit_f(&sb, s[1]); cg_sb_putc(&sb, ',');
                emit_f(&sb, s[2]); cg_sb_putc(&sb, ',');
                emit_f(&sb, s[3]); cg_sb_puts(&sb, ") + float4(");
                emit_f(&sb, o[0]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[1]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[2]); cg_sb_putc(&sb, ',');
                emit_f(&sb, o[3]); cg_sb_puts(&sb, ");\n");
                if (op->u.range.clamp_lo || op->u.range.clamp_hi) {
                    int c;
                    cg_sb_puts(&sb, "  v = clamp(v, float4(");
                    for (c = 0; c < 4; ++c) {
                        if (c) cg_sb_putc(&sb, ',');
                        emit_f(&sb, op->u.range.clamp_lo ? op->u.range.min[c] : -1e30f);
                    }
                    cg_sb_puts(&sb, "), float4(");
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
                                     ? "  v.rgb = select(v.rgb, pow(max(v.rgb, float3(0.0)), "
                                 : op->u.exponent.mirror
                                     ? "  v.rgb = sign(v.rgb) * pow(abs(v.rgb), "
                                     : "  v.rgb = pow(max(v.rgb, float3(0.0)), ");
                emit_f3(&sb, op->u.exponent.e[0], op->u.exponent.e[1],
                        op->u.exponent.e[2]);
                cg_sb_puts(&sb, op->u.exponent.mirror == 2
                                     ? "), v.rgb > float3(0.0));\n"
                                     : ");\n");
                break;
            case TOC_OP_LOG:
            case TOC_OP_LOG_CAMERA:
                toc_emit_shader_log(&sb, TOC_DIALECT_METAL, op);
                break;
            case TOC_OP_EXP_LINEAR: {
                /* MonCurve on RGB (alpha preserved); per-channel branch select. */
                const float *sc = op->u.exp_linear.scale, *of = op->u.exp_linear.offset;
                const float *gm = op->u.exp_linear.gamma, *bk = op->u.exp_linear.breakpoint;
                const float *sl = op->u.exp_linear.slope;
                int mir = op->u.exp_linear.mirror;
                if (mir) cg_sb_puts(&sb, "  { float3 _s = sign(v.rgb); v.rgb = abs(v.rgb);\n");
                if (!op->u.exp_linear.inverse) {
                    cg_sb_puts(&sb, "  v.rgb = select(v.rgb * ");
                    emit_f3(&sb, sl[0], sl[1], sl[2]);
                    cg_sb_puts(&sb, ", pow(v.rgb * ");
                    emit_f3(&sb, sc[0], sc[1], sc[2]);
                    cg_sb_puts(&sb, " + ");
                    emit_f3(&sb, of[0], of[1], of[2]);
                    cg_sb_puts(&sb, ", ");
                    emit_f3(&sb, gm[0], gm[1], gm[2]);
                    cg_sb_puts(&sb, "), v.rgb > ");
                    emit_f3(&sb, bk[0], bk[1], bk[2]);
                    cg_sb_puts(&sb, ");\n");
                } else {
                    cg_sb_puts(&sb, "  v.rgb = select(v.rgb / ");
                    emit_f3(&sb, sl[0], sl[1], sl[2]);
                    cg_sb_puts(&sb, ", (pow(v.rgb, ");
                    emit_f3(&sb, 1.0f / gm[0], 1.0f / gm[1], 1.0f / gm[2]);
                    cg_sb_puts(&sb, ") - ");
                    emit_f3(&sb, of[0], of[1], of[2]);
                    cg_sb_puts(&sb, ") / ");
                    emit_f3(&sb, sc[0], sc[1], sc[2]);
                    cg_sb_puts(&sb, ", v.rgb > ");
                    emit_f3(&sb, bk[0] * sl[0], bk[1] * sl[1], bk[2] * sl[2]);
                    cg_sb_puts(&sb, ");\n");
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
                    cg_sb_puts(&sb, "  { float3 c = v.rgb;\n  float L = dot(c, ");
                    emit_f3(&sb, lr, lg, lb);
                    cg_sb_puts(&sb, ");\n  c = L + (c - L) * ");
                    emit_f(&sb, sat != 0.0f ? 1.0f / sat : 0.0f);
                    cg_sb_puts(&sb, ";\n");
                    if (op->u.cdl.clamp)
                        cg_sb_puts(&sb, "  c = clamp(c, 0.0, 1.0);\n");
                    cg_sb_puts(&sb, op->u.cdl.clamp ? "  c = pow(c, " : CDL_POW);
                    emit_f3(&sb, p0 != 0.0f ? 1.0f / p0 : 1.0f,
                            p1 != 0.0f ? 1.0f / p1 : 1.0f,
                            p2 != 0.0f ? 1.0f / p2 : 1.0f);
                    cg_sb_puts(&sb, op->u.cdl.clamp ? ");\n" : CDL_POW_END);
                    cg_sb_puts(&sb, "  c = (c - ");
                    emit_f3(&sb, op->u.cdl.offset[0], op->u.cdl.offset[1],
                            op->u.cdl.offset[2]);
                    cg_sb_puts(&sb, ") * ");
                    emit_f3(&sb, s0 != 0.0f ? 1.0f / s0 : 1.0f,
                            s1 != 0.0f ? 1.0f / s1 : 1.0f,
                            s2 != 0.0f ? 1.0f / s2 : 1.0f);
                    cg_sb_puts(&sb, ";\n  v.rgb = c; }\n");
                    break;
                }
                cg_sb_puts(&sb, "  { float3 c = v.rgb * ");
                emit_f3(&sb, op->u.cdl.slope[0], op->u.cdl.slope[1], op->u.cdl.slope[2]);
                cg_sb_puts(&sb, " + ");
                emit_f3(&sb, op->u.cdl.offset[0], op->u.cdl.offset[1], op->u.cdl.offset[2]);
                cg_sb_puts(&sb, ";\n");
                if (op->u.cdl.clamp)
                    cg_sb_puts(&sb, "  c = clamp(c, 0.0, 1.0);\n");
                cg_sb_puts(&sb, op->u.cdl.clamp ? "  c = pow(c, " : CDL_POW);
                emit_f3(&sb, op->u.cdl.power[0], op->u.cdl.power[1], op->u.cdl.power[2]);
                cg_sb_puts(&sb, op->u.cdl.clamp ? ");\n" : CDL_POW_END);
                cg_sb_puts(&sb, "  float L = dot(c, ");
                emit_f3(&sb, lr, lg, lb);
                cg_sb_puts(&sb, ");\n  c = L + ");
                emit_f(&sb, op->u.cdl.saturation);
                cg_sb_puts(&sb, " * (c - L);\n");
                if (op->u.cdl.clamp)
                    cg_sb_puts(&sb, "  c = clamp(c, 0.0, 1.0);\n");
                cg_sb_puts(&sb, "  v.rgb = c; }\n");
                break;
            }
            case TOC_OP_LUT1D:
            case TOC_OP_LUT1D_HALF: {
                int N = op->lut1d.length, ch;
                static const char *__null_terminated const comp[3] = {"r", "g", "b"};
                float dmin = op->lut1d.domain_min, dmax = op->lut1d.domain_max;
                const char *__null_terminated samp =
                    (op->kind == TOC_OP_LUT1D_HALF ||
                     op->lut1d.interp == TOC_INTERP_NEAREST) ? "ocioN" : "ocioL";
                if (op->kind == TOC_OP_LUT1D_HALF && N != 65536) {
                    cg_sb_free(&sb); return TOC_ERROR_UNSUPPORTED;
                }
                if (op->lut1d.hue_adjust) cg_sb_puts(&sb, "  float3 inC=v.rgb;\n");
                if (op->kind == TOC_OP_LUT1D_HALF) {
                    for (ch = 0; ch < 3; ++ch) {
                        const char *cn = comp[ch];
                        const char *__null_terminated cc = op->lut1d.channels == 1 ? "r" : cn;
                        cg_sb_puts(&sb, "  { float x=v."); cg_sb_puts(&sb, cn);
                        cg_sb_puts(&sb, "; uint neg=as<uint>(x)>>31;"
                                       "uint h0=mt_half_floor(neg!=0u?-x:x);"
                                       "uint b0=neg!=0u?(0x8000u|h0):h0;"
                                       "uint b1=neg!=0u?(0x8000u|(h0<0x7bffu?h0+1u:h0)):"
                                       "(h0<0x7bffu?h0+1u:h0);"
                                       "float v0=mt_half_f32(b0),v1=mt_half_f32(b1);"
                                       "float t=(v1!=v0)?(x-v0)/(v1-v0):0.0;"
                                       "t=clamp(t,0.0,1.0);"
                                       "float a=ociolut");
                        cg_sb_int(&sb, tex_idx);
                        cg_sb_puts(&sb, ".sample(ocioN,float2((float(b0)+0.5)/65536.0,0.5)).");
                        cg_sb_puts(&sb, cc);
                        cg_sb_puts(&sb, "; float b=ociolut");
                        cg_sb_int(&sb, tex_idx);
                        cg_sb_puts(&sb, ".sample(ocioN,float2((float(b1)+0.5)/65536.0,0.5)).");
                        cg_sb_puts(&sb, cc);
                        cg_sb_puts(&sb, "; v.");
                        cg_sb_puts(&sb, cn);
                        cg_sb_puts(&sb, "=a+t*(b-a); }\n");
                    }
                } else {
                    for (ch = 0; ch < 3; ++ch) {
                        cg_sb_puts(&sb, "  v.");
                        cg_sb_puts(&sb, comp[ch]);
                        cg_sb_puts(&sb, " = ociolut");
                        cg_sb_int(&sb, tex_idx);
                        cg_sb_puts(&sb, ".sample(");
                        cg_sb_puts(&sb, samp);
                        cg_sb_puts(&sb, ", float2((clamp((v.");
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
                }
                if (op->lut1d.hue_adjust)
                    cg_sb_puts(&sb, "  v.rgb=mt_hue_dw3(inC,v.rgb);\n");
                ++tex_idx;
                break;
            }
            case TOC_OP_LUT3D: {
                int N = op->lut3d.size;
                const float *dn = op->lut3d.domain_min;
                const float *dx = op->lut3d.domain_max;
                cg_sb_puts(&sb, "  { float3 u = clamp((v.rgb - ");
                emit_f3(&sb, dn[0], dn[1], dn[2]);
                cg_sb_puts(&sb, ") / ");
                emit_f3(&sb, dx[0] - dn[0], dx[1] - dn[1], dx[2] - dn[2]);
                cg_sb_puts(&sb, ", 0.0, 1.0);\n  v.rgb = ociolut");
                cg_sb_int(&sb, tex_idx);
                cg_sb_puts(&sb, ".sample(ocioL, (u * ");
                emit_f(&sb, (float)(N - 1));
                cg_sb_puts(&sb, " + 0.5) / ");
                emit_f(&sb, (float)N);
                cg_sb_puts(&sb, ").rgb; }\n");
                ++tex_idx;
                break;
            }
            case TOC_OP_FIXEDFUNC: {
                if (toc_is_aces_emit_op(op)) {
                    toc_emit_aces_op(&sb, TOC_DIALECT_METAL, opv, k);
                    break;
                }
                int s = op->u.fixedfunc.style;
                if (s == TOC_FF_REC2100_SURROUND ||
                    s == TOC_FF_REC2100_SURROUND_INV) {
                    float g = op->u.fixedfunc.params[0];
                    float e = (s == TOC_FF_REC2100_SURROUND) ? (g - 1.0f)
                                                             : (1.0f / g - 1.0f);
                    float mn = (s == TOC_FF_REC2100_SURROUND)
                                   ? TOC_SURROUND_MIN_LUM
                                   : toc_powf(TOC_SURROUND_MIN_LUM, g);
                    cg_sb_puts(&sb, "  { float Y = max(abs(0.2627*v.r+0.6780*v.g+0.0593*v.b),");
                    emit_f(&sb, mn);
                    cg_sb_puts(&sb, ");\n  v.rgb *= pow(Y,");
                    emit_f(&sb, e);
                    cg_sb_puts(&sb, "); }\n");
                } else if (s == TOC_FF_ACES_GLOW03 || s == TOC_FF_ACES_GLOW10 ||
                           s == TOC_FF_ACES_GLOW03_INV ||
                           s == TOC_FF_ACES_GLOW10_INV) {
                    int inv = (s == TOC_FF_ACES_GLOW03_INV ||
                               s == TOC_FF_ACES_GLOW10_INV);
                    float gg = op->u.fixedfunc.params[0];
                    float gm = op->u.fixedfunc.params[1];
                    cg_sb_puts(&sb, "  { float YC=(v.r+v.g+v.b+1.75*sqrt(max(v.b*(v.b-v.g)+v.g*(v.g-v.r)+v.r*(v.r-v.b),0.0)))/3.0;\n"
                                     "  float mn=min(v.r,min(v.g,v.b));float mx=max(v.r,max(v.g,v.b));\n"
                                     "  float sat=(max(1e-10,mx)-max(1e-10,mn))/max(0.01,mx);\n"
                                     "  float x=(sat-0.4)*5.0;float sg=sign(x);float t=max(0.0,1.0-0.5*sg*x);\n"
                                     "  float sgn=(1.0+sg*(1.0-t*t))*0.5;\n"
                                     "  float GG="); emit_f(&sb, gg); cg_sb_puts(&sb, "*sgn;\n"
                                     "  float go;\n"
                                     "  if(YC>= "); emit_f(&sb, gm * 2.0f); cg_sb_puts(&sb, ")go=0.0;\n");
                    if (!inv) {
                        cg_sb_puts(&sb, "  else if(YC<= "); emit_f(&sb, gm * 2.0f / 3.0f);
                        cg_sb_puts(&sb, ")go=GG;\n  else go=GG*("); emit_f(&sb, gm);
                        cg_sb_puts(&sb, "/YC-0.5);\n");
                    } else {
                        cg_sb_puts(&sb, "  else if(YC<= "); emit_f(&sb, (1.0f + gg) * gm * 2.0f / 3.0f);
                        cg_sb_puts(&sb, ")go=-GG/(1.0+GG);\n  else go=GG*("); emit_f(&sb, gm);
                        cg_sb_puts(&sb, "/YC-0.5)/(GG*0.5-1.0);\n");
                    }
                    cg_sb_puts(&sb, "  v.rgb *= 1.0+go; }\n");
                } else if (s == TOC_FF_ACES_DARKTODIM10 ||
                           s == TOC_FF_ACES_DARKTODIM10_INV) {
                    float g = op->u.fixedfunc.params[0];
                    float e = (s == TOC_FF_ACES_DARKTODIM10) ? (g - 1.0f)
                                                             : (1.0f / g - 1.0f);
                    cg_sb_puts(&sb, "  { float Y=max(1e-10,0.27222872*v.r+0.67408177*v.g+0.05368952*v.b);\n"
                                     "  v.rgb *= pow(Y,");
                    emit_f(&sb, e);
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
                    cg_sb_puts(&sb, "  v.rgb = tocGamutComp(v.rgb, float3(");
                    emit_f(&sb, pp[3]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, pp[4]); cg_sb_putc(&sb, ',');
                    emit_f(&sb, pp[5]); cg_sb_puts(&sb, "), float3(");
                    emit_f(&sb, metal_gc_scale(pp[0], pp[3], pw)); cg_sb_putc(&sb, ',');
                    emit_f(&sb, metal_gc_scale(pp[1], pp[4], pw)); cg_sb_putc(&sb, ',');
                    emit_f(&sb, metal_gc_scale(pp[2], pp[5], pw)); cg_sb_puts(&sb, "), ");
                    emit_f(&sb, pw);
                    cg_sb_puts(&sb, inv ? ", true);\n" : ", false);\n");
                } else if (toc_emit_shader_color(&sb, s)) {
                    /* done */
                } else if (s == TOC_FF_LIN_TO_PQ) {
                    cg_sb_puts(&sb,
                        "  { float3 Lm=pow(abs(v.rgb)*0.01,float3(0.1593017578125));\n"
                        "  v.rgb=sign(v.rgb)*pow((0.8359375+18.8515625*Lm)/(1.0+18.6875*Lm),float3(78.84375)); }\n");
                } else if (s == TOC_FF_PQ_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { float3 Np=pow(min(abs(v.rgb),float3(1.6)),float3(0.012683313));\n"
                        "  float3 nu=max(Np-0.8359375,float3(0.0)),de=18.8515625-18.6875*Np;\n"
                        "  v.rgb=sign(v.rgb)*min(pow(nu/de,float3(6.2773946))*100.0,float3(65504.0)); }\n");
                } else if (s == TOC_FF_LIN_TO_HLG) {
                    cg_sb_puts(&sb,
                        "  { float3 e=abs(v.rgb);\n"
                        "  v.rgb=sign(v.rgb)*select(0.17883277*log(max(12.0*e-0.28466892,1e-10))+0.55991073,\n"
                        "               sqrt(3.0*e), e<=float3(0.083333333)); }\n");
                } else if (s == TOC_FF_HLG_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { float3 e=abs(v.rgb);\n"
                        "  v.rgb=sign(v.rgb)*select((exp((e-0.55991073)/0.17883277)+0.28466892)/12.0,\n"
                        "               e*e/3.0, e<=float3(0.5)); }\n");
                } else if (s == TOC_FF_LIN_TO_APPLE_LOG) {
                    cg_sb_puts(&sb,
                        "  { float3 e=v.rgb,p=max(e+0.05641088,float3(0.0));\n"
                        "  v.rgb=select(0.08550479*log2(max(e+0.00964052,float3(1e-10)))+0.69336945,\n"
                        "            47.28711236*p*p, e<=float3(0.01)); }\n");
                } else if (s == TOC_FF_APPLE_LOG_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { float3 e=max(v.rgb,float3(0.0));\n"
                        "  v.rgb=select(exp2(min((e-0.69336945)/0.08550479,float3(120.0)))-0.00964052,\n"
                        "            sqrt(e/47.28711236)-0.05641088, e<=float3(0.208555316)); }\n");
                } else if (s == TOC_FF_LIN_TO_CANON_LOG2) {
                    cg_sb_puts(&sb,
                        "  v.rgb=sign(v.rgb)*0.0726568315*log2(1.0+abs(v.rgb)*96.7770833)+0.092864125;\n");
                } else if (s == TOC_FF_CANON_LOG2_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { float3 d=v.rgb-0.092864125;\n"
                        "  v.rgb=sign(d)*(exp2(abs(d)*13.7633307)-1.0)/96.7770833; }\n");
                } else if (s == TOC_FF_LIN_TO_CANON_LOG3) {
                    cg_sb_puts(&sb,
                        "  { float3 a=abs(v.rgb);\n"
                        "  v.rgb=sign(v.rgb)*select(0.11055882*log2(1.0+a*16.6480556)-0.00271682,\n"
                        "            a*2.19497756, a<=float3(0.0126))+0.12512219; }\n");
                } else if (s == TOC_FF_CANON_LOG3_TO_LIN) {
                    cg_sb_puts(&sb,
                        "  { float3 d=v.rgb-0.12512219,a=abs(d);\n"
                        "  v.rgb=sign(d)*select((exp2((a+0.00271682)*9.04495906)-1.0)/16.6480556,\n"
                        "            a/2.19497756, a<=float3(0.02765672)); }\n");
                } else if (s == TOC_FF_LIN_TO_ADX) {
                    cg_sb_puts(&sb,
                        "  { float3 y=min(log2(max(v.rgb,float3(1e-10)))*0.301029996,float3(4.8162678)),d=float3(-1.0);\n"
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
                        "  { float3 d=v.rgb,y=float3(4.8162678);\n"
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
                        "  v.rgb=exp2(max(y,float3(-10.0))*3.32192809); }\n");
                }
                break;
            }
            case TOC_OP_CURVE:
            case TOC_OP_ACES_OUTPUT:
                toc_emit_aces_op(&sb, TOC_DIALECT_METAL, opv, k);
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
