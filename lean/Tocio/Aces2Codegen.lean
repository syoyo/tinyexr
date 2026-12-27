/-
  TinyEXR - Lean port of the ACES 2.0 parameter-blob codegen emitter
  (`emit_aces2` / `A2_FUNCS` in `toc_codegen_common.c`) for the AOT-C, GLSL
  and Metal dialects.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.CodegenCommon

set_option linter.unusedVariables false

namespace Tocio

/-- Word view of a C `toc_aces2` blob (1919 32-bit words). Word indices match
 * `toc_internal.h`: two `toc_jmh` (41 floats each), 20 scalars, 2 ints, and
 * five 363-entry hue-indexed tables. -/
structure Aces2Blob where
  words : Array UInt32
  deriving Repr

namespace Aces2Blob

def f (b : Aces2Blob) (i : Nat) : Float32 :=
  Float32.ofBits (b.words[i]?.getD 0)
def n (b : Aces2Blob) (i : Nat) : Nat :=
  (b.words[i]?.getD 0).toNat

def ts_n (b : Aces2Blob) := b.f 82
def ts_n_r (b : Aces2Blob) := b.f 83
def ts_g (b : Aces2Blob) := b.f 84
def ts_t_1 (b : Aces2Blob) := b.f 85
def ts_c_t (b : Aces2Blob) := b.f 86
def ts_s_2 (b : Aces2Blob) := b.f 87
def ts_m_2 (b : Aces2Blob) := b.f 89
def ts_inv_limit (b : Aces2Blob) := b.f 91
def cc_sat (b : Aces2Blob) := b.f 93
def cc_sat_thr (b : Aces2Blob) := b.f 94
def cc_compr (b : Aces2Blob) := b.f 95
def cc_scale (b : Aces2Blob) := b.f 96
def limit_J_max (b : Aces2Blob) := b.f 97
def model_gamma_inv (b : Aces2Blob) := b.f 98
def mid_J (b : Aces2Blob) := b.f 99
def focus_dist (b : Aces2Blob) := b.f 100
def lower_hull_gamma_inv (b : Aces2Blob) := b.f 101
def hue_search_lo (b : Aces2Blob) := b.n 102
def hue_search_hi (b : Aces2Blob) := b.n 103

def reach_m (b : Aces2Blob) := 104
def hue_table (b : Aces2Blob) := 467
def cusp_J (b : Aces2Blob) := 830
def cusp_M (b : Aces2Blob) := 1193
def cusp_g (b : Aces2Blob) := 1556

/-- `toc_jmh` field offsets: `in` at 0, `out` at 41. -/
def r2c (base : Nat) := base
def c2r (base : Nat) := base + 9
def c2a (base : Nat) := base + 18
def a2c (base : Nat) := base + 27
def FL_n (base : Nat) := base + 36
def cz (base : Nat) := base + 37
def inv_cz (base : Nat) := base + 38
def A_w_J (base : Nat) := base + 39
def inv_A_w_J (base : Nat) := base + 40

end Aces2Blob

