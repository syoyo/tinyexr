/-
  TinyEXR - check the Lean model of OpenColorIO's built-in transforms against
  values from OpenColorIO itself.

  Reads `sandbox/tocio/tests/golden/builtin_golden.tsv` (see
  `scripts/gen_builtin_golden.py` there): expands each style with
  `Tocio.builtinExpand`, applies the ops with the Float32 kernels, and compares
  within 0.2%. The ACES 2.0 output transforms are only expanded, because the
  model holds their parameters and not their hue tables.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Builtins
import Tocio.BuiltinNames
import Tocio.CodegenRecipe
import Tocio.CodegenSemantics
import Tocio.Ops

open Tocio

/-- One op on a pixel; `none` for an op the model does not evaluate. -/
def evalOp (op : COp) (px : Pixel) : Option Pixel :=
  let f (l : List FB) : List Float32 := l.map f32of
  match op with
  | .matrix m off => some (applyMatrix (f m) (f off) px)
  | .range s o lo hi cl ch => some (applyRange (f s) (f o) (f lo) (f hi) cl ch px)
  | .exponent e neg => some (applyExponent (f e) neg 4 px)
  | .expLinear s o g b sl inv mir =>
    some (applyExpLinear (f s) (f o) (f g) (f b) (f sl) inv mir 4 px)
  | .log ls lo ns no base inv => some (applyLog (f32of base) (f ls) (f lo) (f ns) (f no) inv 4 px)
  | .logCamera ls lo ns no brk sl off base inv =>
    some (applyLogCam (f32of base) (f ls) (f lo) (f ns) (f no) (f brk) (f sl) (f off) inv 4 px)
  | .fixed style _ ps =>
    let (r, g, b, a) := px
    let (r, g, b) := applyFixedFunc (ffStyleOfNat style) (f ps) (r, g, b)
    some (r, g, b, a)
  | _ => none

def evalOps (ops : List COp) (px : Pixel) : Option Pixel :=
  ops.foldlM (fun p op => evalOp op p) px

def hexBits (s : String) : Float32 :=
  Float32.ofBits (s.foldl (fun n c => n * 16 + UInt32.ofNat (hexVal c)) 0)

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "sandbox/tocio/tests/golden/builtin_golden.tsv"
  let rows := ((← IO.FS.readFile path).splitOn "\n").filter
    (fun l => l != "" && !l.startsWith "#")
  let mut bad := 0
  let mut pixels := 0
  let mut tables := 0
  let mut names : List String := []
  for row in rows do
    let cols := row.splitOn "\t"
    let inv := cols.getD 0 "" == "inv"
    let style := cols.getD 1 ""
    unless inv do names := names ++ [style]
    match builtinExpand style inv with
    | .error e =>
      IO.eprintln s!"{style} inverse={inv}: {e}"
      bad := bad + 1
    | .ok ops =>
      if ops.any (fun op => match op with | .aces2 .. => true | _ => false) then
        tables := tables + 1
        continue
      for cell in cols.drop 2 do
        let v := (cell.splitOn " ").map hexBits
        let g (i : Nat) : Float32 := v.getD i 0
        pixels := pixels + 1
        let ok : Bool := match evalOps ops (g 0, g 1, g 2, 0.5) with
          | none => false
          | some (r, gr, b, a) =>
            let mag := [g 3, g 4, g 5].foldl (fun m x => if x.abs > m then x.abs else m) 1e-3
            (a - 0.5).abs <= 1e-6 && ([(r, g 3), (gr, g 4), (b, g 5)].all
              (fun p => (p.1 - p.2).abs <= 2e-3 * mag))
        unless ok do
          IO.eprintln s!"{style} inverse={inv}: wrong at {g 0} {g 1} {g 2}"
          bad := bad + 1
  if names != ocioBuiltinNames then
    IO.eprintln "the golden file does not list OpenColorIO's built-ins in order"
    bad := bad + 1
  IO.println s!"{rows.length} built-in transforms: {rows.length - tables} evaluated on {pixels} pixels, {tables} ACES 2.0 ones expanded only, {bad} mismatches"
  if bad != 0 then
    throw (IO.userError "built-in transform mismatch")
