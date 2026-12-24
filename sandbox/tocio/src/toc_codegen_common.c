/*
 * tocio - code shared by the C, GLSL and Metal emitters: the ACES 1.x tone
 * curves and the ACES 2.0 output transform, both directions, and the log curves
 * of the two shader languages.
 *
 * The ACES text is written once, with scalar maths only, and put() adapts it: `@`
 * marks a function definition (`static` in C) and C gets an `f` after every
 * floating literal. The differing built-in functions sit behind the tca_
 * helpers.
 *
 * Reimplemented from OpenColorIO (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_codegen_sb.h"
#include "toc_codegen_common.h"
#include "toc_aces1_tables.h"

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_ident(char c) {
    return is_digit(c) || c == '_' || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z');
}

/* Write dialect-neutral text (see the top of the file). */
static void put(toc_sb *sb, toc_dialect d, const char *__null_terminated text _Noescape) {
    size_t n = toc_strlen(text), i = 0;
    const char *__bidi_indexable s = __null_terminated_to_indexable(text);
    char prev = 0;
    while (i < n) {
        char c = s[i];
        if (c == '@') {
            if (d == TOC_DIALECT_C) cg_sb_puts(sb, "static ");
            prev = ' ';
            ++i;
        } else if (is_digit(c) && !is_ident(prev)) {
            int real = 0;
            while (i < n && (is_digit(s[i]) || s[i] == '.')) {
                if (s[i] == '.') real = 1;
                cg_sb_putc(sb, s[i++]);
            }
            if (real && i < n && s[i] == 'e') {
                cg_sb_putc(sb, s[i++]);
                if (i < n && s[i] == '-') cg_sb_putc(sb, s[i++]);
                while (i < n && is_digit(s[i])) cg_sb_putc(sb, s[i++]);
            }
            if (real && d == TOC_DIALECT_C) cg_sb_putc(sb, 'f');
            prev = '0';
        } else {
            cg_sb_putc(sb, c);
            prev = c;
            ++i;
        }
    }
}
static void num(toc_sb *sb, toc_dialect d, float v) {
    int neg = v < 0.0f;
    if (neg) cg_sb_putc(sb, '('); /* "a-(-1.0)", never "a--1.0" */
    if (d == TOC_DIALECT_C) cg_sb_hexfloat(sb, v);
    else cg_sb_decfloat(sb, v);
    if (neg) cg_sb_putc(sb, ')');
}

static const char *const TCA_GLSL =
    "float tca_log2(float x){return log2(x);}\n"
    "float tca_exp2(float x){return exp2(x);}\n"
    "float tca_pow(float x,float y){return x>0.0?pow(x,y):0.0;}\n"
    "float tca_sqrt(float x){return x>0.0?sqrt(x):0.0;}\n"
    "float tca_sin(float x){return sin(x);}\n"
    "float tca_atan(float y,float x){return atan(y,x);}\n"
    "int tca_int(float x){return int(x);}\n"
    "float tca_flt(int x){return float(x);}\n";
static const char *const TCA_METAL =
    "float tca_log2(float x){return log2(x);}\n"
    "float tca_exp2(float x){return exp2(x);}\n"
    "float tca_pow(float x,float y){return x>0.0?pow(x,y):0.0;}\n"
    "float tca_sqrt(float x){return x>0.0?sqrt(x):0.0;}\n"
    "float tca_sin(float x){return sin(x);}\n"
    "float tca_atan(float y,float x){return atan2(y,x);}\n"
    "int tca_int(float x){return int(x);}\n"
    "float tca_flt(int x){return float(x);}\n";
/* Same approximations as toc_math.c and toc_aces2.c. */
static const char *const TCA_C =
    "static float tca_log2(float x){return tc_log2f(x);}\n"
    "static float tca_exp2(float x){return tc_exp2f(x);}\n"
    "static float tca_pow(float x,float y){return x>0.0f?tc_powf(x,y):0.0f;}\n"
    "static float tca_sqrt(float x){return x>0.0f?tc_exp2f(0.5f*tc_log2f(x)):0.0f;}\n"
    "static float tca_sin(float x){float k=x*0.159154943f,x2;k=(float)(int)(k<0.0f?"
    "k-0.5f:k+0.5f);x-=k*6.28318531f;if(x>1.57079633f)x=3.14159265f-x;else if(x<-1."
    "57079633f)x=-3.14159265f-x;x2=x*x;return x*(1.0f+x2*(-1.0f/6.0f+x2*(1.0f/120.0"
    "f+x2*(-1.0f/5040.0f+x2*(1.0f/362880.0f)))));}\n"
    "static float tca_at1(float z){float z2=z*z;return z*(0.99997726f+z2*(-0.332623"
    "47f+z2*(0.19354346f+z2*(-0.11643287f+z2*(0.05265332f+z2*(-0.0117212f))))));}\n"
    "static float tca_atan(float y,float x){float ax=x<0.0f?-x:x,ay=y<0.0f?-y:y,r;i"
    "f(ax==0.0f&&ay==0.0f)return 0.0f;r=ax>=ay?tca_at1(ay/ax):1.57079633f-tca_at1(a"
    "x/ay);if(x<0.0f)r=3.14159265f-r;return y<0.0f?-r:r;}\n"
    "static int tca_int(float x){return (int)x;}\n"
    "static float tca_flt(int x){return (float)x;}\n";
