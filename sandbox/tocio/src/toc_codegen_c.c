/*
 * tocio - AOT C-source codegen. Emits a standalone .c implementing the op chain
 * as a straight-line per-pixel loop over interleaved RGBA float. LUT data is
 * embedded as static const arrays; constants are bit-exact hex floats. The
 * emitted file is dependency-free (its own libm-free pow/log2/exp2).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_codegen_sb.h"
#include "toc_codegen_common.h"

static void emit_hf(toc_sb *sb, float v) { cg_sb_hexfloat(sb, v); }

/* Emit a 4x4 matrix*rgba+offset into fresh temps then write back. */
static void op_matrix(toc_sb *sb, const toc_op *op) {
    const float *m = op->u.matrix.m, *o = op->u.matrix.off;
    static const char *__null_terminated const up[4] = {"R", "G", "B", "A"};
    int r;
    cg_sb_puts(sb, "  { float R,G,B,A;\n");
    for (r = 0; r < 4; ++r) {
        cg_sb_puts(sb, "  ");
        cg_sb_puts(sb, up[r]);
        cg_sb_puts(sb, " = ");
        emit_hf(sb, m[0 + r]); cg_sb_puts(sb, "*r + ");
        emit_hf(sb, m[4 + r]); cg_sb_puts(sb, "*g + ");
        emit_hf(sb, m[8 + r]); cg_sb_puts(sb, "*b + ");
        emit_hf(sb, m[12 + r]); cg_sb_puts(sb, "*a + ");
        emit_hf(sb, o[r]); cg_sb_puts(sb, ";\n");
    }
    cg_sb_puts(sb, "  r=R; g=G; b=B; a=A; }\n");
}

static void op_range(toc_sb *sb, const toc_op *op) {
    static const char *__null_terminated const cn[4] = {"r", "g", "b", "a"};
    int c;
    for (c = 0; c < 4; ++c) {
        cg_sb_puts(sb, "  ");
        cg_sb_puts(sb, cn[c]);
        cg_sb_puts(sb, " = ");
        cg_sb_puts(sb, cn[c]);
        cg_sb_puts(sb, "*");
        emit_hf(sb, op->u.range.scale[c]);
        cg_sb_puts(sb, " + ");
        emit_hf(sb, op->u.range.offset[c]);
        cg_sb_puts(sb, ";");
        if (op->u.range.clamp_lo) {
            cg_sb_puts(sb, " if(");
            cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, "<");
            emit_hf(sb, op->u.range.min[c]);
            cg_sb_puts(sb, ") ");
            cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, "=");
            emit_hf(sb, op->u.range.min[c]);
            cg_sb_puts(sb, ";");
        }
        if (op->u.range.clamp_hi) {
            cg_sb_puts(sb, " if(");
            cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, ">");
            emit_hf(sb, op->u.range.max[c]);
            cg_sb_puts(sb, ") ");
            cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, "=");
            emit_hf(sb, op->u.range.max[c]);
            cg_sb_puts(sb, ";");
        }
        cg_sb_puts(sb, "\n");
    }
}

static void op_exponent(toc_sb *sb, const toc_op *op) {
    static const char *__null_terminated const cn[4] = {"r", "g", "b", "a"};
    int c, mir = op->u.exponent.mirror;
    for (c = 0; c < 4; ++c) {
        const char *v = cn[c];
        cg_sb_puts(sb, "  "); cg_sb_puts(sb, v); cg_sb_puts(sb, " = ");
        if (mir == 2) {
            /* negatives pass through: v>0 ? tc_powf(v, e) : v */
            cg_sb_puts(sb, v); cg_sb_puts(sb, ">0.0f?tc_powf(");
            cg_sb_puts(sb, v); cg_sb_puts(sb, ", ");
            emit_hf(sb, op->u.exponent.e[c]);
            cg_sb_puts(sb, "):"); cg_sb_puts(sb, v); cg_sb_puts(sb, ";\n");
            continue;
        }
        if (mir) {
            /* sign(v)*tc_powf(|v|, e) */
            cg_sb_puts(sb, "("); cg_sb_puts(sb, v);
            cg_sb_puts(sb, "<0.0f?-1.0f:1.0f)*tc_powf(");
            cg_sb_puts(sb, v); cg_sb_puts(sb, "<0.0f?-");
            cg_sb_puts(sb, v); cg_sb_puts(sb, ":"); cg_sb_puts(sb, v);
            cg_sb_puts(sb, ", ");
        } else {
            cg_sb_puts(sb, "tc_powf("); cg_sb_puts(sb, v);
            cg_sb_puts(sb, ">0.0f?"); cg_sb_puts(sb, v);
            cg_sb_puts(sb, ":0.0f, ");
        }
        emit_hf(sb, op->u.exponent.e[c]);
        cg_sb_puts(sb, ");\n");
    }
}

static void op_exp_linear(toc_sb *sb, const toc_op *op) {
    static const char *__null_terminated const cn[3] = {"r", "g", "b"};
    int c, mir = op->u.exp_linear.mirror;
    for (c = 0; c < 3; ++c) {
        float scale = op->u.exp_linear.scale[c], off = op->u.exp_linear.offset[c];
        float g = op->u.exp_linear.gamma[c], brk = op->u.exp_linear.breakpoint[c];
        float slope = op->u.exp_linear.slope[c];
        const char *v = cn[c];
        const char *iv = mir ? "_a" : v; /* input the curve reads */
        cg_sb_puts(sb, "  ");
        if (mir) {
            /* {float _s=sign(v),_a=|v|; v = _s*(curve(_a));} */
            cg_sb_puts(sb, "{float _s="); cg_sb_puts(sb, v);
            cg_sb_puts(sb, "<0.0f?-1.0f:1.0f,_a="); cg_sb_puts(sb, v);
            cg_sb_puts(sb, "<0.0f?-"); cg_sb_puts(sb, v); cg_sb_puts(sb, ":");
            cg_sb_puts(sb, v); cg_sb_puts(sb, ";"); cg_sb_puts(sb, v);
            cg_sb_puts(sb, " = _s*((");
        } else {
            cg_sb_puts(sb, v); cg_sb_puts(sb, " = (");
        }
        if (!op->u.exp_linear.inverse) {
            cg_sb_puts(sb, iv); cg_sb_puts(sb, ">");
            emit_hf(sb, brk); cg_sb_puts(sb, ") ? tc_powf(");
            cg_sb_puts(sb, iv); cg_sb_puts(sb, "*"); emit_hf(sb, scale);
            cg_sb_puts(sb, "+"); emit_hf(sb, off); cg_sb_puts(sb, ", ");
            emit_hf(sb, g); cg_sb_puts(sb, ") : ");
            cg_sb_puts(sb, iv); cg_sb_puts(sb, "*"); emit_hf(sb, slope);
        } else {
            cg_sb_puts(sb, iv); cg_sb_puts(sb, ">");
            emit_hf(sb, brk * slope); cg_sb_puts(sb, ") ? (tc_powf(");
            cg_sb_puts(sb, iv); cg_sb_puts(sb, ", "); emit_hf(sb, 1.0f / g);
            cg_sb_puts(sb, ")-"); emit_hf(sb, off); cg_sb_puts(sb, ")/");
            emit_hf(sb, scale); cg_sb_puts(sb, " : ");
            cg_sb_puts(sb, iv); cg_sb_puts(sb, "/"); emit_hf(sb, slope);
        }
        cg_sb_puts(sb, mir ? ");}\n" : ";\n");
    }
}

