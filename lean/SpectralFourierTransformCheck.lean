/-
  TinyEXR - spectral Fourier numerical transform differential checker.
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.SpectralFourierTransform

open Exr.SpectralFourierTransform

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def hexVal (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def hexNatGo : List Char → Nat → Nat → Option Nat
  | [], _, acc => some acc
  | c :: rest, fuel, acc => do
      if fuel == 0 then none else
      let d ← hexVal c
      hexNatGo rest (fuel - 1) (acc * 16 + d)

def bits32 (s : String) : Option (List Float) := do
  if s.length % 8 != 0 then none else
  let cs := s.toList
  let chunks := (List.range (cs.length / 8)).map fun i => (cs.drop (8 * i)).take 8
  let vals ← chunks.mapM fun ch => do
    let n ← hexNatGo ch 8 0
    pure (Float32.ofBits n.toUInt32).toFloat
  pure vals

def maxAbsDiff (a b : List Float) (acc : Float) : Float :=
  match a, b with
  | x :: xs, y :: ys =>
      let d := absF (x - y)
      maxAbsDiff xs ys (if d > acc then d else acc)
  | _, _ => acc

def checkLine (line : String) : Option Float :=
  match fields line with
  | ["T", ws, hs, ns, sts, bits, lasts, subs, dch, wlHex, srcHex, decHex] =>
      match ws.toNat?, hs.toNat?, ns.toNat?, sts.toNat?, bits.toNat?,
            lasts.toNat?, subs.toNat?, dch.toNat?, bits32 wlHex, bits32 srcHex,
            bits32 decHex with
      | some w, some h, some n, some nst, some ac, some last, some sub,
        some dchv, some wl, some src, some dec =>
          let np := n * w * h
          let cube := (List.range nst).map fun s => (src.drop (s * np)).take np
          match encodeDecodeCube w h n nst ac last sub (dchv == 1) wl cube with
          | none => none
          | some got =>
              let flat := got.flatten
              if flat.length != dec.length then none
              else some (maxAbsDiff flat dec 0)
      | _, _, _, _, _, _, _, _, _, _, _ => none
  | _ => none

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/spectral_fourier_transform_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut worst : Float := 0
  for line in ls do
    match checkLine line with
    | none =>
        bad := bad + 1
        IO.println "malformed/mismatched-vector"
    | some err =>
        if err > worst then worst := err
        if !(err ≤ 1e-3) then
          bad := bad + 1
          IO.println s!"tolerance mismatch err={err}"
  IO.println s!"{ls.length} spectral Fourier transform vectors checked, {bad} mismatches, max abs error {worst * 1000000.0} x1e-6"
  if bad != 0 then throw (IO.userError "spectral Fourier transform mismatch")