static const char *const TCA_COMMON =
    "@float tca_max(float a,float b){return a>b?a:b;}\n"
    "@float tca_min(float a,float b){return a<b?a:b;}\n"
    "@float tca_abs(float x){return x<0.0?-x:x;}\n"
    "@float tca_mix(float a,float b,float t){return a+(b-a)*t;}\n";

/* ---- ACES 1.x tone curves ------------------------------------------------ */
/* `const float <name><idx>[n]=...`: column `col` of a spline's segments. */
static void open_table(toc_sb *sb, toc_dialect d, const char *__null_terminated name _Noescape,
                       int idx, int n) {
    cg_sb_puts(sb, d == TOC_DIALECT_C ? "static const float "
                   : d == TOC_DIALECT_GLSL ? "const float " : "constant float ");
    cg_sb_puts(sb, name);
    cg_sb_int(sb, idx);
    cg_sb_putc(sb, '[');
    cg_sb_int(sb, n);
    cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? "]=float[](" : "]={");
}
static void close_table(toc_sb *sb, toc_dialect d) {
    cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? ");\n" : "};\n");
}
static void a1_table(toc_sb *sb, toc_dialect d, const char *__null_terminated name _Noescape,
                     int s, int col) {
    int i, n = TOC_A1_SPLINE[s].count;
    open_table(sb, d, name, s, n);
    for (i = 0; i < n; ++i) {
        if (i) cg_sb_putc(sb, ',');
        num(sb, d, TOC_A1_SEG[TOC_A1_SPLINE[s].first + i][col]);
    }
    close_table(sb, d);
}
static void emit_a1_spline(toc_sb *sb, toc_dialect d, int s) {
    const toc_a1_spline *sp = &TOC_A1_SPLINE[s];
    const float *seg = TOC_A1_SEG[sp->first];
    a1_table(sb, d, "a1k", s, 0);
    a1_table(sb, d, "a1a", s, 1);
    a1_table(sb, d, "a1b", s, 2);
    a1_table(sb, d, "a1c", s, 3);
    put(sb, d, "@float a1f"); cg_sb_int(sb, s);
    put(sb, d, "(float x){int i=0,j;float e=tca_max(x-");
    num(sb, d, sp->kend);
    put(sb, d, ",0.0),t;for(j=1;j<"); cg_sb_int(sb, sp->count);
    put(sb, d, ";j++)if(x>=a1k"); cg_sb_int(sb, s);
    put(sb, d, "[j])i=j;t=tca_max(tca_min(x,"); num(sb, d, sp->kend);
    put(sb, d, ")-a1k"); cg_sb_int(sb, s);
    put(sb, d, "[i],0.0);return ((a1a"); cg_sb_int(sb, s);
    put(sb, d, "[i]*t+a1b"); cg_sb_int(sb, s);
    put(sb, d, "[i])*t+a1c"); cg_sb_int(sb, s);
    put(sb, d, "[i])+e*"); num(sb, d, sp->slope);
    put(sb, d, ";}\n@float a1r"); cg_sb_int(sb, s);
    put(sb, d, "(float y){int i=0,j;float b,c;if(y<="); num(sb, d, seg[3]);
    put(sb, d, ")return "); num(sb, d, seg[0]);
    put(sb, d, ";if(y>="); num(sb, d, sp->yend);
    put(sb, d, ")return "); num(sb, d, sp->kend);
    if (sp->slope > 0.0f) {
        put(sb, d, "+(y-"); num(sb, d, sp->yend);
        put(sb, d, ")/"); num(sb, d, sp->slope);
    }
    put(sb, d, ";for(j=1;j<"); cg_sb_int(sb, sp->count);
    put(sb, d, ";j++)if(y>=a1c"); cg_sb_int(sb, s);
    put(sb, d, "[j])i=j;c=a1c"); cg_sb_int(sb, s);
    put(sb, d, "[i]-y;b=a1b"); cg_sb_int(sb, s);
    put(sb, d, "[i];return a1k"); cg_sb_int(sb, s);
    put(sb, d, "[i]-2.0*c/(b+tca_sqrt(b*b-4.0*a1a"); cg_sb_int(sb, s);
    put(sb, d, "[i]*c));}\n");
}
static void emit_a1_curve(toc_sb *sb, toc_dialect d, int c) {
    int a = TOC_A1_CURVE[c].first, b = TOC_A1_CURVE[c].second;
    emit_a1_spline(sb, d, a);
    if (b >= 0) emit_a1_spline(sb, d, b);
    put(sb, d, "@float a1tc"); cg_sb_int(sb, TOC_A1_CURVE[c].nits);
    put(sb, d, "(float x){x=a1f"); cg_sb_int(sb, a);
    put(sb, d, "(tca_log2(tca_max(x,1.0e-20))*0.301029996);");
    if (b >= 0) {
        put(sb, d, "x=a1f"); cg_sb_int(sb, b); put(sb, d, "(x);");
    }
    put(sb, d, "return tca_exp2(x*3.32192809);}\n@float a1ti");
    cg_sb_int(sb, TOC_A1_CURVE[c].nits);
    put(sb, d, "(float x){x=tca_log2(tca_max(x,1.0e-20))*0.301029996;");
    if (b >= 0) {
        put(sb, d, "x=a1r"); cg_sb_int(sb, b); put(sb, d, "(x);");
    }
    put(sb, d, "return tca_exp2(a1r"); cg_sb_int(sb, a);
    put(sb, d, "(x)*3.32192809);}\n");
}
static const char *const A1_ROLL =
    "@float a1rw(float x,float w){float t=2.0-2.0*x,b=2.0*w-1.5;if(t>1.0)return x;"
    "return t<0.0?w-t*b:w-(t*(1.0-w)+b)*t;}\n"
    "@float a1ri(float y,float w){float b=2.0*w-1.5,e=w-y,t;if(y<0.5)return y;"
    "t=e<0.0?e/b:2.0*e/(b+tca_sqrt(b*b+4.0*(1.0-w)*e));return 1.0-0.5*t;}\n";

