/-
  TinyEXR - check the Lean model of OpenColorIO's transforms against values from
  OpenColorIO itself.

  Reads `sandbox/tocio/tests/golden/builtin_golden.tsv` (see
  `scripts/gen_builtin_golden.py` there): expands each style with
  `Tocio.builtinExpand`, applies the ops with the Float32 kernels, and compares
  within 0.2%. The ACES 2.0 output transforms are only expanded, because the
  model holds their parameters and not their hue tables.

  Then does the same with `transform_golden.tsv`, the other transforms as
  OpenColorIO writes them in a config, parsed and lowered by the processor model.
  The ones named in `transform_unsupported.txt` must be rejected.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Builtins
import Tocio.BuiltinNames
import Tocio.CodegenRecipe
import Tocio.CodegenSemantics
import Tocio.Ops
import Tocio.ProcessorModel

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
  | .cdl sl of pw sat luma cl inv =>
    some (applyCdl (f sl) (f of) (f pw) (f32of sat) (f luma) cl inv px)
  | .fixed style _ ps =>
    let (r, g, b, a) := px
    let (r, g, b) := applyFixedFunc (ffStyleOfNat style) (f ps) (r, g, b)
    some (r, g, b, a)
  | .curve c =>
    let (r, g, b, a) := px
    let (r, g, b) := applyCurve c r g b
    some (r, g, b, a)
  | _ => none

def evalOps (ops : List COp) (px : Pixel) : Option Pixel :=
  ops.foldlM (fun p op => evalOp op p) px

def hexBits (s : String) : Float32 :=
  Float32.ofBits (s.foldl (fun n c => n * 16 + UInt32.ofNat (hexVal c)) 0)

/-- A golden pixel (RGB in, RGB out), within 0.2%, alpha unchanged. -/
def pixelOk (ops : List COp) (cell : String) : Bool :=
  let v := (cell.splitOn " ").map hexBits
  let g (i : Nat) : Float32 := v.getD i 0
  match evalOps ops (g 0, g 1, g 2, 0.5) with
  | none => false
  | some (r, gr, b, a) =>
    let mag := [g 3, g 4, g 5].foldl (fun m x => if x.abs > m then x.abs else m) 1e-3
    (a - 0.5).abs <= 1e-6 && ([(r, g 3), (gr, g 4), (b, g 5)].all
      (fun p => (p.1 - p.2).abs <= 2e-3 * mag))

def readRows (path : String) : IO (List String) := do
  return ((← IO.FS.readFile path).splitOn "\n").filter
    (fun l => l != "" && !l.startsWith "#")

def checkBuiltins (path : String) : IO Nat := do
  let rows ← readRows path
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
        pixels := pixels + 1
        unless pixelOk ops cell do
          IO.eprintln s!"{style} inverse={inv}: wrong at {cell}"
          bad := bad + 1
  if names != ocioBuiltinNames then
    IO.eprintln "the golden file does not list OpenColorIO's built-ins in order"
    bad := bad + 1
  IO.println s!"{rows.length} built-in transforms: {rows.length - tables} evaluated on {pixels} pixels, {tables} ACES 2.0 ones expanded only, {bad} mismatches"
  return bad

def checkTransforms (path unsupported : String) : IO Nat := do
  let rows ← readRows path
  let skip ← readRows unsupported
  let mut bad := if rows.isEmpty then 1 else 0
  let mut pixels := 0
  let mut skipped := 0
  let mut tables := 0
  for row in rows do
    let cols := row.splitOn "\t"
    let name := s!"{cols.getD 1 ""} {cols.getD 0 ""}"
    let yaml := (cols.getD 3 "").replace "\\n" "\n"
    let config := s!"ocio_profile_version: {cols.getD 2 ""}\ncolorspaces:\n" ++
      "  - !<ColorSpace>\n    name: ref\n  - !<ColorSpace>\n    name: enc\n" ++
      s!"    to_reference: {yaml}\n"
    let result : Except String (List COp) := match yamlParse config with
      | none => .error "YAML"
      | some root => pFromColorspaces [] root "enc" "ref"
    match result, skip.contains (cols.getD 1 "") with
    | .error "UNSUPPORTED", true => skipped := skipped + 1
    | .error e, _ =>
      IO.eprintln s!"{name}: {e}"
      bad := bad + 1
    | .ok _, true =>
      IO.eprintln s!"{name}: listed as unsupported, but accepted"
      bad := bad + 1
    | .ok ops, false =>
      if ops.any (fun op => match op with | .aces2 .. => true | _ => false) then
        tables := tables + 1
        continue
      for cell in cols.drop 4 do
        pixels := pixels + 1
        unless pixelOk ops cell do
          IO.eprintln s!"{name}: wrong at {cell}"
          bad := bad + 1
  IO.println s!"{rows.length - skipped - tables} transforms written by OpenColorIO evaluated on {pixels} pixels, {tables} ACES 2.0 ones expanded only, {skipped} known to be unsupported, {bad} mismatches"
  return bad

def main (args : List String) : IO Unit := do
  let dir := "sandbox/tocio/tests/golden/"
  let bad := (← checkBuiltins (args.getD 0 (dir ++ "builtin_golden.tsv"))) +
    (← checkTransforms (args.getD 1 (dir ++ "transform_golden.tsv"))
      (args.getD 2 (dir ++ "transform_unsupported.txt")))
  if bad != 0 then
    throw (IO.userError "transform mismatch")
