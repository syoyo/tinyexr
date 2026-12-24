/-
  TinyEXR - Lean 4 formalization of the text shared by the tocio C, GLSL and
  Metal emitters (`toc_codegen_common.c`): the ACES 1.x tone curves, the white
  roll-off, the ACEScc curve and the shader log curves.

  Written once with scalar maths; `put` adapts it to a dialect. The per-op
  ACES 2.0 functions are outside the model (they embed the hue tables of
  `toc_aces2.c`).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.Aces1Tables

namespace Tocio

/-- `toc_dialect`, with its float literal writer (`toc_sb_hexfloat` for C,
`toc_sb_decfloat` for the shaders). -/
structure Dialect where
  isC : Bool
  isGlsl : Bool
  lit : UInt32 → String

private def isDig (c : Char) : Bool := c >= '0' && c <= '9'
private def isIdentCh (c : Char) : Bool :=
  isDig c || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')

/-- `put`: `@` marks a definition (`static ` in C) and C floating literals get
an `f`. -/
def putText (d : Dialect) (text : String) : String :=
  let cs := text.toList
  String.ofList (go (cs.length + 1) ' ' cs)
where
  go (fuel : Nat) (prev : Char) (s : List Char) : List Char :=
    match fuel, s with
    | 0, _ => []
    | _, [] => []
    | f + 1, c :: rest =>
      if c == '@' then (if d.isC then "static ".toList else []) ++ go f ' ' rest
      else if isDig c && !isIdentCh prev then
        let m := s.takeWhile (fun x => isDig x || x == '.')
        let real := m.contains '.'
        let r1 := s.drop m.length
        let ex : List Char :=
          match real, r1 with
          | true, 'e' :: '-' :: r => 'e' :: '-' :: r.takeWhile isDig
          | true, 'e' :: r => 'e' :: r.takeWhile isDig
          | _, _ => []
        m ++ ex ++ (if real && d.isC then ['f'] else []) ++ go f '0' (r1.drop ex.length)
      else c :: go f c rest

/-- `num`: negative literals are parenthesised. -/
def numText (d : Dialect) (v : Float32) : String :=
  if v < 0.0 then "(" ++ d.lit v.toBits ++ ")" else d.lit v.toBits

def tcaC : String :=
  "static float tca_log2(float x){return tc_log2f(x);}\nstatic float tca_exp2(float x){return tc_exp2f(x);}\nstatic float tca_pow(float x,float y){return x>0.0f?tc_powf(x,y):0.0f;}\nstatic float tca_sqrt(float x){return x>0.0f?tc_exp2f(0.5f*tc_log2f(x)):0.0f;}\nstatic float tca_sin(float x){float k=x*0.159154943f,x2;k=(float)(int)(k<0.0f?k-0.5f:k+0.5f);x-=k*6.28318531f;if(x>1.57079633f)x=3.14159265f-x;else if(x<-1.57079633f)x=-3.14159265f-x;x2=x*x;return x*(1.0f+x2*(-1.0f/6.0f+x2*(1.0f/120.0f+x2*(-1.0f/5040.0f+x2*(1.0f/362880.0f)))));}\nstatic float tca_at1(float z){float z2=z*z;return z*(0.99997726f+z2*(-0.33262347f+z2*(0.19354346f+z2*(-0.11643287f+z2*(0.05265332f+z2*(-0.0117212f))))));}\nstatic float tca_atan(float y,float x){float ax=x<0.0f?-x:x,ay=y<0.0f?-y:y,r;if(ax==0.0f&&ay==0.0f)return 0.0f;r=ax>=ay?tca_at1(ay/ax):1.57079633f-tca_at1(ax/ay);if(x<0.0f)r=3.14159265f-r;return y<0.0f?-r:r;}\nstatic int tca_int(float x){return (int)x;}\nstatic float tca_flt(int x){return (float)x;}\n"

def tcaGlsl : String :=
  "float tca_log2(float x){return log2(x);}\nfloat tca_exp2(float x){return exp2(x);}\nfloat tca_pow(float x,float y){return x>0.0?pow(x,y):0.0;}\nfloat tca_sqrt(float x){return x>0.0?sqrt(x):0.0;}\nfloat tca_sin(float x){return sin(x);}\nfloat tca_atan(float y,float x){return atan(y,x);}\nint tca_int(float x){return int(x);}\nfloat tca_flt(int x){return float(x);}\n"

