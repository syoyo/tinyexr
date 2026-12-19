/-
  TinyEXR - PIZ 14-bit fast Huffman table differential checker.
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.PizFastTable

open Exr.Piz.Fast

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def hexDigit (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHexNat (s : String) : Option Nat :=
  s.toList.foldlM (fun acc c => do
    let d ← hexDigit c
    pure (acc * 16 + d)) 0

def parseU32Hex (s : String) : Option Nat := do
  let v ← parseHexNat s
  pure (v % 4294967296)

def parseRun (tok : String) : Option (Nat × Nat) := do
  match tok.splitOn ":" with
  | [cnt, val] => do
      let c ← cnt.toNat?
      let v ← parseU32Hex val
      pure (c, v)
  | _ => none

def parseRuns (n : Nat) (toks : List String) : Option (List (Nat × Nat)) := do
  if toks.length != n then none else
  toks.mapM parseRun

def expandRuns (runs : List (Nat × Nat)) : List Nat :=
  runs.flatMap fun r => List.replicate r.1 r.2

def checkLine (line : String) : Bool :=
  match fields line with
  | "P" :: ns :: rest =>
      match ns.toNat? with
      | none => false
      | some n =>
          if rest.length < n + 1 then false else
          match (rest.take n).mapM String.toNat? with
          | none => false
          | some lens =>
              match (rest.drop n).head? with
              | none => false
              | some runCnt =>
                  match runCnt.toNat? with
                  | none => false
                  | some rn =>
                      match parseRuns rn ((rest.drop n).drop 1) with
                      | none => false
                      | some runs =>
                          let ctab := expandRuns runs
                          if ctab.length != 16384 then false else
                          let mtab := (List.range 16384).map (fastTableWord lens)
                          mtab == ctab
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/piz_fast_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"fast-table mismatch line {idx}"
  IO.println s!"{ls.length} PIZ fast-table vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "PIZ fast table mismatch")
