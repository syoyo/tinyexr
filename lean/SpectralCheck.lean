/-
  TinyEXR - spectral-EXR layout differential checker (C vs Lean).
  Input: records from test/v3/spectral_vectors.c (see that file).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Spectral

open Exr Exr.Spectral

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def strBytes (s : String) : List Nat := bytesOf s

/-- Parse a decimal like "-1.000000" / "550.250000" into ℚ. -/
def parseQ (s : String) : Option ℚ :=
  let (neg, t) := if s.startsWith "-" then (true, s.drop 1 |>.toString) else (false, s)
  match t.splitOn "." with
  | [i] => i.toNat?.map fun n => (if neg then -1 else 1) * (n : ℚ)
  | [i, f] => do
    let a ← i.toNat?
    let b ← f.toNat?
    let q : ℚ := a + (b : ℚ) / 10 ^ f.length
    pure (if neg then -q else q)
  | _ => none

def checkE (f : List String) : Bool :=
  match f with
  | [_, k, w, fr, name] =>
    let kind : Kind := match k.toNat! with
      | 0 => .reflective | 1 => .stokes 0 | 2 => .stokes 1 | 3 => .stokes 2 | _ => .stokes 3
    emitName kind w.toNat! fr.toNat! == strBytes name
  | _ => false

def checkN (f : List String) : Bool :=
  match f with
  | [_, name, wl, st] =>
    match parseQ wl, acceptName (strBytes name) with
    | some c, none => c < 0
    | some c, some n =>
      let d := c - n.wavelength
      let tol : ℚ := 1 / 10000 + n.wavelength / 1000000
      0 ≤ c && -tol ≤ d && d ≤ tol && st.toInt! == n.stokes
    | none, _ => false
  | _ => false

def checkF (f : List String) : IO Bool := do
  match f with
  | [_, path, ty, nwl] =>
    let bytes ← IO.FS.readBinFile path
    match Parse.parseFile bytes with
    | none => IO.println s!"{path}: Lean parse failed"; return false
    | some pf =>
      match pf.parts with
      | h :: _ =>
        let names := channelNames h
        let wls := ((names.filter looksSpectral).filterMap parseName).map Name.wavelength
        let errs := conformance h ++
          (if (findAttr h "ROOT/units").isSome then ["non-layout ROOT/units attribute"] else []) ++
          (if (typeOf names).code == ty.toNat! then [] else [s!"type {(typeOf names).code} != C {ty}"]) ++
          (if wls.dedup.length == nwl.toNat! then [] else [s!"{wls.dedup.length} wavelengths != C {nwl}"])
        for e in errs do IO.println s!"{path}: {e}"
        return errs.isEmpty
      | [] => return false
  | _ => return false

def main (args : List String) : IO Unit := do
  let content ← IO.FS.readFile (args.getD 0 "build/lean-gen/spectral_vectors.txt")
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut nf := 0
  for line in ls do
    let f := fields line
    let ok ← match f.head? with
      | some "E" => pure (checkE f)
      | some "N" => pure (checkN f)
      | some "F" => nf := nf + 1; checkF f
      | _ => pure false
    if !ok then
      bad := bad + 1
      IO.println s!"mismatch: {line}"
  IO.println s!"{ls.length - nf} name vectors, {nf} files checked, {bad} mismatches"
  if bad != 0 then
    throw (IO.userError "spectral differential mismatch")