def tcaMetal : String :=
  "float tca_log2(float x){return log2(x);}\nfloat tca_exp2(float x){return exp2(x);}\nfloat tca_pow(float x,float y){return x>0.0?pow(x,y):0.0;}\nfloat tca_sqrt(float x){return x>0.0?sqrt(x):0.0;}\nfloat tca_sin(float x){return sin(x);}\nfloat tca_atan(float y,float x){return atan2(y,x);}\nint tca_int(float x){return int(x);}\nfloat tca_flt(int x){return float(x);}\n"

def tcaCommon : String :=
  "@float tca_max(float a,float b){return a>b?a:b;}\n@float tca_min(float a,float b){return a<b?a:b;}\n@float tca_abs(float x){return x<0.0?-x:x;}\n@float tca_mix(float a,float b,float t){return a+(b-a)*t;}\n"

def a1Roll : String :=
  "@float a1rw(float x,float w){float t=2.0-2.0*x,b=2.0*w-1.5;if(t>1.0)return x;return t<0.0?w-t*b:w-(t*(1.0-w)+b)*t;}\n@float a1ri(float y,float w){float b=2.0*w-1.5,e=w-y,t;if(y<0.5)return y;t=e<0.0?e/b:2.0*e/(b+tca_sqrt(b*b+4.0*(1.0-w)*e));return 1.0-0.5*t;}\n"

def acesccFn : String :=
  "@float accenc(float x){if(x<3.05175781e-5)x=1.52587891e-5+0.5*x;return (tca_log2(tca_max(x,1.0e-20))+9.72)/17.52;}\n@float accdec(float y){float p=tca_exp2(y*17.52-9.72);return y<-0.301369863?2.0*(p-1.52587891e-5):p;}\n"


/-- `a1_table`. -/
def a1Table (d : Dialect) (name : String) (s : Nat) (vals : List Float32) : String :=
  (if d.isC then "static const float " else if d.isGlsl then "const float "
   else "constant float ") ++ name ++ toString s ++ "[" ++ toString vals.length ++
  (if d.isGlsl then "]=float[](" else "]={") ++
  String.intercalate "," (vals.map (numText d)) ++ (if d.isGlsl then ");\n" else "};\n")

/-- `emit_a1_spline`. -/
def emitA1Spline (d : Dialect) (s : Nat) (sp : A1Spline Float32) : String :=
  let i := toString s
  let n := toString sp.segs.length
  let p := putText d
  let h := sp.segs.headD ⟨0.0, 0.0, 0.0, 0.0⟩
  a1Table d "a1k" s (sp.segs.map (·.k)) ++ a1Table d "a1a" s (sp.segs.map (·.a)) ++
  a1Table d "a1b" s (sp.segs.map (·.b)) ++ a1Table d "a1c" s (sp.segs.map (·.c)) ++
  p "@float a1f" ++ i ++ p "(float x){int i=0,j;float e=tca_max(x-" ++ numText d sp.kend ++
  p ",0.0),t;for(j=1;j<" ++ n ++ p ";j++)if(x>=a1k" ++ i ++
  p "[j])i=j;t=tca_max(tca_min(x," ++ numText d sp.kend ++ p ")-a1k" ++ i ++
  p "[i],0.0);return ((a1a" ++ i ++ p "[i]*t+a1b" ++ i ++ p "[i])*t+a1c" ++ i ++
  p "[i])+e*" ++ numText d sp.slope ++ p ";}\n@float a1r" ++ i ++
  p "(float y){int i=0,j;float b,c;if(y<=" ++ numText d h.c ++ p ")return " ++
  numText d h.k ++ p ";if(y>=" ++ numText d sp.yend ++ p ")return " ++ numText d sp.kend ++
  (if sp.slope > 0.0 then
    p "+(y-" ++ numText d sp.yend ++ p ")/" ++ numText d sp.slope else "") ++
  p ";for(j=1;j<" ++ n ++ p ";j++)if(y>=a1c" ++ i ++ p "[j])i=j;c=a1c" ++ i ++
  p "[i]-y;b=a1b" ++ i ++ p "[i];return a1k" ++ i ++
  p "[i]-2.0*c/(b+tca_sqrt(b*b-4.0*a1a" ++ i ++ p "[i]*c));}\n"

