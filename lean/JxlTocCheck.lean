/-
  TinyEXR - JPEG XL TOC layout differential checker (C vs Lean).
  Reads records produced by test/v3/jxl_toc_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlToc

open Exr Exr.JxlBits Exr.JxlToc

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

def parsePairs (acc : List TocEntry) : List String → Option (List TocEntry)
  | [] => some acc.reverse
  | a :: b :: rest => do
      let x ← a.toNat?
      let y ← b.toNat?
      parsePairs ({ off := x, len := y } :: acc) rest
  | _ => none

def checkT (args : List String) : Bool :=
  match args with
  | countS :: hex :: okS :: bitsS :: rest =>
      match countS.toNat?, parseBytes hex, okS.toNat?, bitsS.toNat? with
      | some count, some b, some ok, some bits =>
          match readToc b count with
          | none => ok == 1
          | some (entries, p) =>
              if ok != 0 || p != bits || rest.length != 2 * count then false
              else
                match parsePairs [] rest with
                | none => false
                | some es => es == entries
      | _, _, _, _ => false
  | _ => false

def parseEntriesList (acc : List TocEntry) : List String → Option (List TocEntry)
  | [] => some acc.reverse
  | a :: b :: rest => do
      let x ← a.toNat?
      let y ← b.toNat?
      parseEntriesList ({ off := x, len := y } :: acc) rest
  | _ => none

def checkE (args : List String) : Bool :=
  match args with
  | countS :: sizeS :: idxS :: rest =>
      match countS.toNat?, sizeS.toNat?, idxS.toNat? with
      | some count, some size, some idx =>
          if rest.length != 2 * count + 3 then false
          else
            let raw := rest.take (2 * count)
            let tail := rest.drop (2 * count)
            match parseEntriesList [] raw, tail with
            | some entries, stS :: bposS :: blenS :: [] =>
                match stS.toNat?, bposS.toNat?, blenS.toNat? with
                | some st, some bpos, some blen =>
                    let r := enterSection entries size idx
                    match r with
                    | EnterResult.okUnchanged =>
                        st == 0 && bpos == 0 && blen == size
                    | EnterResult.okRange off len =>
                        st == 1 && bpos == off && blen == len
                    | EnterResult.corrupt =>
                        st == 2 && bpos == 0 && blen == size
                | _, _, _ => false
            | _, _ => false
      | _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "T" :: args => checkT args
  | "E" :: args => checkE args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_toc_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl toc vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl toc differential mismatch")