static void op_log(toc_sb *sb, const toc_op *op) {
    static const char *__null_terminated const cn[3] = {"r", "g", "b"};
    int c;
    for (c = 0; c < 3; ++c) {
        cg_sb_puts(sb, "  ");
        cg_sb_puts(sb, cn[c]);
        cg_sb_puts(sb, " = ");
        if (!op->u.log.inverse) {
            cg_sb_puts(sb, "("); emit_hf(sb, op->u.log.log_slope[c]);
            cg_sb_puts(sb, "*(tc_poslog2(");
            emit_hf(sb, op->u.log.lin_slope[c]); cg_sb_puts(sb, "*");
            cg_sb_puts(sb, cn[c]); cg_sb_puts(sb, "+");
            emit_hf(sb, op->u.log.lin_offset[c]); cg_sb_puts(sb, ")/tc_log2f(");
            emit_hf(sb, op->u.log.base); cg_sb_puts(sb, "))+");
            emit_hf(sb, op->u.log.log_offset[c]); cg_sb_puts(sb, ")");
        } else {
            cg_sb_puts(sb, "(tc_raisef(");
            emit_hf(sb, op->u.log.base); cg_sb_puts(sb, ", (");
            cg_sb_puts(sb, cn[c]); cg_sb_puts(sb, "-");
            emit_hf(sb, op->u.log.log_offset[c]); cg_sb_puts(sb, ")/");
            emit_hf(sb, op->u.log.log_slope[c]); cg_sb_puts(sb, ")-");
            emit_hf(sb, op->u.log.lin_offset[c]); cg_sb_puts(sb, ")/");
            emit_hf(sb, op->u.log.lin_slope[c]);
        }
        cg_sb_puts(sb, ";\n");
    }
}

static void op_logcam(toc_sb *sb, const toc_op *op) {
    static const char *__null_terminated const cn[3] = {"r", "g", "b"};
    int c, inv = op->u.logcam.inverse;
    for (c = 0; c < 3; ++c) {
        const char *v = cn[c];
        float sl = op->u.logcam.linear_slope[c], of = op->u.logcam.linear_offset[c];
        float bk = op->u.logcam.lin_break[c];
        cg_sb_puts(sb, "  "); cg_sb_puts(sb, v); cg_sb_puts(sb, " = ");
        cg_sb_puts(sb, v); cg_sb_puts(sb, "<=");
        emit_hf(sb, inv ? sl * bk + of : bk);
        cg_sb_puts(sb, " ? ");
        if (!inv) {
            emit_hf(sb, sl); cg_sb_puts(sb, "*"); cg_sb_puts(sb, v);
            cg_sb_puts(sb, "+("); emit_hf(sb, of);
            cg_sb_puts(sb, ") : "); emit_hf(sb, op->u.logcam.log_slope[c]);
            cg_sb_puts(sb, "*(tc_poslog2("); emit_hf(sb, op->u.logcam.lin_slope[c]);
            cg_sb_puts(sb, "*"); cg_sb_puts(sb, v); cg_sb_puts(sb, "+(");
            emit_hf(sb, op->u.logcam.lin_offset[c]);
            cg_sb_puts(sb, "))/tc_log2f("); emit_hf(sb, op->u.logcam.base);
            cg_sb_puts(sb, "))+("); emit_hf(sb, op->u.logcam.log_offset[c]);
            cg_sb_puts(sb, ")");
        } else {
            cg_sb_puts(sb, "("); cg_sb_puts(sb, v); cg_sb_puts(sb, "-(");
            emit_hf(sb, of); cg_sb_puts(sb, "))/"); emit_hf(sb, sl);
            cg_sb_puts(sb, " : (tc_raisef("); emit_hf(sb, op->u.logcam.base);
            cg_sb_puts(sb, ",("); cg_sb_puts(sb, v); cg_sb_puts(sb, "-(");
            emit_hf(sb, op->u.logcam.log_offset[c]); cg_sb_puts(sb, "))/");
            emit_hf(sb, op->u.logcam.log_slope[c]); cg_sb_puts(sb, ")-(");
            emit_hf(sb, op->u.logcam.lin_offset[c]); cg_sb_puts(sb, "))/");
            emit_hf(sb, op->u.logcam.lin_slope[c]);
        }
        cg_sb_puts(sb, ";\n");
    }
}

static void op_cdl(toc_sb *sb, const toc_op *op) {
    const float *L = op->u.cdl.luma;
    float lr = L[0], lg = L[1], lb = L[2];
    int c;
    static const char *__null_terminated const cn[3] = {"r", "g", "b"};
    if (lr == 0 && lg == 0 && lb == 0) { lr = 0.2126f; lg = 0.7152f; lb = 0.0722f; }
    if (op->u.cdl.inverse) {
        float sat = op->u.cdl.saturation;
        cg_sb_puts(sb, "  { float v0,v1,v2,L;\n  L = ");
        emit_hf(sb, lr); cg_sb_puts(sb, "*r+"); emit_hf(sb, lg);
        cg_sb_puts(sb, "*g+"); emit_hf(sb, lb); cg_sb_puts(sb, "*b;\n");
        for (c = 0; c < 3; ++c) {
            float slope = op->u.cdl.slope[c];
            float ipow = op->u.cdl.power[c] != 0.0f ? 1.0f / op->u.cdl.power[c]
                                                    : 1.0f;
            cg_sb_puts(sb, "  v"); cg_sb_int(sb, c); cg_sb_puts(sb, " = L");
            if (sat != 0.0f) { /* undo saturation (luma preserved) */
                cg_sb_puts(sb, "+("); cg_sb_puts(sb, cn[c]);
                cg_sb_puts(sb, "-L)*"); emit_hf(sb, 1.0f / sat);
            }
            cg_sb_putc(sb, ';');
            if (op->u.cdl.clamp) {
                cg_sb_puts(sb, " if(v"); cg_sb_int(sb, c);
                cg_sb_puts(sb, "<0.0f)v"); cg_sb_int(sb, c);
                cg_sb_puts(sb, "=0.0f; if(v"); cg_sb_int(sb, c);
                cg_sb_puts(sb, ">1.0f)v"); cg_sb_int(sb, c); cg_sb_puts(sb, "=1.0f;");
            }
            cg_sb_puts(sb, " v"); cg_sb_int(sb, c); cg_sb_puts(sb, "=v");
            cg_sb_int(sb, c); cg_sb_puts(sb, ">=0.0f?tc_powf(v"); cg_sb_int(sb, c);
            cg_sb_puts(sb, ", "); emit_hf(sb, ipow);
            cg_sb_puts(sb, "):v"); cg_sb_int(sb, c); cg_sb_puts(sb, ";\n  ");
            cg_sb_puts(sb, cn[c]); cg_sb_puts(sb, " = (v"); cg_sb_int(sb, c);
            cg_sb_puts(sb, "+"); emit_hf(sb, -op->u.cdl.offset[c]); /* avoid -- */
            cg_sb_puts(sb, ")*"); emit_hf(sb, slope != 0.0f ? 1.0f / slope : 1.0f);
            cg_sb_puts(sb, ";\n");
        }
        cg_sb_puts(sb, "  }\n");
        return;
    }
    cg_sb_puts(sb, "  { float v0,v1,v2,L;\n");
    for (c = 0; c < 3; ++c) {
        cg_sb_puts(sb, "  v"); cg_sb_int(sb, c); cg_sb_puts(sb, " = ");
        cg_sb_puts(sb, cn[c]); cg_sb_puts(sb, "*"); emit_hf(sb, op->u.cdl.slope[c]);
        cg_sb_puts(sb, "+"); emit_hf(sb, op->u.cdl.offset[c]); cg_sb_puts(sb, ";");
        if (op->u.cdl.clamp) {
            cg_sb_puts(sb, " if(v"); cg_sb_int(sb, c);
            cg_sb_puts(sb, "<0.0f)v"); cg_sb_int(sb, c);
            cg_sb_puts(sb, "=0.0f; if(v"); cg_sb_int(sb, c);
            cg_sb_puts(sb, ">1.0f)v"); cg_sb_int(sb, c); cg_sb_puts(sb, "=1.0f;");
        }
        cg_sb_puts(sb, " v"); cg_sb_int(sb, c); cg_sb_puts(sb, "=v");
        cg_sb_int(sb, c); cg_sb_puts(sb, ">=0.0f?tc_powf(v"); cg_sb_int(sb, c);
        cg_sb_puts(sb, ", "); emit_hf(sb, op->u.cdl.power[c]);
        cg_sb_puts(sb, "):v"); cg_sb_int(sb, c); cg_sb_puts(sb, ";\n");
    }
    cg_sb_puts(sb, "  L = "); emit_hf(sb, lr); cg_sb_puts(sb, "*v0+");
    emit_hf(sb, lg); cg_sb_puts(sb, "*v1+"); emit_hf(sb, lb);
    cg_sb_puts(sb, "*v2;\n");
    for (c = 0; c < 3; ++c) {
        cg_sb_puts(sb, "  "); cg_sb_puts(sb, cn[c]);
        cg_sb_puts(sb, " = L+"); emit_hf(sb, op->u.cdl.saturation);
        cg_sb_puts(sb, "*(v"); cg_sb_int(sb, c); cg_sb_puts(sb, "-L);");
        if (op->u.cdl.clamp) {
            cg_sb_puts(sb, " if("); cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, "<0.0f)"); cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, "=0.0f; if("); cg_sb_puts(sb, cn[c]);
            cg_sb_puts(sb, ">1.0f)"); cg_sb_puts(sb, cn[c]); cg_sb_puts(sb, "=1.0f;");
        }
        cg_sb_puts(sb, "\n");
    }
    cg_sb_puts(sb, "  }\n");
}

