/-
  TinyEXR - spectral Fourier validation/resource-guard differential checker.
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.SpectralFourier

open Exr.SpectralFourier

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def parseInt (s : String) : Option Int := s.toInt?
def parseNat (s : String) : Option Nat := s.toNat?

def parseWl : List String → Option (List Int)
  | [] => some []
  | x :: rest => do
      let v ← parseInt x
      let tl ← parseWl rest
      pure (v :: tl)

def checkLine (line : String) : Bool :=
  match fields line with
  | "F" :: dc :: ac :: last :: sub :: type :: n :: rest =>
      match parseNat ac, parseNat last, parseNat sub, parseNat type,
            parseNat n with
      | some a, some l, some s, some t, some nn =>
          if rest.length < nn + 1 then false
          else
            match parseWl (rest.take nn) with
            | some wl =>
                let want := rest.drop nn |>.headD ""
                let dcCode := if dc == "half" then 1 else if dc == "float" then 2 else 0
                validate dcCode a l s t wl == want
            | none => false
      | _, _, _, _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/spectral_fourier_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  for line in ls do
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"mismatch: {line}"
  IO.println s!"{ls.length} spectral Fourier guard vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "spectral Fourier guard mismatch")