/-- `emit_a1_curve`. -/
def emitA1Curve (d : Dialect) (c : Nat) : String :=
  let (nits, a, b) := a1Curves.getD c (48, 0, some 1)
  let p := putText d
  let one (s : Nat) : String := emitA1Spline d s (a1Splines.getD s ⟨[], 0.0, 0.0, 0.0⟩)
  let opt (f : Nat → String) : String := match b with | some s => f s | none => ""
  one a ++ opt one ++
  p "@float a1tc" ++ toString nits ++ p "(float x){x=a1f" ++ toString a ++
  p "(tca_log2(tca_max(x,1.0e-20))*0.301029996);" ++
  opt (fun s => p "x=a1f" ++ toString s ++ p "(x);") ++
  p "return tca_exp2(x*3.32192809);}\n@float a1ti" ++ toString nits ++
  p "(float x){x=tca_log2(tca_max(x,1.0e-20))*0.301029996;" ++
  opt (fun s => p "x=a1r" ++ toString s ++ p "(x);") ++
  p "return tca_exp2(a1r" ++ toString a ++ p "(x)*3.32192809);}\n"

/-- `toc_is_aces_emit_op` for the fixed-function styles. -/
def isAcesEmitStyle (style : Nat) : Bool := style >= 34 && style <= 39

/-- `toc_emit_aces_prelude`, over the (style, first parameter) of the ops. -/
def acesPrelude (d : Dialect) (ops : List (Nat × Float32)) : String :=
  let ops := ops.filter (fun o => isAcesEmitStyle o.1)
  if ops.isEmpty then ""
  else
    let has (s : Nat) : Bool := ops.any (fun o => o.1 == s || o.1 == s + 1)
    let curve (c : Nat) : Bool :=
      ops.any (fun o => (o.1 == 34 || o.1 == 35) && a1CurveFor o.2 == c)
    (if d.isC then tcaC else if d.isGlsl then tcaGlsl else tcaMetal) ++
    putText d tcaCommon ++
    String.join ((List.range 5).map (fun c => if curve c then emitA1Curve d c else "")) ++
    (if has 36 then putText d a1Roll else "") ++
    (if has 38 then putText d acesccFn else "")

/-- `toc_emit_aces_op` for the fixed-function styles. -/
def acesOp (d : Dialect) (style : Nat) (p0 : Float32) : String :=
  let nits := toString (a1Curves.getD (a1CurveFor p0) (48, 0, none)).1
  let (fn, arg) : String × String :=
    if style == 34 then ("a1tc" ++ nits, "")
    else if style == 35 then ("a1ti" ++ nits, "")
    else if style == 38 then ("accenc", "")
    else if style == 39 then ("accdec", "")
    else (if style == 36 then "a1rw" else "a1ri", "," ++ numText d p0)
  if d.isC then
    "  " ++ String.intercalate " " (["r", "g", "b"].map (fun c =>
      c ++ "=" ++ fn ++ "(" ++ c ++ arg ++ ");")) ++ "\n"
  else
    (if d.isGlsl then "  v.rgb=vec3(" else "  v.rgb=float3(") ++
    String.intercalate "," (["r", "g", "b"].map (fun c =>
      fn ++ "(v." ++ c ++ arg ++ ")")) ++ ");\n"

/-! ## Log curves in GLSL and Metal (`toc_emit_shader_log`) -/

def shVec (d : Dialect) (v : List UInt32) : String :=
  (if d.isGlsl then "vec3(" else "float3(") ++ d.lit (v.getD 0 0) ++ "," ++
    d.lit (v.getD 1 0) ++ "," ++ d.lit (v.getD 2 0) ++ ")"

def shVec1 (d : Dialect) (v : UInt32) : String :=
  (if d.isGlsl then "vec3(" else "float3(") ++ d.lit v ++ ")"

/-- `log_curve`: the logarithm's argument stops at `FLT_MIN`. -/
def shLogCurve (d : Dialect) (ls lo ns no : List UInt32) (base : UInt32) (inv : Bool) :
    String :=
  if !inv then
    shVec d ls ++ " * log2(max(" ++ shVec d ns ++ " * v.rgb + " ++ shVec d no ++ ", " ++
      shVec1 d 0x00800000 ++ ")) / log2(" ++ d.lit base ++ ") + " ++ shVec d lo
  else
    "(pow(" ++ shVec1 d base ++ ", (v.rgb - " ++ shVec d lo ++ ") / " ++ shVec d ls ++
      ") - " ++ shVec d no ++ ") / " ++ shVec d ns

def shLog (d : Dialect) (ls lo ns no : List UInt32) (base : UInt32) (inv : Bool) : String :=
  "  v.rgb = " ++ shLogCurve d ls lo ns no base inv ++ ";\n"

