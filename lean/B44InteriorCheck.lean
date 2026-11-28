/-
  TinyEXR - B44/B44A perceptual table interior differential checker.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.B44Interior
import Exr.B44Kernel

open Exr.B44.Interior
open Exr.B44.Kernel

def b44Fields (s : String) : List String := (s.splitOn " ").filter (fun f => f != "")

def b44Hex (s : String) : Nat := s.foldl (fun acc c =>
  let v := if c >= '0' && c <= '9' then c.toNat - '0'.toNat
    else if c >= 'a' && c <= 'f' then c.toNat - 'a'.toNat + 10
    else if c >= 'A' && c <= 'F' then c.toNat - 'A'.toNat + 10
    else 0
  acc * 16 + v) 0

def b44CheckLine (line : String) : Bool :=
  let f := b44Fields line
  if f.length < 3 then true else
  let i := UInt16.ofNat (b44Hex (f.getD 0 ""))
  let expectedExp := UInt16.ofNat (b44Hex (f.getD 1 ""))
  let expectedLog := UInt16.ofNat (b44Hex (f.getD 2 ""))
  expEntry i == expectedExp && logEntry i == expectedLog &&
  expEntryKernel i == expectedExp && logEntryKernel i == expectedLog

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "/tmp/opencode/b44_interior_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (fun l => l != "")
  let mut bad := 0
  for (idx, line) in List.zip (List.range ls.length) ls do
    if !b44CheckLine line then
      bad := bad + 1
      IO.println s!"mismatch at line {idx + 1}: {line}"
  IO.println s!"{ls.length} B44 interior table entries checked, {bad} mismatches"
  if bad != 0 then
    throw (IO.userError "B44 interior table differential mismatch")
