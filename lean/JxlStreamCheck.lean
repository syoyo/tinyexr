/-
  TinyEXR - JPEG XL entropy decoder initialization-header differential
  checker (C vs Lean).  Reads records produced by
  test/v3/jxl_stream_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlFullStream

open Exr Exr.JxlStream Exr.JxlFullStream

def fields (s : String) : List String :=
  (s.splitOn " ").filter (· != "")

def hexDigit (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHexList : List Char → Option (List Nat)
  | [] => some []
  | c :: rest => do
      let x ← hexDigit c
      let tl ← parseHexList rest
      pure (x :: tl)

def parseBytes (s : String) : Option Bytes :=
  if s == "-" then some ByteArray.empty
  else do
    let ds ← parseHexList s.toList
    if ds.length % 2 != 0 then none else
    let rec pairs : List Nat → Option (List UInt8)
      | [] => some []
      | a :: b :: rest => do
          let tl ← pairs rest
          pure ((a * 16 + b).toUInt8 :: tl)
      | _ => none
    let bs ← pairs ds
    pure (ByteArray.mk (Array.mk bs))

def checkD (args : List String) : Bool :=
  match args with
  | ndS :: streamHex :: rcS :: canonHex :: [] =>
      match ndS.toNat?, parseBytes streamHex, rcS.toNat? with
      | some nd, some b, some rc =>
          match decInitParseFull b nd with
          | none => rc == 1
          | some h =>
              if rc != 0 then false
              else
                match parseBytes canonHex with
                | none => false
                | some cb =>
                    serializeDec h == cb.data.toList.map (fun v => v.toNat)
      | _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "D" :: args => checkD args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_stream_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl stream vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl stream differential mismatch")