static const char *const ACESCC_FN =
    "@float accenc(float x){if(x<3.05175781e-5)x=1.52587891e-5+0.5*x;"
    "return (tca_log2(tca_max(x,1.0e-20))+9.72)/17.52;}\n"
    "@float accdec(float y){float p=tca_exp2(y*17.52-9.72);return y<-0.301369863?"
    "2.0*(p-1.52587891e-5):p;}\n";

/* ---- ACES 2.0 output transform ------------------------------------------- */
static const char *const A2_FUNCS =
    "@float a2cfa(float r){float F=tca_pow(r,0.42);return F/(27.13+F);}\n"
    "@float a2cia(float r){float a=tca_min(r,0.99);return tca_pow(27.13*a/(1.0-a),"
    "1.0/0.42);}\n"
    "@float a2cf(float v){float f=a2cfa(tca_abs(v));return v<0.0?-f:f;}\n"
    "@float a2ci(float v){float f=a2cia(tca_abs(v));return v<0.0?-f:f;}\n"
    "@int a2hi(float h){return h>0.0?tca_int(tca_min(h,359.0)):0;}\n"
    "@float a2toe(float x,float lim,float k1i,float k2i){float k1,k2,k3,mb;if(x>lim)"
    "return x;k2=tca_max(k2i,0.001);k1=tca_sqrt(k1i*k1i+k2*k2);k3=(lim+k1)/(lim+k2);"
    "mb=k3*x-k1;return 0.5*(mb+tca_sqrt(mb*mb+4.0*k2*k3*x));}\n"
    "@float a2toi(float x,float lim,float k1i,float k2i){float k1,k2,k3;if(x>lim)"
    "return x;k2=tca_max(k2i,0.001);k1=tca_sqrt(k1i*k1i+k2*k2);k3=(lim+k1)/(lim+k2);"
    "return (x*x+k1*x)/(k3*(x+k2));}\n"
    "@float a2ccn(float c1,float s1,float sc){float c2=2.0*c1*c1-1.0,s2=2.0*c1*s1,"
    "c3=4.0*c1*c1*c1-3.0*c1,s3=3.0*s1-4.0*s1*s1*s1;return (11.34072*c1+16.46899*c2"
    "+7.8838*c3+14.66441*s1-6.37224*s2+9.19364*s3+77.12896)*sc;}\n"
    "@float a2fg(float J,float at,float lj,float fd){float g=lj*fd,ad;if(J<=at)return"
    " g;ad=tca_log2((lj-at)/tca_max(0.0001,lj-J))*0.301029996;return g*(ad*ad+1.0);}\n"
    "@float a2sj(float J,float M,float fJ,float mJ,float sg){float Ms=M/sg,a=Ms/fJ,"
    "b,c;if(J<fJ){b=1.0-Ms;return 2.0*J/(b+tca_sqrt(b*b+4.0*a*J));}b=-(1.0+Ms+mJ*a);"
    "c=mJ*Ms+J;return -2.0*c/(b-tca_sqrt(b*b-4.0*a*c));}\n"
    "@float a2sl(float iJ,float fJ,float mJ,float sg){return (iJ<fJ?iJ:mJ-iJ)*(iJ-fJ)"
    "/(fJ*sg);}\n"
    "@float a2eM(float Ja,float sl,float ig,float Jm,float Mm,float Jr){return Jr*"
    "tca_pow(Ja/Jr,ig)*Mm/(Jm-sl*Mm);}\n"
    "@float a2bd(float cJ,float cM,float Jm,float gt,float gb,float Ji,float sl,"
    "float Jk){float a=a2eM(Ji,sl,gb,cJ,cM,Jk),b=a2eM(Jm-Ji,-sl,gt,Jm-cJ,cM,Jm-Jk),"
    "ss=0.12*cM,h=tca_max(ss-tca_abs(a-b),0.0)/ss;return tca_min(a,b)-h*h*h*ss/6.0;}\n"
    "@float a2rm(float M,float gb,float rb,int inv){float pr=tca_max(gb/rb,0.75),"
    "th=pr*gb,ro,s,nd;if(M<=th||pr>=1.0)return M;ro=rb-th;s=ro/(ro/(gb-th)-1.0);"
    "nd=(M-th)/s;if(inv==0)return th+s*nd/(1.0+nd);return nd>=1.0?th+s:"
    "th+s*nd/(1.0-nd);}\n";