/* LUT ops call emitted helpers with the embedded array name. */
static void emit_lut_array(toc_sb *sb, int idx,
                           const float *_Nullable __counted_by(n) data, size_t n) {
    size_t i;
    cg_sb_puts(sb, "static const float tc_lut");
    cg_sb_int(sb, idx);
    cg_sb_puts(sb, "[] = {");
    if (data) {
        for (i = 0; i < n; ++i) {
            if (i) cg_sb_putc(sb, ',');
            emit_hf(sb, data[i]);
        }
    }
    cg_sb_puts(sb, "};\n");
}

/* ---- helper source snippets --------------------------------------------- */
static const char *const MATH_SRC =
    "static float tc_log2f(float x){union{float f;unsigned u;}v;int e;float "
    "m,t,t2,ln;if(!(x>0.0f))return x<0.0f?(0.0f/0.0f):-1e38f;v.f=x;e=(int)((v.u"
    ">>23)&0xffu)-127;v.u=(v.u&0x007fffffu)|0x3f800000u;m=v.f;t=(m-1.0f)/(m+1.0"
    "f);t2=t*t;ln=2.0f*t*(1.0f+t2*(1.0f/3.0f+t2*(1.0f/5.0f+t2*(1.0f/7.0f+t2*(1."
    "0f/9.0f)))));return (float)e+ln*1.4426950408889634f;}\n"
    "static float tc_exp2f(float x){union{unsigned u;float f;}v;float "
    "k,f,g,p;int ki;if(x>127.0f)return 1e38f;if(x<-126.0f)return 0.0f;k=(x>=0.0"
    "f)?(float)(int)(x+0.5f):(float)(int)(x-0.5f);f=x-k;g=f*0.6931471805599453f"
    ";p=1.0f+g*(1.0f+g*(0.5f+g*(1.0f/6.0f+g*(1.0f/24.0f+g*(1.0f/120.0f+g*(1.0f/"
    "720.0f))))));ki=(int)k;v.u=(unsigned)((ki+127)<<23);return p*v.f;}\n"
    "static float tc_powf(float x,float y){if(!(x>0.0f))return "
    "x==0.0f?(y>0.0f?0.0f:1.0f):(0.0f/0.0f);return tc_exp2f(y*tc_log2f(x));}\n"
    "static float tc_raisef(float b,float x){if(!(b>0.0f))return "
    "0.0f;return tc_exp2f(x*tc_log2f(b));}\n"
    "static float tc_poslog2(float x){return tc_log2f(x>0.0f?x:1.1754944e-38f);}\n";

static const char *const LUT1D_SRC =
    "static void tc_lut1d(const float*d,int N,int ch,float lo,float hi,float*c)"
    "{int k;float den=hi-lo;for(k=0;k<3;++k){float u=den!=0.0f?(c[k]-lo)/den:0."
    "0f,g,f,a,b;int i;if(!(u>0.0f))u=0.0f;if(u>1.0f)u=1.0f;g=u*(float)(N-1);i=("
    "int)g;if(i>=N-1)i=N-2;f=g-(float)i;if(ch==1){a=d[i];b=d[i+1];}else{a=d[i*3"
    "+k];b=d[(i+1)*3+k];}c[k]=a+(b-a)*f;}}\n";

static const char *const LUT1D_HUE_SRC =
    "static void tc_hue_dw3(const float*in,float*out){int mx,md,mn;float oc,hf,nc;"
    "if(in[0]>in[1]){if(in[1]>in[2]){mx=0;md=1;mn=2;}else if(in[0]>in[2])"
    "{mx=0;md=2;mn=1;}else{mx=2;md=0;mn=1;}}else{if(in[1]>in[2]){"
    "if(in[0]>in[2]){mx=1;md=0;mn=2;}else{mx=1;md=2;mn=0;}}else"
    "{mx=2;md=1;mn=0;}}oc=in[mx]-in[mn];hf=oc==0.0f?0.0f:(in[md]-in[mn])/oc;"
    "nc=out[mx]-out[mn];out[md]=hf*nc+out[mn];}\n";

static const char *const LUT1D_HALF_SRC =
    "static unsigned tc_f32_bits(float x){union{float f;unsigned u;}v;v.f=x;return v.u;}\n"
    "static float tc_f32_from_bits(unsigned u){union{float f;unsigned u;}v;v.u=u;return v.f;}\n"
    "static float tc_half_bits_f32(unsigned h){unsigned s=(h>>15)&1u,e=(h>>10)&0x1fu,"
    "m=h&0x3ffu,u;if(e==0){union{float f;unsigned u;}v;v.f=(float)m*0x1p-24f;"
    "if(s)v.f=-v.f;return v.f;}u=(s<<31)|((e+112u)<<23)|(m<<13);"
    "return tc_f32_from_bits(u);}\n"
    "static unsigned tc_half_floor(float x){unsigned u=tc_f32_bits(x)&0x7fffffffu,"
    "ef=(u>>23)&0xffu,mant=u&0x7fffffu;int e=(int)ef-127;"
    "if(ef==0xffu||e>15)return 0x7bffu;"
    "if(e>=-14)return (unsigned)((e+15)<<10)|(mant>>13);"
    "if(e<-25)return 0u;{unsigned shift=(unsigned)(-e-1);"
    "if(shift>23u)return 0u;return (mant|0x800000u)>>shift;}}\n"
    "static void tc_lut1d_half(const float*d,int ch,float*c){int k;for(k=0;k<3;++k){"
    "float x=c[k],v0,v1,t;unsigned h0,b0,b1;size_t i0,i1,st=(size_t)(ch==1?1:3);"
    "if((tc_f32_bits(x)>>31)!=0u){h0=tc_half_floor(-x);b0=0x8000u|h0;"
    "b1=0x8000u|(h0<0x7bffu?h0+1u:h0);}else{h0=tc_half_floor(x);b0=h0;"
    "b1=h0<0x7bffu?h0+1u:h0;}i0=(size_t)b0*st;i1=(size_t)b1*st;"
    "v0=tc_half_bits_f32(b0);v1=tc_half_bits_f32(b1);"
    "t=(v1!=v0)?(x-v0)/(v1-v0):0.0f;if(!(t>0.0f))t=0.0f;if(t>1.0f)t=1.0f;"
    "c[k]=d[i0+(size_t)k]+t*(d[i1+(size_t)k]-d[i0+(size_t)k]);}}\n";