/-- `A2_FUNCS` from `toc_codegen_common.c` (run through `putText`). -/
def a2Funcs : String :=
    "@float a2cfa(float r){float F=tca_pow(r,0.42);return F/(27.13+F);}\n" ++
    "@float a2cia(float r){float a=tca_min(r,0.99);return tca_pow(27.13*a/(1.0-a),1.0/0.42);}\n" ++
    "@float a2cf(float v){float f=a2cfa(tca_abs(v));return v<0.0?-f:f;}\n" ++
    "@float a2ci(float v){float f=a2cia(tca_abs(v));return v<0.0?-f:f;}\n" ++
    "@int a2hi(float h){return h>0.0?tca_int(tca_min(h,359.0)):0;}\n" ++
    "@float a2toe(float x,float lim,float k1i,float k2i){float k1,k2,k3,mb;if(x>lim)return x;k2=tca_max(k2i,0.001);k1=tca_sqrt(k1i*k1i+k2*k2);k3=(lim+k1)/(lim+k2);mb=k3*x-k1;return 0.5*(mb+tca_sqrt(mb*mb+4.0*k2*k3*x));}\n" ++
    "@float a2toi(float x,float lim,float k1i,float k2i){float k1,k2,k3;if(x>lim)return x;k2=tca_max(k2i,0.001);k1=tca_sqrt(k1i*k1i+k2*k2);k3=(lim+k1)/(lim+k2);return (x*x+k1*x)/(k3*(x+k2));}\n" ++
    "@float a2ccn(float c1,float s1,float sc){float c2=2.0*c1*c1-1.0,s2=2.0*c1*s1,c3=4.0*c1*c1*c1-3.0*c1,s3=3.0*s1-4.0*s1*s1*s1;return (11.34072*c1+16.46899*c2+7.8838*c3+14.66441*s1-6.37224*s2+9.19364*s3+77.12896)*sc;}\n" ++
    "@float a2fg(float J,float at,float lj,float fd){float g=lj*fd,ad;if(J<=at)return g;ad=tca_log2((lj-at)/tca_max(0.0001,lj-J))*0.301029996;return g*(ad*ad+1.0);}\n" ++
    "@float a2sj(float J,float M,float fJ,float mJ,float sg){float Ms=M/sg,a=Ms/fJ,b,c;if(J<fJ){b=1.0-Ms;return 2.0*J/(b+tca_sqrt(b*b+4.0*a*J));}b=-(1.0+Ms+mJ*a);c=mJ*Ms+J;return -2.0*c/(b-tca_sqrt(b*b-4.0*a*c));}\n" ++
    "@float a2sl(float iJ,float fJ,float mJ,float sg){return (iJ<fJ?iJ:mJ-iJ)*(iJ-fJ)/(fJ*sg);}\n" ++
    "@float a2eM(float Ja,float sl,float ig,float Jm,float Mm,float Jr){return Jr*tca_pow(Ja/Jr,ig)*Mm/(Jm-sl*Mm);}\n" ++
    "@float a2bd(float cJ,float cM,float Jm,float gt,float gb,float Ji,float sl,float Jk){float a=a2eM(Ji,sl,gb,cJ,cM,Jk),b=a2eM(Jm-Ji,-sl,gt,Jm-cJ,cM,Jm-Jk),ss=0.12*cM,h=tca_max(ss-tca_abs(a-b),0.0)/ss;return tca_min(a,b)-h*h*h*ss/6.0;}\n" ++
    "@float a2rm(float M,float gb,float rb,int inv){float pr=tca_max(gb/rb,0.75),th=pr*gb,ro,s,nd;if(M<=th||pr>=1.0)return M;ro=rb-th;s=ro/(ro/(gb-th)-1.0);nd=(M-th)/s;if(inv==0)return th+s*nd/(1.0+nd);return nd>=1.0?th+s:th+s*nd/(1.0-nd);}\n"

/-- Emit one ACES 2.0 source table (`a2reach_<idx>`, `a2hue_<idx>`, ...). -/
def a2Table (d : Dialect) (name : String) (idx : Nat) (b : Aces2Blob) (off : Nat) : String :=
  let head := (if d.isC then "static const float "
               else if d.isGlsl then "const float " else "constant float ") ++
              name ++ toString idx ++ "[363" ++
              (if d.isGlsl then "]=float[](" else "]={")
  let vals := (List.range 363).map (fun i =>
    numText d (b.f (off + i)))
  head ++ String.intercalate "," vals ++
    (if d.isGlsl then ");\n" else "};\n")

/-- `m[row] . (x, y, z)` from a `toc_jmh` matrix base. -/
def a2Row (d : Dialect) (b : Aces2Blob) (base row : Nat)
    (x y z : String) : String :=
  numText d (b.f (base + row * 3)) ++ "*" ++ x ++ "+" ++
  numText d (b.f (base + row * 3 + 1)) ++ "*" ++ y ++ "+" ++
  numText d (b.f (base + row * 3 + 2)) ++ "*" ++ z

def a2At (name : String) (idx : Nat) (expr : String) : String :=
  name ++ toString idx ++ "[" ++ expr ++ "]"

def a2LerpAt (name : String) (idx : Nat) : String :=
  "tca_mix(" ++ a2At name idx "ihi-1" ++ "," ++ a2At name idx "ihi" ++ ",t)"

