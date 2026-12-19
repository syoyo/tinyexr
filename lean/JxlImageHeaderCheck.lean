/-
  TinyEXR - JPEG XL codestream image/frame header differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_image_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlImageHeader

open Exr Exr.JxlBits Exr.JxlImageHeader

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

def checkI (args : List String) : Bool :=
  match args with
  | hex :: stS :: wS :: hS :: tS :: bitsS :: [] =>
      match parseBytes hex, stS.toNat?, wS.toNat?, hS.toNat?, tS.toNat?,
            bitsS.toNat? with
      | some b, some st, some w, some h, some ty, some bits =>
          match readImageHeader b 0 with
          | (ImageResult.ok r, p) =>
              st == 0 && r.width == w && r.height == h && r.sampleType == ty &&
              p == bits
          | (ImageResult.unsupported, _) => st == 1
          | (ImageResult.corrupt, _) => st == 2
      | _, _, _, _, _, _ => false
  | _ => false

def checkF (args : List String) : Bool :=
  match args with
  | hex :: stS :: shS :: bitsS :: [] =>
      match parseBytes hex, stS.toNat?, shS.toNat?, bitsS.toNat? with
      | some b, some st, some sh, some bits =>
          match readFrameHeader b 0 with
          | (FrameResult.ok r, p) =>
              st == 0 && r.groupShift == sh && p == bits
          | (FrameResult.unsupported, _) => st == 1
          | (FrameResult.corrupt, _) => st == 2
      | _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "I" :: args => checkI args
  | "F" :: args => checkF args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_image_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl image/frame vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl image/frame differential mismatch")