static void a2_table(toc_sb *sb, toc_dialect d, const char *__null_terminated name _Noescape,
                     int idx, const float v[TOC_ACES2_TSIZE]) {
    int i;
    open_table(sb, d, name, idx, TOC_ACES2_TSIZE);
    for (i = 0; i < TOC_ACES2_TSIZE; ++i) {
        if (i) cg_sb_putc(sb, ',');
        num(sb, d, v[i]);
    }
    close_table(sb, d);
}
/* m[row] . (x, y, z) */
static void a2_row(toc_sb *sb, toc_dialect d, const float m[9], int row,
                   const char *__null_terminated x _Noescape,
                   const char *__null_terminated y _Noescape,
                   const char *__null_terminated z _Noescape) {
    num(sb, d, m[row * 3 + 0]); cg_sb_putc(sb, '*'); cg_sb_puts(sb, x);
    cg_sb_putc(sb, '+');
    num(sb, d, m[row * 3 + 1]); cg_sb_putc(sb, '*'); cg_sb_puts(sb, y);
    cg_sb_putc(sb, '+');
    num(sb, d, m[row * 3 + 2]); cg_sb_putc(sb, '*'); cg_sb_puts(sb, z);
}
/* name[expr] of op idx's tables */
static void a2_at(toc_sb *sb, const char *__null_terminated name _Noescape, int idx,
                  const char *__null_terminated expr _Noescape) {
    cg_sb_puts(sb, name); cg_sb_int(sb, idx);
    cg_sb_putc(sb, '['); cg_sb_puts(sb, expr); cg_sb_putc(sb, ']');
}
static void a2_lerp_at(toc_sb *sb, const char *__null_terminated name _Noescape, int idx) {
    cg_sb_puts(sb, "tca_mix(");
    a2_at(sb, name, idx, "ihi-1"); cg_sb_putc(sb, ',');
    a2_at(sb, name, idx, "ihi"); cg_sb_puts(sb, ",t)");
}
/* Gamut-compress (J0, M0) into (Jc, Mc) with the focus gain taken at Jx. */
static void a2_gamut_step(toc_sb *sb, toc_dialect d, const toc_aces2 *a, int inv) {
    put(sb, d, "  {float sg=a2fg(Jx,at,"); num(sb, d, a->limit_J_max);
    put(sb, d, ","); num(sb, d, a->focus_dist);
    put(sb, d, "),Ji=a2sj(J0,M0,fJ,"); num(sb, d, a->limit_J_max);
    put(sb, d, ",sg),sl=a2sl(Ji,fJ,"); num(sb, d, a->limit_J_max);
    put(sb, d, ",sg),Jk=a2sj(cJ,cM,fJ,"); num(sb, d, a->limit_J_max);
    put(sb, d, ",sg),gb=a2bd(cJ,cM,"); num(sb, d, a->limit_J_max);
    put(sb, d, ",gt,"); num(sb, d, a->lower_hull_gamma_inv);
    put(sb, d, ",Ji,sl,Jk);\n  Jc=J0;Mc=0.0;if(gb>0.0){Mc=a2rm(M0,gb,a2eM(Ji,sl,");
    num(sb, d, a->model_gamma_inv); put(sb, d, ",");
    num(sb, d, a->limit_J_max); put(sb, d, ",rx,");
    num(sb, d, a->limit_J_max);
    put(sb, d, inv ? "),1);Jc=Ji+Mc*sl;}}\n" : "),0);Jc=Ji+Mc*sl;}}\n");
}
/* The per-op function tocAces2_<idx>: r, g, b in, r, g, b out. */
static void emit_aces2(toc_sb *sb, toc_dialect d, const toc_aces2 *a, int inv, int idx) {
    const toc_jmh *pi = inv ? &a->out : &a->in, *po = inv ? &a->in : &a->out;
    a2_table(sb, d, "a2reach_", idx, a->reach_m);
    a2_table(sb, d, "a2hue_", idx, a->hue_table);
    a2_table(sb, d, "a2cJ_", idx, a->cusp_J);
    a2_table(sb, d, "a2cM_", idx, a->cusp_M);
    a2_table(sb, d, "a2cG_", idx, a->cusp_g);
    cg_sb_puts(sb, d == TOC_DIALECT_C ? "static void tocAces2_"
                   : d == TOC_DIALECT_GLSL ? "vec3 tocAces2_" : "float3 tocAces2_");
    cg_sb_int(sb, idx);
    cg_sb_puts(sb, d == TOC_DIALECT_C ? "(float*v){\n  float r=v[0],g=v[1],b=v[2];\n"
                   : d == TOC_DIALECT_GLSL ? "(vec3 v){\n  float r=v.r,g=v.g,b=v.b;\n"
                                           : "(float3 v){\n  float r=v.r,g=v.g,b=v.b;\n");
    /* RGB -> cone response -> Aab -> JMh */
    put(sb, d, "  float x=a2cf("); a2_row(sb, d, pi->rgb_to_cam, 0, "r", "g", "b");
    put(sb, d, "),y=a2cf("); a2_row(sb, d, pi->rgb_to_cam, 1, "r", "g", "b");
    put(sb, d, "),z=a2cf("); a2_row(sb, d, pi->rgb_to_cam, 2, "r", "g", "b");
    put(sb, d, ");\n  float A="); a2_row(sb, d, pi->cone_to_aab, 0, "x", "y", "z");
    put(sb, d, ",ca="); a2_row(sb, d, pi->cone_to_aab, 1, "x", "y", "z");
    put(sb, d, ",cb="); a2_row(sb, d, pi->cone_to_aab, 2, "x", "y", "z");
    put(sb, d, ",J=0.0,M=0.0,h=0.0,J0,M0,Jc,Mc,Y,f;\n"
               "  if(A>0.0){J=100.0*tca_pow(A,"); num(sb, d, pi->cz);
    put(sb, d, ");M=tca_sqrt(ca*ca+cb*cb);h=tca_atan(cb,ca)*57.2957795;"
               "if(h<0.0)h+=360.0;}else A=0.0;\n"
               "  int hi=a2hi(h);float rx=tca_mix(");
    a2_at(sb, "a2reach_", idx, "hi+1"); cg_sb_putc(sb, ',');
    a2_at(sb, "a2reach_", idx, "hi+2");
    put(sb, d, ",tca_min(h-tca_flt(hi),1.0));\n"
               "  float hr=h*0.0174532925,c1=tca_sin(hr+1.57079633),s1=tca_sin(hr),Mn=a2ccn(c1,s1,");
    num(sb, d, a->cc_scale); put(sb, d, ");\n");
    if (!inv) {
        /* tonescale on A, then chroma compression */
        put(sb, d, "  Y=a2cia("); num(sb, d, a->in.A_w_J); put(sb, d, "*A)/");
        num(sb, d, a->in.F_L_n);
        put(sb, d, ";f="); num(sb, d, a->ts_m_2); put(sb, d, "*tca_pow(Y/(Y+");
        num(sb, d, a->ts_s_2); put(sb, d, "),"); num(sb, d, a->ts_g);
        put(sb, d, ");Y=f*f/(f+"); num(sb, d, a->ts_t_1); put(sb, d, ")*");
        num(sb, d, a->ts_n_r);
        put(sb, d, ";\n  J0=100.0*tca_pow(a2cfa(Y*"); num(sb, d, a->in.F_L_n);
        put(sb, d, ")*"); num(sb, d, a->in.inv_A_w_J); put(sb, d, ",");
        num(sb, d, a->in.cz);
        put(sb, d, ");M0=M;\n  if(M!=0.0){float n=J0/"); num(sb, d, a->limit_J_max);
        put(sb, d, ",sn=tca_max(0.0,1.0-n),lm=tca_pow(n,"); num(sb, d, a->model_gamma_inv);
        put(sb, d, ")*rx/Mn;\n  M0=M*tca_pow(J0/J,"); num(sb, d, a->model_gamma_inv);
        put(sb, d, ")/Mn;M0=lm-a2toe(lm-M0,lm-0.001,sn*"); num(sb, d, a->cc_sat);
        put(sb, d, ",tca_sqrt(n*n+"); num(sb, d, a->cc_sat_thr);
        put(sb, d, "));M0=a2toe(M0,lm,n*"); num(sb, d, a->cc_compr);
        put(sb, d, ",sn)*Mn;}\n");
    } else {
        put(sb, d, "  J0=J;M0=M;\n");
    }
    put(sb, d, "  Jc=tca_max(J0,0.0);Mc=0.0;\n  if(J0>0.0&&M0>0.0&&J0<=");
    num(sb, d, a->limit_J_max);
    put(sb, d, "){int i=hi+1,ilo=i+("); cg_sb_int(sb, a->hue_search_lo);
    put(sb, d, "),ihi=i+("); cg_sb_int(sb, a->hue_search_hi);
    put(sb, d, "),it;float t,cJ,cM,gt,fJ,at,Jx=J0;\n  if(ilo<0)ilo=0;if(ihi>");
    cg_sb_int(sb, TOC_ACES2_NOMINAL + 1);
    put(sb, d, ")ihi="); cg_sb_int(sb, TOC_ACES2_NOMINAL + 1);
    put(sb, d, ";\n  for(it=0;it<16;it++)if(ilo+1<ihi){if(h>");
    a2_at(sb, "a2hue_", idx, "i");
    put(sb, d, ")ilo=i;else ihi=i;i=(ilo+ihi)/2;}\n  if(ihi<1)ihi=1;t=(h-");
    a2_at(sb, "a2hue_", idx, "ihi-1"); put(sb, d, ")/(");
    a2_at(sb, "a2hue_", idx, "ihi"); put(sb, d, "-");
    a2_at(sb, "a2hue_", idx, "ihi-1"); put(sb, d, ");\n  cJ=");
    a2_lerp_at(sb, "a2cJ_", idx); put(sb, d, ";cM=");
    a2_lerp_at(sb, "a2cM_", idx); put(sb, d, ";gt=");
    a2_lerp_at(sb, "a2cG_", idx); put(sb, d, ";\n  fJ=tca_mix(cJ,");
    num(sb, d, a->mid_J); put(sb, d, ",tca_min(1.0,1.3-cJ/");
    num(sb, d, a->limit_J_max); put(sb, d, "));at=tca_mix(cJ,");
    num(sb, d, a->limit_J_max); put(sb, d, ",0.3);\n");
    if (inv) {
        put(sb, d, "  if(J0>at){\n");
        a2_gamut_step(sb, d, a, 1);
        put(sb, d, "  Jx=Jc;}\n");
    }
    a2_gamut_step(sb, d, a, inv);
    put(sb, d, "  }\n");
    if (inv) {
        /* inverse tonescale on J, then chroma expansion */
        put(sb, d, "  Y=a2cia("); num(sb, d, a->in.A_w_J);
        put(sb, d, "*tca_pow(Jc*0.01,"); num(sb, d, a->in.inv_cz); put(sb, d, "))/");
        num(sb, d, a->in.F_L_n);
        put(sb, d, ";Y=tca_min(Y*0.01,"); num(sb, d, a->ts_inv_limit);
        put(sb, d, ");f=0.5*(Y+tca_sqrt(Y*(Y+4.0*"); num(sb, d, a->ts_t_1);
        put(sb, d, ")));\n  Y=f>0.0?"); num(sb, d, a->ts_s_2);
        put(sb, d, "/(tca_pow("); num(sb, d, a->ts_m_2);
        put(sb, d, "/f,"); num(sb, d, 1.0f / a->ts_g);
        put(sb, d, ")-1.0):0.0;\n  J=100.0*tca_pow(a2cfa(Y*"); num(sb, d, a->in.F_L_n);
        put(sb, d, ")*"); num(sb, d, a->in.inv_A_w_J); put(sb, d, ",");
        num(sb, d, a->in.cz);
        put(sb, d, ");M=0.0;\n  if(Mc!=0.0&&J>0.0){float n=Jc/"); num(sb, d, a->limit_J_max);
        put(sb, d, ",sn=tca_max(0.0,1.0-n),lm=tca_pow(n,"); num(sb, d, a->model_gamma_inv);
        put(sb, d, ")*rx/Mn;\n  M=a2toi(Mc/Mn,lm,n*"); num(sb, d, a->cc_compr);
        put(sb, d, ",sn);M=lm-a2toi(lm-M,lm-0.001,sn*"); num(sb, d, a->cc_sat);
        put(sb, d, ",tca_sqrt(n*n+"); num(sb, d, a->cc_sat_thr);
        put(sb, d, "));\n  M=M*Mn*tca_pow(J/Jc,"); num(sb, d, a->model_gamma_inv);
        put(sb, d, ");}\n");
    } else {
        put(sb, d, "  J=Jc;M=Mc;\n");
    }
    /* JMh -> Aab -> cone response -> RGB */
    put(sb, d, "  A=tca_pow(J*0.01,"); num(sb, d, po->inv_cz);
    put(sb, d, ");ca=M*c1;cb=M*s1;\n  x=a2ci("); a2_row(sb, d, po->aab_to_cone, 0, "A", "ca", "cb");
    put(sb, d, ");y=a2ci("); a2_row(sb, d, po->aab_to_cone, 1, "A", "ca", "cb");
    put(sb, d, ");z=a2ci("); a2_row(sb, d, po->aab_to_cone, 2, "A", "ca", "cb");
    put(sb, d, ");\n  r="); a2_row(sb, d, po->cam_to_rgb, 0, "x", "y", "z");
    put(sb, d, ";g="); a2_row(sb, d, po->cam_to_rgb, 1, "x", "y", "z");
    put(sb, d, ";b="); a2_row(sb, d, po->cam_to_rgb, 2, "x", "y", "z");
    cg_sb_puts(sb, d == TOC_DIALECT_C ? ";\n  v[0]=r;v[1]=g;v[2]=b;\n}\n"
                   : d == TOC_DIALECT_GLSL ? ";\n  return vec3(r,g,b);\n}\n"
                                           : ";\n  return float3(r,g,b);\n}\n");
}