/-- Gamut-compress `(J0, M0)` into `(Jc, Mc)` with focus gain taken at `Jx`. -/
def a2GamutStep (d : Dialect) (b : Aces2Blob) (inv : Bool) : String :=
  putText d "  {float sg=a2fg(Jx,at," ++ numText d b.limit_J_max ++
  putText d "," ++ numText d b.focus_dist ++
  putText d "),Ji=a2sj(J0,M0,fJ," ++ numText d b.limit_J_max ++
  putText d ",sg),sl=a2sl(Ji,fJ," ++ numText d b.limit_J_max ++
  putText d ",sg),Jk=a2sj(cJ,cM,fJ," ++ numText d b.limit_J_max ++
  putText d ",sg),gb=a2bd(cJ,cM," ++ numText d b.limit_J_max ++
  putText d ",gt," ++ numText d b.lower_hull_gamma_inv ++
  putText d ",Ji,sl,Jk);\n  Jc=J0;Mc=0.0;if(gb>0.0){Mc=a2rm(M0,gb,a2eM(Ji,sl," ++
  numText d b.model_gamma_inv ++ putText d "," ++ numText d b.limit_J_max ++
  putText d ",rx," ++ numText d b.limit_J_max ++
  putText d (if inv then "),1);Jc=Ji+Mc*sl;}}\n" else "),0);Jc=Ji+Mc*sl;}}\n")