/* FixedFunction helpers (toc_fixedfunc_apply_pixel inlined for freestanding) */
static const char *const FIXEDFUNC_SRC_GLOW =
    "static float tc_glow_yc(float r,float g,float b){"
    "float c=b*(b-g)+g*(g-r)+r*(r-b);"
    "float ch=c>0?tc_exp2f(0.5f*tc_log2f(c)):0;"
    "return(b+g+r+1.75f*ch)/3.0f;}\n"
    "static float tc_glow_sat(float r,float g,float b){"
    "float mn,rng;"
    "mn=r<g?r:g;mn=mn<b?mn:b;rng=(r>g?r:g)>b?(r>g?r:g):b;"
    "rng=rng<1e-10f?1e-10f:rng;"
    "return(rng-(mn<1e-10f?1e-10f:mn))/(rng<1e-2f?1e-2f:rng);}\n"
    "static float tc_glow_sig(float s){"
    "float x=(s-0.4f)*5.0f,sg,t,ss;"
    "sg=x>=0?1.0f:-1.0f;t=0.5f*sg*x;t=t>1.0f?1.0f:t;t=t<0.0f?0.0f:t;t=1.0f-t;"
    "ss=(1.0f+sg*(1.0f-t*t))*0.5f;return ss;}\n"
    "static void tc_glow(float*px,float gg,float gm,int inv){"
    "float r=px[0],g=px[1],b=px[2];"
    "float yc=tc_glow_yc(r,g,b);"
    "float sa=tc_glow_sat(r,g,b);"
    "float s=tc_glow_sig(sa);"
    "float gv=gg*s,go;"
    "if(yc>=gm*2.0f)go=0.0f;"
    "else if(!inv){"
    "go=yc<=gm*2.0f/3.0f?gv:gv*(gm/yc-0.5f);"
    "}else{"
    "go=yc<=(1.0f+gv)*gm*2.0f/3.0f?-gv/(1.0f+gv):gv*(gm/yc-0.5f)/(gv*0.5f-1.0f);"
    "}float f=1.0f+go;px[0]=r*f;px[1]=g*f;px[2]=b*f;}\n";

static const char *const FIXEDFUNC_SRC_DARKTODIM =
    "static void tc_darktodim(float*px,float g){"
    "float y=0.27222872f*px[0]+0.67408177f*px[1]+0.05368952f*px[2];"
    "y=y<1e-10f?1e-10f:y;y=tc_powf(y,g-1.0f);"
    "px[0]*=y;px[1]*=y;px[2]*=y;}\n";

static const char *const FIXEDFUNC_SRC_RGB2HSV =
    "static void tc_rgb2hsv(float*px){"
    "float r=px[0],g=px[1],b=px[2];"
    "float mn=r<g?r:g;mn=mn<b?mn:b;"
    "float mx=r>g?r:g;mx=mx>b?mx:b;"
    "float v=mx,s=0.0f,h=0.0f,d;"
    "if(mn!=mx){d=mx-mn;if(mx!=0)s=d/mx;"
    "if(r==mx)h=(g-b)/d;else if(g==mx)h=2.0f+(b-r)/d;else h=4.0f+(r-g)/d;"
    "if(h<0)h+=6.0f;h*=0.16666667f;}"
    "if(mn<0.0f)v+=mn;if(-mn>mx)s=(mx-mn)/-mn;"
    "px[0]=h;px[1]=s;px[2]=v;}\n"
    "static void tc_hsv2rgb(float*px){"
    "float h=(float)(int)px[0];if(h>px[0])h-=1.0f;h=(px[0]-h)*6.0f;"
    "float s=px[1];s=s<0?0:s;s=s>1.999f?1.999f:s;"
    "float v=px[2];"
    "float r=(h<3?((h-3)>-(h-3)?(h-3):-(h-3)):((h-3)>-(h-3)?(h-3):-(h-3)))-1.0f;"
    "r=r<0?0:r;r=r>1?1:r;"
    "float gv=2.0f-(h<2?(2-h):(h-2));gv=gv<0?0:gv;gv=gv>1?1:gv;"
    "float bv=2.0f-(h<4?(4-h):(h-4));bv=bv<0?0:bv;bv=bv>1?1:bv;"
    "float mx=v,mn=v*(1.0f-s),dd;"
    "if(s>1.0f){mn=v*(1.0f-s)/(2.0f-s);mx=v-mn;}"
    "if(v<0.0f){mn=v/(2.0f-s);mx=v-mn;}dd=mx-mn;"
    "px[0]=r*dd+mn;px[1]=gv*dd+mn;px[2]=bv*dd+mn;}\n";

static const char *const FIXEDFUNC_SRC_XYZ =
    "static void tc_xyz2xyy(float*px){"
    "float d=px[0]+px[1]+px[2];d=d==0?0:1.0f/d;"
    "px[2]=px[1];px[0]=px[0]*d;px[1]=px[1]*d;}\n"
    "static void tc_xyy2xyz(float*px){"
    "float d=px[1]==0?0:1.0f/px[1];"
    "float x=px[0],y=px[1],Y=px[2];px[0]=Y*x*d;px[1]=Y;px[2]=Y*(1.0f-x-y)*d;}\n"
    "static void tc_xyz2uvy(float*px){"
    "float d=px[0]+15.0f*px[1]+3.0f*px[2];d=d==0?0:1.0f/d;"
    "px[2]=px[1];px[0]=4.0f*px[0]*d;px[1]=9.0f*px[1]*d;}\n"
    "static void tc_uvy2xyz(float*px){"
    "float d=px[1]==0?0:1.0f/px[1];"
    "float u=px[0],v=px[1],Y=px[2];px[0]=2.25f*Y*u*d;px[1]=Y;"
    "px[2]=0.75f*Y*(4.0f-u-6.6666667f*v)*d;}\n"
    "static void tc_xyz2luv(float*px){"
    "float X=px[0],Y=px[1],Z=px[2];"
    "float d=X+15.0f*Y+3.0f*Z;d=d==0?0:1.0f/d;"
    "float u=4.0f*X*d,v=9.0f*Y*d;"
    "float ls=Y<=0.008856452f?9.032963f*Y:1.16f*tc_powf(Y,0.33333333f)-0.16f;"
    "px[0]=ls;px[1]=13.0f*ls*(u-0.19783001f);px[2]=13.0f*ls*(v-0.46831999f);}\n"
    "static void tc_luv2xyz(float*px){"
    "float ls=px[0],us=px[1],vs=px[2];"
    "float d=ls==0?0:0.07692308f/ls;"
    "float u=us*d+0.19783001f,v=vs*d+0.46831999f;"
    "float t=(ls+0.16f)*0.86206897f;"
    "float Y=ls<=0.08f?0.11070565f*ls:t*t*t;"
    "float dd=v==0?0:0.25f/v;"
    "px[0]=9.0f*Y*u*dd;px[1]=Y;px[2]=Y*(12.0f-3.0f*u-20.0f*v)*dd;}\n";

/* PQ (ST 2084) + HLG transfer functions (libm-free; same as the interpreter). */
static const char *const FIXEDFUNC_SRC_HDR =
    "static float tc_pq_enc(float L){float m1=0.1593017578125f,m2=78.84375f,"
    "c1=0.8359375f,c2=18.8515625f,c3=18.6875f,a=L<0.0f?-L:L,Lm,r;"
    "if(a==0.0f)return 0.0f;Lm=tc_powf(a*0.01f,m1);"
    "r=tc_powf((c1+c2*Lm)/(1.0f+c3*Lm),m2);return L<0.0f?-r:r;}\n"
    "static float tc_pq_dec(float N){float m1=0.1593017578125f,m2=78.84375f,"
    "c1=0.8359375f,c2=18.8515625f,c3=18.6875f,a=N<0.0f?-N:N,Np,nu,r;"
    "if(a==0.0f)return 0.0f;if(a>=1.6f)r=65504.0f;else{"
    "Np=tc_powf(a,1.0f/m2);nu=Np-c1;if(nu<0.0f)nu=0.0f;"
    "r=tc_powf(nu/(c2-c3*Np),1.0f/m1)*100.0f;if(r>65504.0f)r=65504.0f;}"
    "return N<0.0f?-r:r;}\n"
    "static float tc_hlg_enc(float E){float a=0.17883277f,b=0.28466892f,"
    "c=0.55991073f,x=E<0.0f?-E:E,r;if(x==0.0f)return 0.0f;"
    "if(x<=1.0f/12.0f)r=tc_exp2f(0.5f*tc_log2f(3.0f*x));else "
    "r=a*(tc_log2f(12.0f*x-b)*0.6931471805599453f)+c;"
    "return E<0.0f?-r:r;}\n"
    "static float tc_hlg_dec(float E){float a=0.17883277f,b=0.28466892f,"
    "c=0.55991073f,x=E<0.0f?-E:E,r;if(x<=0.5f)r=x*x/3.0f;else "
    "r=(tc_exp2f(((x-c)/a)*1.4426950408889634f)+b)/12.0f;"
    "return E<0.0f?-r:r;}\n";