/* ---- log curves in GLSL and Metal ---------------------------------------- */
static void vec(toc_sb *sb, toc_dialect d, const float v[3]) {
    cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? "vec3(" : "float3(");
    cg_sb_decfloat(sb, v[0]); cg_sb_putc(sb, ',');
    cg_sb_decfloat(sb, v[1]); cg_sb_putc(sb, ',');
    cg_sb_decfloat(sb, v[2]); cg_sb_putc(sb, ')');
}
static void vec1(toc_sb *sb, toc_dialect d, float v) {
    cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? "vec3(" : "float3(");
    cg_sb_decfloat(sb, v);
    cg_sb_putc(sb, ')');
}
/* The affine log curve: ls*log_base(ns*x + no) + lo, or its inverse. The
 * logarithm's argument stops at FLT_MIN, as in the interpreter. */
static void log_curve(toc_sb *sb, toc_dialect d, const float ls[3], const float lo[3],
                      const float ns[3], const float no[3], float base, int inv) {
    if (!inv) {
        vec(sb, d, ls); cg_sb_puts(sb, " * log2(max("); vec(sb, d, ns);
        cg_sb_puts(sb, " * v.rgb + "); vec(sb, d, no); cg_sb_puts(sb, ", ");
        vec1(sb, d, 1.1754944e-38f);
        cg_sb_puts(sb, ")) / log2("); cg_sb_decfloat(sb, base);
        cg_sb_puts(sb, ") + "); vec(sb, d, lo);
    } else {
        cg_sb_puts(sb, "(pow("); vec1(sb, d, base);
        cg_sb_puts(sb, ", (v.rgb - "); vec(sb, d, lo);
        cg_sb_puts(sb, ") / "); vec(sb, d, ls);
        cg_sb_puts(sb, ") - "); vec(sb, d, no);
        cg_sb_puts(sb, ") / "); vec(sb, d, ns);
    }
}
void toc_emit_shader_log(toc_sb *sb, toc_dialect d, const toc_op *op) {
    cg_sb_puts(sb, "  v.rgb = ");
    if (op->kind == TOC_OP_LOG) {
        log_curve(sb, d, op->u.log.log_slope, op->u.log.log_offset,
                  op->u.log.lin_slope, op->u.log.lin_offset, op->u.log.base,
                  op->u.log.inverse);
    } else {
        /* the straight part up to the break, then the curve */
        const float *sl = op->u.logcam.linear_slope, *of = op->u.logcam.linear_offset;
        const float *bk = op->u.logcam.lin_break;
        float brk[3];
        int c, inv = op->u.logcam.inverse;
        for (c = 0; c < 3; ++c) brk[c] = inv ? sl[c] * bk[c] + of[c] : bk[c];
        cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? "mix(" : "select(");
        if (inv) {
            cg_sb_puts(sb, "(v.rgb - "); vec(sb, d, of);
            cg_sb_puts(sb, ") / "); vec(sb, d, sl);
        } else {
            vec(sb, d, sl); cg_sb_puts(sb, " * v.rgb + "); vec(sb, d, of);
        }
        cg_sb_puts(sb, ", ");
        log_curve(sb, d, op->u.logcam.log_slope, op->u.logcam.log_offset,
                  op->u.logcam.lin_slope, op->u.logcam.lin_offset,
                  op->u.logcam.base, inv);
        cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? ", greaterThan(v.rgb, " : ", v.rgb > ");
        vec(sb, d, brk);
        cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? "))" : ")");
    }
    cg_sb_puts(sb, ";\n");
}

