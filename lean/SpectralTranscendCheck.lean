/-
  TinyEXR - spectral transcendental polynomial differential checker.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.SpectralTranscend

open Exr.SpectralTranscend

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def hexDigit (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHex (s : String) : Option UInt64 := do
  let v ← s.toList.foldlM (fun acc c => do
    let d ← hexDigit c
    pure (acc * 16 + d)) 0
  pure (v % 18446744073709551616).toUInt64

def checkLine (line : String) : Bool :=
  match fields line with
  | [xs, ss, cs, es, rs, sns, css] =>
      match parseHex xs, parseHex ss, parseHex cs, parseHex es,
            parseHex rs, parseHex sns, parseHex css with
      | some xb, some sb, some cb, some eb, some rb, some snb, some csb =>
          let x := Float.ofBits xb
          let s := sinSmallF x
          let c := cosSmallF x
          let e := expPolyF x
          let r := codyWaiteArgF x
          let (sn, cs) := sincos64F x
          s.toBits == sb && c.toBits == cb && e.toBits == eb &&
            r.toBits == rb && sn.toBits == snb && cs.toBits == csb
      | _, _, _, _, _, _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/spectral_transcend_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  for line in ls do
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"mismatch: {line}"
  IO.println s!"{ls.length} spectral transcendental vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "spectral transcendental mismatch")