/* Apple Log, Canon Log 2 / 3, ADX (same as the interpreter). */
static const char *const FIXEDFUNC_SRC_CAMLOG =
    "static float tc_apple_enc(float x){float p=x+0.05641088f;if(p<=0.0f)re"
    "turn 0.0f;if(x<0.01f)return 47.28711236f*p*p;return 0.08550479f*tc_log"
    "2f(x+0.00964052f)+0.69336945f;}\n"
    "static float tc_apple_dec(float y){float t;if(y<=0.0f)return -0.056410"
    "88f;if(y<0.208555316f)return tc_exp2f(0.5f*tc_log2f(y/47.28711236f))-0"
    ".05641088f;t=(y-0.69336945f)/0.08550479f;if(t>120.0f)t=120.0f;return t"
    "c_exp2f(t)-0.00964052f;}\n"
    "static float tc_clog2_enc(float x){float a=x<0.0f?-x:x,r=0.0726568315f"
    "*tc_log2f(1.0f+a*96.7770833f);return x<0.0f?0.092864125f-r:0.092864125"
    "f+r;}\n"
    "static float tc_clog2_dec(float y){float d=y-0.092864125f,a=d<0.0f?-d:"
    "d,r=(tc_exp2f(a*13.7633307f)-1.0f)/96.7770833f;return d<0.0f?-r:r;}\n"
    "static float tc_clog3_enc(float x){float a=x<0.0f?-x:x,r;if(a<=0.0126f"
    ")r=a*2.19497756f;else r=0.11055882f*tc_log2f(1.0f+a*16.6480556f)-0.002"
    "71682f;return x<0.0f?0.12512219f-r:0.12512219f+r;}\n"
    "static float tc_clog3_dec(float y){float d=y-0.12512219f,a=d<0.0f?-d:d"
    ",r;if(a<=0.02765672f)r=a/2.19497756f;else r=(tc_exp2f((a+0.00271682f)*"
    "9.04495906f)-1.0f)/16.6480556f;return d<0.0f?-r:r;}\n"
    "static const float tc_adx[10][3]={{-0.19f,-6.0f,16.3914068f},{0.01f,-2"
    ".72171865f,11.1111111f},{0.028f,-2.52171864f,7.69230769f},{0.054f,-2.3"
    "2171864f,4.87804878f},{0.095f,-2.12171865f,4.0f},{0.145f,-1.92171864f,"
    "2.66666667f},{0.22f,-1.72171864f,2.5f},{0.3f,-1.52171864f,2.0f},{0.5f,"
    "-1.12171865f,1.95172968f},{0.6f,-0.926545677f,1.81818182f}};\n"
    "static float tc_adx_enc(float x){float y=x>1e-10f?tc_log2f(x)*0.301029"
    "996f:-10.0f,d=-1.0f;int i;if(y>4.8162678f)y=4.8162678f;for(i=0;i<10;++"
    "i){float t=tc_adx[i][0]+(y-tc_adx[i][1])/tc_adx[i][2];if(t>d)d=t;}retu"
    "rn d;}\n"
    "static float tc_adx_dec(float d){float y=4.8162678f;int i;for(i=0;i<10"
    ";++i){float t=tc_adx[i][1]+(d-tc_adx[i][0])*tc_adx[i][2];if(t<y)y=t;}i"
    "f(y<-10.0f)y=-10.0f;return tc_exp2f(y*3.32192809f);}\n";

static const char *const LUT3D_SRC =
    "static void tc_lut3d(const float*d,int N,const float*dn,const float*dx,int"
    " tet,float*c){int ic[3],k;float f[3];for(k=0;k<3;++k){float den=dx[k]-dn[k"
    "],u=den!=0.0f?(c[k]-dn[k])/den:0.0f,g;if(!(u>0.0f))u=0.0f;if(u>1.0f)u=1.0f"
    ";g=u*(float)(N-1);ic[k]=(int)g;if(ic[k]>=N-1)ic[k]=N-2;f[k]=g-(float)ic[k]"
    ";}\n"
    "#define C(R,G,B) (d+((((size_t)(B)*N+(G))*N+(R))*3))\n"
    "{const float*c000=C(ic[0],ic[1],ic[2]);const float*c100=C(ic[0]+1,ic[1],ic"
    "[2]);const float*c010=C(ic[0],ic[1]+1,ic[2]);const float*c110=C(ic[0]+1,ic"
    "[1]+1,ic[2]);const float*c001=C(ic[0],ic[1],ic[2]+1);const float*c101=C(ic"
    "[0]+1,ic[1],ic[2]+1);const float*c011=C(ic[0],ic[1]+1,ic[2]+1);const float"
    "*c111=C(ic[0]+1,ic[1]+1,ic[2]+1);float fr=f[0],fg=f[1],fb=f[2];for(k=0;k<3"
    ";++k){float v;if(tet){if(fr>=fg&&fg>=fb)v=c000[k]+fr*(c100[k]-c000[k])+fg*"
    "(c110[k]-c100[k])+fb*(c111[k]-c110[k]);else if(fr>=fb&&fb>=fg)v=c000[k]+fr"
    "*(c100[k]-c000[k])+fb*(c101[k]-c100[k])+fg*(c111[k]-c101[k]);else if(fb>=f"
    "r&&fr>=fg)v=c000[k]+fb*(c001[k]-c000[k])+fr*(c101[k]-c001[k])+fg*(c111[k]-"
    "c101[k]);else if(fg>=fr&&fr>=fb)v=c000[k]+fg*(c010[k]-c000[k])+fr*(c110[k]"
    "-c010[k])+fb*(c111[k]-c110[k]);else if(fg>=fb&&fb>=fr)v=c000[k]+fg*(c010[k"
    "]-c000[k])+fb*(c011[k]-c010[k])+fr*(c111[k]-c011[k]);else v=c000[k]+fb*(c0"
    "01[k]-c000[k])+fg*(c011[k]-c001[k])+fr*(c111[k]-c011[k]);}else{float "
    "x00=c000[k]+(c100[k]-c000[k])*fr,x01=c001[k]+(c101[k]-c001[k])*fr,x10=c010"
    "[k]+(c110[k]-c010[k])*fr,x11=c011[k]+(c111[k]-c011[k])*fr,y0=x00+(x10-x00)"
    "*fg,y1=x01+(x11-x01)*fg;v=y0+(y1-y0)*fb;}c[k]=v;}}\n#undef C\n}\n";

/* ACES Red Modifier + Gamut Compression. Uses the bundled tc_powf/tc_log2f/
 * tc_exp2f so the generated code reproduces the interpreter's approximations
 * exactly (tc_sqrtf == toc_sqrtf, tc_atan2f == ff_atan2f). Needs MATH_SRC. */