def shLogCam (d : Dialect) (ls lo ns no brk sl off : List UInt32) (base : UInt32)
    (inv : Bool) : String :=
  let g (l : List UInt32) (i : Nat) : Float32 := Float32.ofBits (l.getD i 0)
  let bk := (List.range 3).map (fun c =>
    if inv then (g sl c * g brk c + g off c).toBits else brk.getD c 0)
  "  v.rgb = " ++ (if d.isGlsl then "mix(" else "select(") ++
  (if inv then "(v.rgb - " ++ shVec d off ++ ") / " ++ shVec d sl
   else shVec d sl ++ " * v.rgb + " ++ shVec d off) ++ ", " ++
  shLogCurve d ls lo ns no base inv ++
  (if d.isGlsl then ", greaterThan(v.rgb, " else ", v.rgb > ") ++ shVec d bk ++
  (if d.isGlsl then "))" else ")") ++ ";\n"

/-- `SHADER_COLOR`: the HSV, xyY, uvY and Luv conversions (styles 14-21), the same
text in GLSL and Metal. -/
def shaderColor (style : Nat) : String :=
  match style with
  | 14 => -- RGB_TO_HSV
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float mn=min(x,min(y,z)),mx=max(x,max(y,z)),d=mx-mn,h=0.0,s=0.0;\n" ++
    "  if(d!=0.0){if(mx!=0.0)s=d/mx;\n" ++
    "  if(x==mx)h=(y-z)/d;else if(y==mx)h=2.0+(z-x)/d;else h=4.0+(x-y)/d;\n" ++
    "  if(h<0.0)h+=6.0;h*=0.16666667;}\n" ++
    "  if(-mn>mx)s=d/-mn;\n" ++
    "  v.r=h;v.g=s;v.b=mn<0.0?mx+mn:mx; }\n"
  | 15 => -- HSV_TO_RGB
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float h=(x-floor(x))*6.0,s=clamp(y,0.0,1.999),mn=z*(1.0-s),mx=z;\n" ++
    "  if(s>1.0){mn=z*(1.0-s)/(2.0-s);mx=z-mn;}\n" ++
    "  if(z<0.0){mn=z/(2.0-s);mx=z-mn;}\n" ++
    "  v.r=clamp(abs(h-3.0)-1.0,0.0,1.0)*(mx-mn)+mn;\n" ++
    "  v.g=clamp(2.0-abs(h-2.0),0.0,1.0)*(mx-mn)+mn;\n" ++
    "  v.b=clamp(2.0-abs(h-4.0),0.0,1.0)*(mx-mn)+mn; }\n"
  | 16 => -- XYZ_TO_xyY
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float d=x+y+z;d=d==0.0?0.0:1.0/d;\n" ++
    "  v.r=x*d;v.g=y*d;v.b=y; }\n"
  | 17 => -- xyY_TO_XYZ
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float d=y==0.0?0.0:1.0/y;\n" ++
    "  v.r=z*x*d;v.g=z;v.b=z*(1.0-x-y)*d; }\n"
  | 18 => -- XYZ_TO_uvY
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float d=x+15.0*y+3.0*z;d=d==0.0?0.0:1.0/d;\n" ++
    "  v.r=4.0*x*d;v.g=9.0*y*d;v.b=y; }\n"
  | 19 => -- uvY_TO_XYZ
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float d=y==0.0?0.0:1.0/y;\n" ++
    "  v.r=2.25*z*x*d;v.g=z;v.b=0.75*z*(4.0-x-6.6666667*y)*d; }\n"
  | 20 => -- XYZ_TO_LUV
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float d=x+15.0*y+3.0*z;d=d==0.0?0.0:1.0/d;\n" ++
    "  float l=y<=0.008856452?9.032963*y:1.16*pow(y,0.33333333)-0.16;\n" ++
    "  v.r=l;v.g=13.0*l*(4.0*x*d-0.19783001);v.b=13.0*l*(9.0*y*d-0.46831999); }\n"
  | 21 => -- LUV_TO_XYZ
    "  { float x=v.r,y=v.g,z=v.b;\n" ++
    "  float d=x==0.0?0.0:0.076923077/x,p=y*d+0.19783001,q=z*d+0.46831999;\n" ++
    "  float t=(x+0.16)*0.86206897,l=x<=0.08?0.11070565*x:t*t*t;\n" ++
    "  d=q==0.0?0.0:0.25/q;\n" ++
    "  v.r=9.0*l*p*d;v.g=l;v.b=l*(12.0-3.0*p-20.0*q)*d; }\n"
  | _ => ""

end Tocio