/-- Port of C `emit_aces2`: the per-op ACES 2.0 source function and tables. -/
def emitAces2 (d : Dialect) (b : Aces2Blob) (inv : Bool) (stage : Nat) (idx : Nat) : String :=
  let pi := if inv then 41 else 0
  let po := if inv then 0 else 41
  let jmh := stage == 1
  let tone := stage == 0 || stage == 2
  let gamut := stage == 0 || stage == 3
  let rgb_in := stage == 0 || (jmh && !inv)
  let rgb_out := stage == 0 || (jmh && inv)
  let pi := if jmh then 41 else pi
  let po := if jmh then 41 else po
  let tabs := (if !jmh then a2Table d "a2reach_" idx b b.reach_m else "") ++
    (if gamut then
      a2Table d "a2hue_" idx b b.hue_table ++
      a2Table d "a2cJ_" idx b b.cusp_J ++
      a2Table d "a2cM_" idx b b.cusp_M ++
      a2Table d "a2cG_" idx b b.cusp_g
     else "")
  let sig := (if d.isC then "static void tocAces2_"
              else if d.isGlsl then "vec3 tocAces2_" else "float3 tocAces2_") ++
    toString idx ++
    (if d.isC then "(float*v){\n  float r=v[0],g=v[1],b=v[2];\n"
     else if d.isGlsl then "(vec3 v){\n  float r=v.r,g=v.g,b=v.b;\n"
     else "(float3 v){\n  float r=v.r,g=v.g,b=v.b;\n")
  let s0 := sig ++
    (if rgb_in then
      putText d "  float x=a2cf(" ++ a2Row d b (Aces2Blob.r2c pi) 0 "r" "g" "b" ++
      putText d "),y=a2cf(" ++ a2Row d b (Aces2Blob.r2c pi) 1 "r" "g" "b" ++
      putText d "),z=a2cf(" ++ a2Row d b (Aces2Blob.r2c pi) 2 "r" "g" "b" ++
      putText d ");\n  float A=" ++ a2Row d b (Aces2Blob.c2a pi) 0 "x" "y" "z" ++
      putText d ",ca=" ++ a2Row d b (Aces2Blob.c2a pi) 1 "x" "y" "z" ++
      putText d ",cb=" ++ a2Row d b (Aces2Blob.c2a pi) 2 "x" "y" "z" ++
      putText d ",J=0.0,M=0.0,h=0.0,J0,M0,Jc,Mc,Y,f;\n  if(A>0.0){J=100.0*tca_pow(A," ++
      numText d (b.f (Aces2Blob.cz pi)) ++
      putText d ");M=tca_sqrt(ca*ca+cb*cb);h=tca_atan(cb,ca)*57.2957795;if(h<0.0)h+=360.0;}else A=0.0;\n"
     else
      putText d "  float J=r,M=g,h=tca_abs(b)<8000000.0?b-360.0*tca_flt(tca_int(b/360.0)):0.0,A=tca_pow(tca_abs(r)*0.01," ++
      numText d (b.f (Aces2Blob.inv_cz pi)) ++
      putText d "),x,y,z,ca,cb,J0,M0,Jc=r,Mc=g,Y,f;if(h<0.0)h+=360.0;\n") ++
    putText d "  float hr=h*0.0174532925,c1=tca_sin(hr+1.57079633),s1=tca_sin(hr);\n"
  let s1 := s0 ++
    (if !jmh then
      putText d "  int hi=a2hi(h);float rx=tca_mix(" ++ a2At "a2reach_" idx "hi+1" ++
      putText d "," ++ a2At "a2reach_" idx "hi+2" ++
      putText d ",tca_min(h-tca_flt(hi),1.0));\n  float Mn=a2ccn(c1,s1," ++
      numText d b.cc_scale ++ putText d ");\n"
     else "")
  let s2 := s1 ++
    (if !inv && tone then
      putText d "  Y=a2cia(" ++ numText d (b.f (Aces2Blob.A_w_J pi)) ++
      putText d "*A)/" ++ numText d (b.f (Aces2Blob.FL_n pi)) ++
      putText d ";f=" ++ numText d b.ts_m_2 ++
      putText d "*tca_pow(Y/(Y+" ++ numText d b.ts_s_2 ++
      putText d ")," ++ numText d b.ts_g ++
      putText d ");Y=f*f/(f+" ++ numText d b.ts_t_1 ++
      putText d ")*" ++ numText d b.ts_n_r ++
      putText d ";\n  J0=100.0*tca_pow(a2cfa(Y*" ++
      numText d (b.f (Aces2Blob.FL_n pi)) ++
      putText d ")*" ++ numText d (b.f (Aces2Blob.inv_A_w_J pi)) ++
      putText d "," ++ numText d (b.f (Aces2Blob.cz pi)) ++
      putText d ");if(J<0.0)J0=-J0;M0=M;\n  if(M!=0.0&&J>0.0){float n=J0/" ++
      numText d b.limit_J_max ++
      putText d ",sn=tca_max(0.0,1.0-n),lm=tca_pow(n," ++ numText d b.model_gamma_inv ++
      putText d ")*rx/Mn;\n  M0=M*tca_pow(J0/J," ++ numText d b.model_gamma_inv ++
      putText d ")/Mn;M0=lm-a2toe(lm-M0,lm-0.001,sn*" ++ numText d b.cc_sat ++
      putText d ",tca_sqrt(n*n+" ++ numText d b.cc_sat_thr ++
      putText d "));M0=a2toe(M0,lm,n*" ++ numText d b.cc_compr ++
      putText d ",sn)*Mn;}\n"
     else putText d "  J0=J;M0=M;\n")
  let s3 := s2 ++
    (if gamut then
      putText d "  Jc=tca_max(J0,0.0);Mc=0.0;\n  if(J0>0.0&&M0>0.0&&J0<=" ++
      numText d b.limit_J_max ++
      putText d "){int i=hi+1,ilo=i+(" ++ toString b.hue_search_lo ++
      putText d "),ihi=i+(" ++ toString b.hue_search_hi ++
      putText d "),it;float t,cJ,cM,gt,fJ,at,Jx=J0;\n  if(ilo<0)ilo=0;if(ihi>361)ihi=361;\n  for(it=0;it<16;it++)if(ilo+1<ihi){if(h>" ++
      a2At "a2hue_" idx "i" ++
      putText d ")ilo=i;else ihi=i;i=(ilo+ihi)/2;}\n  if(ihi<1)ihi=1;t=(h-" ++
      a2At "a2hue_" idx "ihi-1" ++
      putText d ")/(" ++ a2At "a2hue_" idx "ihi" ++
      putText d "-" ++ a2At "a2hue_" idx "ihi-1" ++
      putText d ");\n  cJ=" ++ a2LerpAt "a2cJ_" idx ++
      putText d ";cM=" ++ a2LerpAt "a2cM_" idx ++
      putText d ";gt=" ++ a2LerpAt "a2cG_" idx ++
      putText d ";\n  fJ=tca_mix(cJ," ++ numText d b.mid_J ++
      putText d ",tca_min(1.0,1.3-cJ/" ++ numText d b.limit_J_max ++
      putText d "));at=tca_mix(cJ," ++ numText d b.limit_J_max ++
      putText d ",0.3);\n" ++
      (if inv then
        putText d "  if(J0>at){\n" ++ a2GamutStep d b true ++
        putText d "  Jx=Jc;}\n"
       else "") ++
      a2GamutStep d b inv ++
      putText d "  }\n"
     else putText d "  Jc=J0;Mc=M0;\n")
  let s4 := s3 ++
    (if inv && tone then
      putText d "  Y=a2cia(" ++ numText d (b.f (Aces2Blob.A_w_J pi)) ++
      putText d "*tca_pow(tca_abs(Jc)*0.01," ++ numText d (b.f (Aces2Blob.inv_cz pi)) ++
      putText d "))/" ++ numText d (b.f (Aces2Blob.FL_n pi)) ++
      putText d ";Y=tca_min(Y*0.01," ++ numText d b.ts_inv_limit ++
      putText d ");f=0.5*(Y+tca_sqrt(Y*(Y+4.0*" ++ numText d b.ts_t_1 ++
      putText d ")));\n  Y=f>0.0?" ++ numText d b.ts_s_2 ++
      putText d "/(tca_pow(" ++ numText d b.ts_m_2 ++
      putText d "/f," ++ numText d (b.f 0) ++ putText d ")-1.0):0.0;\n"
     else "")
  let s5 := s4 ++
    (if inv && tone then
      putText d "  Y=a2cia(" ++ numText d (b.f (Aces2Blob.A_w_J pi)) ++
      putText d "*tca_pow(tca_abs(Jc)*0.01," ++ numText d (b.f (Aces2Blob.inv_cz pi)) ++
      putText d "))/" ++ numText d (b.f (Aces2Blob.FL_n pi)) ++
      putText d ";Y=tca_min(Y*0.01," ++ numText d b.ts_inv_limit ++
      putText d ");f=0.5*(Y+tca_sqrt(Y*(Y+4.0*" ++ numText d b.ts_t_1 ++
      putText d ")));\n  Y=f>0.0?" ++ numText d b.ts_s_2 ++
      putText d "/(tca_pow(" ++ numText d b.ts_m_2 ++
      putText d "/f," ++ numText d (b.f 0) ++
      putText d ")-1.0):0.0;\n  J=100.0*tca_pow(a2cfa(Y*" ++
      numText d (b.f (Aces2Blob.FL_n pi)) ++
      putText d ")*" ++ numText d (b.f (Aces2Blob.inv_A_w_J pi)) ++
      putText d "," ++ numText d (b.f (Aces2Blob.cz pi)) ++
      putText d ");if(Jc<0.0)J=-J;M=0.0;\n  if(Mc!=0.0&&J>0.0){float n=Jc/" ++
      numText d b.limit_J_max ++
      putText d ",sn=tca_max(0.0,1.0-n),lm=tca_pow(n," ++ numText d b.model_gamma_inv ++
      putText d ")*rx/Mn;\n  M=a2toi(Mc/Mn,lm,n*" ++ numText d b.cc_compr ++
      putText d ",sn);M=lm-a2toi(lm-M,lm-0.001,sn*" ++ numText d b.cc_sat ++
      putText d ",tca_sqrt(n*n+" ++ numText d b.cc_sat_thr ++
      putText d "));\n  M=M*Mn*tca_pow(J/Jc," ++ numText d b.model_gamma_inv ++
      putText d ");}\n"
     else putText d "  J=Jc;M=Mc;\n")
  let s6 := s5 ++
    (if rgb_out then
      putText d "  A=tca_pow(J*0.01," ++ numText d (b.f (Aces2Blob.inv_cz po)) ++
      putText d ");ca=M*c1;cb=M*s1;\n  x=a2ci(" ++
      a2Row d b (Aces2Blob.a2c po) 0 "A" "ca" "cb" ++
      putText d ");y=a2ci(" ++
      a2Row d b (Aces2Blob.a2c po) 1 "A" "ca" "cb" ++
      putText d ");z=a2ci(" ++
      a2Row d b (Aces2Blob.a2c po) 2 "A" "ca" "cb" ++
      putText d ");\n  r=" ++
      a2Row d b (Aces2Blob.c2r po) 0 "x" "y" "z" ++
      putText d ";g=" ++
      a2Row d b (Aces2Blob.c2r po) 1 "x" "y" "z" ++
      putText d ";b=" ++
      a2Row d b (Aces2Blob.c2r po) 2 "x" "y" "z"
     else
      putText d "  r=J;g=M;b=h") ++
    (if d.isC then ";\n  v[0]=r;v[1]=g;v[2]=b;\n}\n"
     else if d.isGlsl then ";\n  return vec3(r,g,b);\n}\n"
     else ";\n  return float3(r,g,b);\n}\n")
  tabs ++ s6

/-- All ACES 2.0 per-op functions and tables, preceded once by `A2_FUNCS`. -/
def aces2Prelude (d : Dialect) (full : List (Aces2Blob × Bool × Nat)) : String :=
  if full.isEmpty then "" else
    let rec go (k : Nat) : List (Aces2Blob × Bool × Nat) → String
      | [] => ""
      | (b, inv, st) :: rest => emitAces2 d b inv st k ++ go (k + 1) rest
    putText d a2Funcs ++ go 0 full

end Tocio