static const char *const FIXEDFUNC_SRC_ACES =
    "static float tc_sqrtf(float x){return x>0.0f?tc_exp2f(0.5f*tc_log2f(x)):0.0f;}\n"
    "static float tc_atan2f(float y,float x){float ax=x<0.0f?-x:x,ay=y<0.0f?-y:y,"
    "a,r,a2;int q;if(ax+ay==0.0f)return 0.0f;if(ay<ax){a=y/x;q=0;}else{a=x/y;q=2;}"
    "if(x<0.0f&&ay<ax)q=1;if(y<0.0f&&ay>=ax)q=3;a2=a*a;r=a*(0.99997726f+a2*(-0.332"
    "62347f+a2*(0.19354346f+a2*(-0.11643287f+a2*(0.05265332f+a2*(-0.0117212f))))));if(q==1)r=(r<0.0f?-3.1415926535"
    "89793f:3.141592653589793f)+r;else if(q==2)r=1.5707963267948966f-r;else if(q="
    "=3)r=-1.5707963267948966f-r;return r;}\n"
    "static float tc_rm_hue(float r,float g,float b,float iw){float a=2.0f*r-(g+b)"
    ",bb=1.7320508075688772f*(g-b),hue=tc_atan2f(bb,a),knot=hue*iw+2.0f;int j=(int"
    ")knot;static const float M[4][4]={{0.25f,0,0,0},{-0.75f,0.75f,0.75f,0.25f},{0"
    ".75f,-1.5f,0,1.0f},{-0.25f,0.75f,-0.75f,0.25f}};if(j<0||j>=4)return 0.0f;{floa"
    "t t=knot-(float)j;const float*c=M[j];return c[3]+t*(c[2]+t*(c[1]+t*c[0]));}}\n"
    "static float tc_rm_sat(float r,float g,float b){float mn=r<g?r:g,mx=r>g?r:g;"
    "mn=mn<b?mn:b;mx=mx>b?mx:b;return((mx>1e-10f?mx:1e-10f)-(mn>1e-10f?mn:1e-10f))/"
    "(mx>1e-2f?mx:1e-2f);}\n"
    "static void tc_redmod(float*px,float scale,float pivot,float iw,int inv,int hr){floa"
    "t r=px[0],g=px[1],b=px[2],fH=tc_rm_hue(r,g,b,iw);if(fH>0.0f){float nr,oms=1.0"
    "f-scale;if(inv){float mc=g<b?g:b,aa=fH*oms-1.0f,bb=r-fH*(pivot+mc)*oms,cc=fH*"
    "pivot*mc*oms,disc=bb*bb-4.0f*aa*cc;nr=disc>=0.0f?(-bb-tc_sqrtf(disc))/(2.0f*aa"
    "):r;}else{float fS=tc_rm_sat(r,g,b);nr=r+fH*fS*(pivot-r)*oms;}if(!hr);else if(g>=b){float "
    "hf=(g-b)/((r-b)>1e-10f?(r-b):1e-10f);g=hf*(nr-b)+b;}else{float hf=(b-g)/((r-g)"
    ">1e-10f?(r-g):1e-10f);b=hf*(nr-g)+g;}r=nr;}px[0]=r;px[1]=g;px[2]=b;}\n"
    "static float tc_gc_one(float dist,float thr,float scale,float power,int inv){"
    "float ip=1.0f/power,nd,p;if(inv){if(dist>=thr+scale)return dist;nd=(dist-thr)"
    "/scale;p=tc_powf(nd,power);return thr+scale*tc_powf(-(p/(p-1.0f)),ip);}nd=(di"
    "st-thr)/scale;p=tc_powf(nd,power);return thr+scale*nd/tc_powf(1.0f+p,ip);}\n"
    "static float tc_gc_apply(float v,float ach,float thr,float scale,float power,"
    "int inv){float dist,af;if(ach==0.0f)return 0.0f;af=ach<0.0f?-ach:ach;dist=(ac"
    "h-v)/af;if(dist<thr)return v;return ach-tc_gc_one(dist,thr,scale,power,inv)*af"
    ";}\n"
    "static void tc_gamutcomp(float*px,float tC,float tM,float tY,float sC,float sM"
    ",float sY,float pw,int inv){float r=px[0],g=px[1],b=px[2],ach=r>g?r:g;ach=ach>"
    "b?ach:b;px[0]=tc_gc_apply(r,ach,tC,sC,pw,inv);px[1]=tc_gc_apply(g,ach,tM,sM,pw"
    ",inv);px[2]=tc_gc_apply(b,ach,tY,sY,pw,inv);}\n";

/* gamut-compression scale (codegen-time constant; matches interpreter gc_scale). */
static float cg_gc_scale(float lim, float thr, float power) {
    float ip, t, d;
    if (lim <= 1.0f || thr >= 1.0f) return 1.0f;
    ip = 1.0f / power;
    t = (lim - thr) / (1.0f - thr);
    d = toc_powf(toc_powf(t, power) - 1.0f, ip);
    return (d != 0.0f) ? (lim - thr) / d : 1.0f;
}

/* Call of the emitted XYZ helper for conversion family idx (xyY, uvY, LUV),
 * forward or inverse. */
static const char *_Static __null_terminated xyz_call(int idx, int inv) {
    switch (idx * 2 + inv) {
        case 1: return "tc_xyy2xyz(c)";
        case 2: return "tc_xyz2uvy(c)";
        case 3: return "tc_uvy2xyz(c)";
        case 4: return "tc_xyz2luv(c)";
        case 5: return "tc_luv2xyz(c)";
        case 6: return "tc_luv2xyz(c)";
        case 7: return "tc_xyz2luv(c)";
        default: return "tc_xyz2xyy(c)";
    }
}

/* Emitted per-channel transfer function for style s, or NULL. */
static const char *_Static _Nullable __null_terminated transfer_fn(int s) {
    switch (s) {
        case TOC_FF_LIN_TO_PQ: return "tc_pq_enc";
        case TOC_FF_PQ_TO_LIN: return "tc_pq_dec";
        case TOC_FF_LIN_TO_HLG: return "tc_hlg_enc";
        case TOC_FF_HLG_TO_LIN: return "tc_hlg_dec";
        case TOC_FF_LIN_TO_APPLE_LOG: return "tc_apple_enc";
        case TOC_FF_APPLE_LOG_TO_LIN: return "tc_apple_dec";
        case TOC_FF_LIN_TO_CANON_LOG2: return "tc_clog2_enc";
        case TOC_FF_CANON_LOG2_TO_LIN: return "tc_clog2_dec";
        case TOC_FF_LIN_TO_CANON_LOG3: return "tc_clog3_enc";
        case TOC_FF_CANON_LOG3_TO_LIN: return "tc_clog3_dec";
        case TOC_FF_LIN_TO_ADX: return "tc_adx_enc";
        case TOC_FF_ADX_TO_LIN: return "tc_adx_dec";
        default: return NULL;
    }
}

/* opts->func_name: a NUL-terminated caller string (legacy struct field). */
#include "toc_codegen_trust.h"

/* Checked core of toc_emit_c (toc_codegen_api.c): builds the source into
 * *sb. On success *sb holds the text (the caller takes it); on failure *sb
 * owns nothing. */