/* ---- entry points --------------------------------------------------------- */
static int is_tonecurve(const toc_op *op) {
    return op->kind == TOC_OP_FIXEDFUNC &&
           (op->u.fixedfunc.style == TOC_FF_ACES_TONECURVE10 ||
            op->u.fixedfunc.style == TOC_FF_ACES_TONECURVE10_INV);
}
static int is_roll(const toc_op *op) {
    return op->kind == TOC_OP_FIXEDFUNC &&
           (op->u.fixedfunc.style == TOC_FF_ACES_ROLLWHITE10 ||
            op->u.fixedfunc.style == TOC_FF_ACES_ROLLWHITE10_INV);
}
static int is_acescc(const toc_op *op) {
    return op->kind == TOC_OP_FIXEDFUNC &&
           (op->u.fixedfunc.style == TOC_FF_LIN_TO_ACESCC ||
            op->u.fixedfunc.style == TOC_FF_ACESCC_TO_LIN);
}
int toc_is_aces_emit_op(const toc_op *op) {
    return op->kind == TOC_OP_ACES_OUTPUT || is_tonecurve(op) || is_roll(op) ||
           is_acescc(op);
}

void toc_emit_aces_prelude(toc_sb *sb, toc_dialect d,
                           const toc_op *__counted_by(n) ops, size_t n) {
    int curve[TOC_A1_NCURVE], any = 0, roll = 0, acc = 0, a2 = 0, c;
    size_t k;
    for (c = 0; c < TOC_A1_NCURVE; ++c) curve[c] = 0;
    for (k = 0; k < n; ++k) {
        if (is_tonecurve(&ops[k])) curve[toc_a1_curve_for(ops[k].u.fixedfunc.params[0])] = 1;
        else if (is_roll(&ops[k])) roll = 1;
        else if (is_acescc(&ops[k])) acc = 1;
        else if (ops[k].kind == TOC_OP_ACES_OUTPUT) a2 = 1;
        else continue;
        any = 1;
    }
    if (!any) return;
    cg_sb_puts(sb, d == TOC_DIALECT_C ? TCA_C : d == TOC_DIALECT_GLSL ? TCA_GLSL : TCA_METAL);
    put(sb, d, TCA_COMMON);
    for (c = 0; c < TOC_A1_NCURVE; ++c)
        if (curve[c]) emit_a1_curve(sb, d, c);
    if (roll) put(sb, d, A1_ROLL);
    if (acc) put(sb, d, ACESCC_FN);
    if (!a2) return;
    put(sb, d, A2_FUNCS);
    for (k = 0; k < n; ++k) {
        if (ops[k].kind == TOC_OP_ACES_OUTPUT) {
            const toc_aces2 *_Nullable t = toc_sc_aces2(&ops[k]);
            if (t) emit_aces2(sb, d, t, ops[k].aces.inverse, (int)k);
        }
    }
}

