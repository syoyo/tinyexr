/-
  TinyEXR - mipmap level-dimension differential checker (C vs Lean).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Mip

def fields (s : String) : List String := (s.splitOn " ").filter (fun f => f != "")

def toNat? (s : String) : Option Nat := s.toNat?

def checkLine (line : String) : Bool :=
  let f := fields line
  match f with
  | "dims" :: ws :: hs :: ups :: _n :: rest =>
      match toNat? ws, toNat? hs with
      | some w, some h =>
          let up := ups == "1"
          let want := rest.filterMap toNat?
          let got := (Exr.mipDims w h up).flatMap (fun (a, b) => [a, b])
          got == want
      | _, _ => false
  | _ => true

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/mip_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (fun l => l != "")
  let mut bad := 0
  for (idx, line) in List.zip (List.range ls.length) ls do
    if !checkLine line then
      bad := bad + 1
      IO.println s!"mismatch at line {idx + 1}: {line}"
  IO.println s!"{ls.length} mipmap vectors checked, {bad} mismatches"
  if bad != 0 then
    throw (IO.userError "mipmap differential mismatch")