toc_result toc_emit_c_sb(const toc_op_list *ops,
                         const toc_codegen_c_opts *_Nullable opts,
                         const toc_allocator *a, toc_sb *sb_out) {
    toc_sb sb;
    const char *_Nullable __null_terminated user_name = opts ? cg_func_name(opts) : NULL;
    const char *__null_terminated fname = user_name ? user_name : "tocio_apply";
    int need_math = 0, need_lut1d = 0, need_lut3d = 0, lut_idx = 0;
    int need_hue = 0, need_half = 0;
    /* fname is pasted into generated source: only a C identifier is allowed,
     * so a caller-forwarded name can never inject code. */
    {
        const char *q = __null_terminated_to_indexable(fname);
        size_t qn = toc_strlen(fname), i;
        char c0 = qn ? q[0] : 0;
        if (!((c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z') || c0 == '_'))
            return TOC_ERROR_INVALID_ARGUMENT;
        for (i = 0; i < qn; ++i) {
            char c = q[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '_') || i >= 128)
                return TOC_ERROR_INVALID_ARGUMENT;
        }
    }
    int need_glow = 0, need_darktodim = 0, need_rgbhsv = 0, need_xyz = 0;
    int need_hdr = 0, need_camlog = 0, need_aces = 0;
    size_t k;
    const toc_op *opv = toc_sc_ops(ops, toc_sc_op_count(ops));
    for (k = 0; k < ops->count; ++k) {
        switch (opv[k].kind) {
            case TOC_OP_EXPONENT: case TOC_OP_EXP_LINEAR: case TOC_OP_LOG:
            case TOC_OP_LOG_CAMERA: case TOC_OP_CDL: need_math = 1; break;
            case TOC_OP_ACES_OUTPUT: case TOC_OP_CURVE: need_math = 1; break;
            case TOC_OP_LUT1D: case TOC_OP_LUT1D_HALF:
                need_lut1d = 1;
                if (opv[k].lut1d.hue_adjust) need_hue = 1;
                if (opv[k].kind == TOC_OP_LUT1D_HALF) need_half = 1;
                break;
            case TOC_OP_LUT3D: need_lut3d = 1; break;
            case TOC_OP_FIXEDFUNC: {
                int s = opv[k].u.fixedfunc.style;
                if (s == TOC_FF_ACES_GLOW03 || s == TOC_FF_ACES_GLOW03_INV ||
                    s == TOC_FF_ACES_GLOW10 || s == TOC_FF_ACES_GLOW10_INV)
                    need_math = need_glow = 1;
                if (s == TOC_FF_ACES_DARKTODIM10 || s == TOC_FF_ACES_DARKTODIM10_INV)
                    need_math = need_darktodim = 1;
                if (s == TOC_FF_ACES_GAMUTCOMP13 || s == TOC_FF_ACES_GAMUTCOMP13_INV)
                    need_math = need_aces = 1;
                if (s == TOC_FF_ACES_RED_MOD_03 || s == TOC_FF_ACES_RED_MOD_03_INV ||
                    s == TOC_FF_ACES_RED_MOD_10 || s == TOC_FF_ACES_RED_MOD_10_INV)
                    need_math = need_aces = 1;
                if (s == TOC_FF_RGB_TO_HSV || s == TOC_FF_HSV_TO_RGB)
                    need_rgbhsv = 1;
                if (s >= TOC_FF_XYZ_TO_xyY && s <= TOC_FF_LUV_TO_XYZ)
                    need_math = need_xyz = 1;
                if (s >= TOC_FF_LIN_TO_PQ && s <= TOC_FF_HLG_TO_LIN) {
                    need_hdr = 1; need_math = 1;
                }
                if (s >= TOC_FF_LIN_TO_APPLE_LOG && s <= TOC_FF_ADX_TO_LIN)
                    need_math = need_camlog = 1;
                if (s == TOC_FF_REC2100_SURROUND ||
                    s == TOC_FF_REC2100_SURROUND_INV || toc_is_aces_emit_op(&opv[k]))
                    need_math = 1;
                break;
            }
            default: break;
        }
    }
    cg_sb_init(&sb, a);
    cg_sb_puts(&sb,
                "/* Generated by tocio. SPDX-License-Identifier: BSD-3-Clause.\n"
                " * Color math reimplemented from OpenColorIO (BSD-3-Clause).\n"
                " */\n#include <stddef.h>\n");
    if (need_math) cg_sb_puts(&sb, MATH_SRC);
    if (need_lut1d) cg_sb_puts(&sb, LUT1D_SRC);
    if (need_hue) cg_sb_puts(&sb, LUT1D_HUE_SRC);
    if (need_half) cg_sb_puts(&sb, LUT1D_HALF_SRC);
    if (need_lut3d) cg_sb_puts(&sb, LUT3D_SRC);
    if (need_glow) cg_sb_puts(&sb, FIXEDFUNC_SRC_GLOW);
    if (need_darktodim) cg_sb_puts(&sb, FIXEDFUNC_SRC_DARKTODIM);
    if (need_rgbhsv) cg_sb_puts(&sb, FIXEDFUNC_SRC_RGB2HSV);
    if (need_xyz) cg_sb_puts(&sb, FIXEDFUNC_SRC_XYZ);
    if (need_hdr) cg_sb_puts(&sb, FIXEDFUNC_SRC_HDR);
    if (need_camlog) cg_sb_puts(&sb, FIXEDFUNC_SRC_CAMLOG);
    if (need_aces) cg_sb_puts(&sb, FIXEDFUNC_SRC_ACES);
    toc_emit_aces_prelude(&sb, TOC_DIALECT_C, opv, toc_sc_op_count(ops));
    /* embed LUT arrays */
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        /* The array holds length*channels (LUT1D) / size^3*3 (LUT3D) floats;
         * a LUT1D is emitted as 1 or 3 channels, never past that count. */
        if (op->kind == TOC_OP_LUT1D || op->kind == TOC_OP_LUT1D_HALF) {
            size_t cnt = toc_sc_lut1d_count(&op->lut1d);
            size_t n = (size_t)op->lut1d.length *
                       (op->lut1d.channels == 1 ? 1 : 3);
            emit_lut_array(&sb, (int)k, toc_sc_lut1d_data(&op->lut1d, cnt),
                           n < cnt ? n : cnt);
        } else if (op->kind == TOC_OP_LUT3D) {
            size_t cnt = toc_sc_lut3d_count(&op->lut3d);
            emit_lut_array(&sb, (int)k, toc_sc_lut3d_data(&op->lut3d, cnt), cnt);
        }
    }
    cg_sb_puts(&sb, "void ");
    cg_sb_puts(&sb, fname);
    cg_sb_puts(&sb, "(float *rgba, size_t npix){\n  size_t i;\n"
                     "  for(i=0;i<npix;++i){\n"
                     "  float *px=rgba+i*4;\n"
                     "  float r=px[0],g=px[1],b=px[2],a=px[3];\n");
    (void)lut_idx;
    for (k = 0; k < ops->count; ++k) {
        const toc_op *op = &opv[k];
        switch (op->kind) {
            case TOC_OP_MATRIX: op_matrix(&sb, op); break;
            case TOC_OP_RANGE: op_range(&sb, op); break;
            case TOC_OP_EXPONENT: op_exponent(&sb, op); break;
            case TOC_OP_EXP_LINEAR: op_exp_linear(&sb, op); break;
            case TOC_OP_LOG: op_log(&sb, op); break;
            case TOC_OP_LOG_CAMERA: op_logcam(&sb, op); break;
            case TOC_OP_CDL: op_cdl(&sb, op); break;
            case TOC_OP_LUT1D:
            case TOC_OP_LUT1D_HALF:
                if (op->kind == TOC_OP_LUT1D_HALF && op->lut1d.length != 65536) {
                    cg_sb_free(&sb);
                    return TOC_ERROR_UNSUPPORTED;
                }
                if (op->lut1d.hue_adjust)
                    cg_sb_puts(&sb, "  { float in[3]={r,g,b}, c[3]={r,g,b}; ");
                else
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b}; ");
                if (op->kind == TOC_OP_LUT1D_HALF) {
                    cg_sb_puts(&sb, "tc_lut1d_half(tc_lut");
                    cg_sb_int(&sb, (int)k);
                    cg_sb_puts(&sb, ", ");
                    cg_sb_int(&sb, op->lut1d.channels);
                    cg_sb_puts(&sb, ", c); ");
                } else {
                    cg_sb_puts(&sb, "tc_lut1d(tc_lut");
                    cg_sb_int(&sb, (int)k);
                    cg_sb_puts(&sb, ", ");
                    cg_sb_int(&sb, op->lut1d.length);
                    cg_sb_puts(&sb, ", ");
                    cg_sb_int(&sb, op->lut1d.channels);
                    cg_sb_puts(&sb, ", ");
                    emit_hf(&sb, op->lut1d.domain_min);
                    cg_sb_puts(&sb, ", ");
                    emit_hf(&sb, op->lut1d.domain_max);
                    cg_sb_puts(&sb, ", c); ");
                }
                if (op->lut1d.hue_adjust)
                    cg_sb_puts(&sb, "tc_hue_dw3(in, c); ");
                cg_sb_puts(&sb, "r=c[0];g=c[1];b=c[2]; }\n");
                break;
            case TOC_OP_LUT3D:
                cg_sb_puts(&sb, "  { float c[3]={r,g,b}; static const float dn[3]={");
                emit_hf(&sb, op->lut3d.domain_min[0]); cg_sb_putc(&sb, ',');
                emit_hf(&sb, op->lut3d.domain_min[1]); cg_sb_putc(&sb, ',');
                emit_hf(&sb, op->lut3d.domain_min[2]);
                cg_sb_puts(&sb, "},dx[3]={");
                emit_hf(&sb, op->lut3d.domain_max[0]); cg_sb_putc(&sb, ',');
                emit_hf(&sb, op->lut3d.domain_max[1]); cg_sb_putc(&sb, ',');
                emit_hf(&sb, op->lut3d.domain_max[2]);
                cg_sb_puts(&sb, "}; tc_lut3d(tc_lut");
                cg_sb_int(&sb, (int)k);
                cg_sb_puts(&sb, ", ");
                cg_sb_int(&sb, op->lut3d.size);
                cg_sb_puts(&sb, ", dn, dx, ");
                cg_sb_int(&sb,
                           op->lut3d.interp == TOC_INTERP_TETRAHEDRAL ? 1 : 0);
                cg_sb_puts(&sb, ", c); r=c[0];g=c[1];b=c[2]; }\n");
                break;
            case TOC_OP_FIXEDFUNC: {
                int s = op->u.fixedfunc.style;
                int n = op->u.fixedfunc.nparams;
                if (toc_is_aces_emit_op(op)) {
                    toc_emit_aces_op(&sb, TOC_DIALECT_C, opv, k);
                } else if (s == TOC_FF_REC2100_SURROUND ||
                    s == TOC_FF_REC2100_SURROUND_INV) {
                    float g = op->u.fixedfunc.params[0];
                    float Yc[3] = {0.2627f, 0.6780f, 0.0593f};
                    int inv = (s == TOC_FF_REC2100_SURROUND_INV);
                    float e = inv ? (1.0f / g - 1.0f) : (g - 1.0f);
                    float mn = inv ? toc_powf(TOC_SURROUND_MIN_LUM, g)
                                   : TOC_SURROUND_MIN_LUM;
                    cg_sb_puts(&sb, "  { float Y=");
                    emit_hf(&sb, Yc[0]); cg_sb_puts(&sb, "*r+");
                    emit_hf(&sb, Yc[1]); cg_sb_puts(&sb, "*g+");
                    emit_hf(&sb, Yc[2]); cg_sb_puts(&sb, "*b;");
                    cg_sb_puts(&sb, "float s;if(Y<0.0f)Y=-Y;if(Y<");
                    emit_hf(&sb, mn);
                    cg_sb_puts(&sb, ")Y=");
                    emit_hf(&sb, mn);
                    cg_sb_puts(&sb, ";s=tc_powf(Y,");
                    emit_hf(&sb, e);
                    cg_sb_puts(&sb, ");r*=s;g*=s;b*=s;}\n");
                } else if (n >= 2 &&
                    (s == TOC_FF_ACES_GLOW03 ||
                     s == TOC_FF_ACES_GLOW03_INV ||
                     s == TOC_FF_ACES_GLOW10 ||
                     s == TOC_FF_ACES_GLOW10_INV)) {
                    int inv = (s == TOC_FF_ACES_GLOW03_INV ||
                               s == TOC_FF_ACES_GLOW10_INV);
                    float gg = op->u.fixedfunc.params[0];
                    float gm = op->u.fixedfunc.params[1];
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b};tc_glow(c,");
                    emit_hf(&sb, gg); cg_sb_putc(&sb, ',');
                    emit_hf(&sb, gm); cg_sb_puts(&sb, inv ? ",1);" : ",0);");
                    cg_sb_puts(&sb, " r=c[0];g=c[1];b=c[2];}\n");
                } else if (s == TOC_FF_ACES_DARKTODIM10 ||
                           s == TOC_FF_ACES_DARKTODIM10_INV) {
                    float g = op->u.fixedfunc.params[0];
                    int inv = (s == TOC_FF_ACES_DARKTODIM10_INV);
                    float gamma = inv ? (1.0f / g) : g;
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b};tc_darktodim(c,");
                    emit_hf(&sb, gamma);
                    cg_sb_puts(&sb, "); r=c[0];g=c[1];b=c[2];}\n");
                } else if (n >= 6 &&
                    (s == TOC_FF_ACES_GAMUTCOMP13 ||
                     s == TOC_FF_ACES_GAMUTCOMP13_INV)) {
                    const float *pp = op->u.fixedfunc.params;
                    float pw = pp[6];
                    int inv = (s == TOC_FF_ACES_GAMUTCOMP13_INV);
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b};tc_gamutcomp(c,");
                    emit_hf(&sb, pp[3]); cg_sb_putc(&sb, ',');   /* thr C/M/Y */
                    emit_hf(&sb, pp[4]); cg_sb_putc(&sb, ',');
                    emit_hf(&sb, pp[5]); cg_sb_putc(&sb, ',');
                    emit_hf(&sb, cg_gc_scale(pp[0], pp[3], pw)); cg_sb_putc(&sb, ',');
                    emit_hf(&sb, cg_gc_scale(pp[1], pp[4], pw)); cg_sb_putc(&sb, ',');
                    emit_hf(&sb, cg_gc_scale(pp[2], pp[5], pw)); cg_sb_putc(&sb, ',');
                    emit_hf(&sb, pw); cg_sb_puts(&sb, inv ? ",1);" : ",0);");
                    cg_sb_puts(&sb, " r=c[0];g=c[1];b=c[2];}\n");
                } else if (s == TOC_FF_ACES_RED_MOD_03 ||
                           s == TOC_FF_ACES_RED_MOD_03_INV ||
                           s == TOC_FF_ACES_RED_MOD_10 ||
                           s == TOC_FF_ACES_RED_MOD_10_INV) {
                    int is03 = (s == TOC_FF_ACES_RED_MOD_03 ||
                                s == TOC_FF_ACES_RED_MOD_03_INV);
                    int inv = (s == TOC_FF_ACES_RED_MOD_03_INV ||
                               s == TOC_FF_ACES_RED_MOD_10_INV);
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b};tc_redmod(c,");
                    emit_hf(&sb, is03 ? 0.85f : 0.82f); cg_sb_puts(&sb, ",0.03f,");
                    emit_hf(&sb, is03 ? 1.9098593171027443f : 1.6976527263135504f);
                    cg_sb_puts(&sb, inv ? ",1" : ",0");
                    cg_sb_puts(&sb, is03 ? ",1);" : ",0);");
                    cg_sb_puts(&sb, " r=c[0];g=c[1];b=c[2];}\n");
                } else if (s == TOC_FF_RGB_TO_HSV ||
                           s == TOC_FF_HSV_TO_RGB) {
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b};");
                    cg_sb_puts(&sb, s == TOC_FF_RGB_TO_HSV ?
                        "tc_rgb2hsv(c);" : "tc_hsv2rgb(c);");
                    cg_sb_puts(&sb, " r=c[0];g=c[1];b=c[2];}\n");
                } else if (s >= TOC_FF_XYZ_TO_xyY &&
                           s <= TOC_FF_LUV_TO_XYZ) {
                    int idx = (s == TOC_FF_XYZ_TO_xyY ||
                               s == TOC_FF_xyY_TO_XYZ) ? 0 :
                              (s == TOC_FF_XYZ_TO_uvY ||
                               s == TOC_FF_uvY_TO_XYZ) ? 1 :
                              (s == TOC_FF_XYZ_TO_LUV ||
                               s == TOC_FF_LUV_TO_XYZ) ? 2 : 0;
                    int inv = (s == TOC_FF_xyY_TO_XYZ ||
                               s == TOC_FF_uvY_TO_XYZ ||
                               s == TOC_FF_LUV_TO_XYZ) ? 1 : 0;
                    cg_sb_puts(&sb, "  { float c[3]={r,g,b};");
                    cg_sb_puts(&sb, xyz_call(idx, inv));
                    cg_sb_puts(&sb, "; r=c[0];g=c[1];b=c[2];}\n");
                } else {
                    const char *_Nullable fn = transfer_fn(s);
                    if (fn) {
                        cg_sb_puts(&sb, "  r=");  cg_sb_puts(&sb, fn);
                        cg_sb_puts(&sb, "(r); g="); cg_sb_puts(&sb, fn);
                        cg_sb_puts(&sb, "(g); b="); cg_sb_puts(&sb, fn);
                        cg_sb_puts(&sb, "(b);\n");
                    }
                }
                break;
            }
            case TOC_OP_CURVE:
            case TOC_OP_ACES_OUTPUT:
                toc_emit_aces_op(&sb, TOC_DIALECT_C, opv, k);
                break;
            case TOC_OP_NOOP: break;
            default: /* never leave an op out silently */
                cg_sb_free(&sb);
                return TOC_ERROR_UNSUPPORTED;
        }
    }
    cg_sb_puts(&sb, "  px[0]=r;px[1]=g;px[2]=b;px[3]=a;\n  }\n}\n");
    if (sb.oom) { cg_sb_free(&sb); return TOC_ERROR_OUT_OF_MEMORY; }
    *sb_out = sb;
    return TOC_SUCCESS;
}