/* fn(<ch><tail>) for the three channels. */
static void emit_channels(toc_sb *sb, toc_dialect d, const char *__null_terminated fn _Noescape,
                          int id, float arg, int has_arg) {
    static const char *__null_terminated const cc[3] = {"r", "g", "b"};
    int c;
    if (d != TOC_DIALECT_C)
        cg_sb_puts(sb, d == TOC_DIALECT_GLSL ? "  v.rgb=vec3(" : "  v.rgb=float3(");
    for (c = 0; c < 3; ++c) {
        if (d == TOC_DIALECT_C) {
            cg_sb_puts(sb, c ? " " : "  "); cg_sb_puts(sb, cc[c]); cg_sb_putc(sb, '=');
        } else if (c) {
            cg_sb_putc(sb, ',');
        }
        cg_sb_puts(sb, fn);
        if (id) cg_sb_int(sb, id);
        cg_sb_puts(sb, d == TOC_DIALECT_C ? "(" : "(v."); cg_sb_puts(sb, cc[c]);
        if (has_arg) { cg_sb_putc(sb, ','); num(sb, d, arg); }
        cg_sb_putc(sb, ')');
        if (d == TOC_DIALECT_C) cg_sb_putc(sb, ';');
    }
    cg_sb_puts(sb, d == TOC_DIALECT_C ? "\n" : ");\n");
}

