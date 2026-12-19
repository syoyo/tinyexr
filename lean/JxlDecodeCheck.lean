/-
  TinyEXR - JPEG XL entropy decoder runtime (symbols/LZ77) differential
  checker (C vs Lean).  Reads records produced by test/v3/jxl_decode_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDecode

open Exr Exr.JxlBits Exr.JxlDecode Exr.JxlStream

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

def parseNats (xs : List String) : Option (List Nat) :=
  xs.mapM (fun s => s.toNat?)

def readLoop (b : Bytes) (mode mult : Nat) :
    Nat → DecRuntime → Nat → List Nat → Option (List Nat × Nat × DecRuntime)
  | 0, rt, pos, acc => some (acc.reverse, pos, rt)
  | k + 1, rt, pos, acc =>
      let r :=
        if mode == 0 then decReadRT rt b pos 0 0
        else decReadClusteredRT rt b pos 0 mult
      match r with
      | none => none
      | some (rt1, p1, v) => readLoop b mode mult k rt1 p1 (v :: acc)

def checkD (args : List String) : Bool :=
  match args with
  | hex :: rest =>
      match parseBytes hex, parseNats rest with
      | some b, some (nd :: mode :: mult :: nreads :: ok :: bits :: vals) =>
          let model :=
            match decInitParseFrom b 0 nd with
            | none => none
            | some (hdr, p0) =>
                match decBeginRT hdr b p0 with
                | none => none
                | some (rt0, p1) =>
                    match readLoop b mode mult nreads rt0 p1 [] with
                    | none => none
                    | some (vs, p2, rtF) =>
                        if decFinalizeRT rtF then some (vs, p2) else none
          if ok == 1 then model.isNone
          else
            match model with
            | none => false
            | some (vs, p) => p == bits && vs == vals && vals.length == nreads
      | _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "D" :: args => checkD args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_decode_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl decode runtime vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl decode runtime differential mismatch")