/* TOC_FF_RGB_TO_HSV .. TOC_FF_LUV_TO_XYZ, the same text in GLSL and Metal. */
static const char *__null_terminated const SHADER_COLOR[] = {
    /* RGB_TO_HSV */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float mn=min(x,min(y,z)),mx=max(x,max(y,z)),d=mx-mn,h=0.0,s=0.0;\n"
    "  if(d!=0.0){if(mx!=0.0)s=d/mx;\n"
    "  if(x==mx)h=(y-z)/d;else if(y==mx)h=2.0+(z-x)/d;else h=4.0+(x-y)/d;\n"
    "  if(h<0.0)h+=6.0;h*=0.16666667;}\n"
    "  if(-mn>mx)s=d/-mn;\n"
    "  v.r=h;v.g=s;v.b=mn<0.0?mx+mn:mx; }\n",
    /* HSV_TO_RGB */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float h=(x-floor(x))*6.0,s=clamp(y,0.0,1.999),mn=z*(1.0-s),mx=z;\n"
    "  if(s>1.0){mn=z*(1.0-s)/(2.0-s);mx=z-mn;}\n"
    "  if(z<0.0){mn=z/(2.0-s);mx=z-mn;}\n"
    "  v.r=clamp(abs(h-3.0)-1.0,0.0,1.0)*(mx-mn)+mn;\n"
    "  v.g=clamp(2.0-abs(h-2.0),0.0,1.0)*(mx-mn)+mn;\n"
    "  v.b=clamp(2.0-abs(h-4.0),0.0,1.0)*(mx-mn)+mn; }\n",
    /* XYZ_TO_xyY */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float d=x+y+z;d=d==0.0?0.0:1.0/d;\n"
    "  v.r=x*d;v.g=y*d;v.b=y; }\n",
    /* xyY_TO_XYZ */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float d=y==0.0?0.0:1.0/y;\n"
    "  v.r=z*x*d;v.g=z;v.b=z*(1.0-x-y)*d; }\n",
    /* XYZ_TO_uvY */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float d=x+15.0*y+3.0*z;d=d==0.0?0.0:1.0/d;\n"
    "  v.r=4.0*x*d;v.g=9.0*y*d;v.b=y; }\n",
    /* uvY_TO_XYZ */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float d=y==0.0?0.0:1.0/y;\n"
    "  v.r=2.25*z*x*d;v.g=z;v.b=0.75*z*(4.0-x-6.6666667*y)*d; }\n",
    /* XYZ_TO_LUV */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float d=x+15.0*y+3.0*z;d=d==0.0?0.0:1.0/d;\n"
    "  float l=y<=0.008856452?9.032963*y:1.16*pow(y,0.33333333)-0.16;\n"
    "  v.r=l;v.g=13.0*l*(4.0*x*d-0.19783001);v.b=13.0*l*(9.0*y*d-0.46831999); }\n",
    /* LUV_TO_XYZ */
    "  { float x=v.r,y=v.g,z=v.b;\n"
    "  float d=x==0.0?0.0:0.076923077/x,p=y*d+0.19783001,q=z*d+0.46831999;\n"
    "  float t=(x+0.16)*0.86206897,l=x<=0.08?0.11070565*x:t*t*t;\n"
    "  d=q==0.0?0.0:0.25/q;\n"
    "  v.r=9.0*l*p*d;v.g=l;v.b=l*(12.0-3.0*p-20.0*q)*d; }\n"};

int toc_emit_shader_color(toc_sb *sb, int style) {
    if (style < TOC_FF_RGB_TO_HSV || style > TOC_FF_LUV_TO_XYZ) return 0;
    cg_sb_puts(sb, SHADER_COLOR[style - TOC_FF_RGB_TO_HSV]);
    return 1;
}

void toc_emit_aces_op(toc_sb *sb, toc_dialect d, const toc_op *op, size_t k) {
    if (op->kind == TOC_OP_ACES_OUTPUT) {
        cg_sb_puts(sb, d == TOC_DIALECT_C ? "  { float c[3]={r,g,b};tocAces2_"
                                          : "  v.rgb = tocAces2_");
        cg_sb_int(sb, (int)k);
        cg_sb_puts(sb, d == TOC_DIALECT_C ? "(c);r=c[0];g=c[1];b=c[2];}\n" : "(v.rgb);\n");
    } else if (is_tonecurve(op)) {
        emit_channels(sb, d, op->u.fixedfunc.style == TOC_FF_ACES_TONECURVE10 ? "a1tc" : "a1ti",
                      TOC_A1_CURVE[toc_a1_curve_for(op->u.fixedfunc.params[0])].nits, 0.0f, 0);
    } else if (is_acescc(op)) {
        emit_channels(sb, d, op->u.fixedfunc.style == TOC_FF_LIN_TO_ACESCC ? "accenc" : "accdec",
                      0, 0.0f, 0);
    } else {
        emit_channels(sb, d, op->u.fixedfunc.style == TOC_FF_ACES_ROLLWHITE10 ? "a1rw" : "a1ri",
                      0, op->u.fixedfunc.params[0], 1);
    }
}
