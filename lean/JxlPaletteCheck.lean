/-
  TinyEXR - JPEG XL modular palette inverse differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_palette_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlPalette

open Exr Exr.JxlPalette Exr.JxlModular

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

def decodeI32List (bs : List Nat) : Option (List Int) :=
  let rec go : List Nat → Option (List Int)
    | [] => some []
    | a :: b :: c :: d :: rest => do
        let tl ← go rest
        let u := a + 256 * b + 65536 * c + 16777216 * d
        let v : Int := if u ≥ 2147483648 then (u : Int) - 4294967296 else (u : Int)
        pure (v :: tl)
    | _ => none
  go bs

def checkA (args : List String) : Bool :=
  match args with
  | depthS :: coloursS :: deltasS :: predS :: widthS :: heightS :: strideS ::
    tableWidthS :: tableHex :: indexHex :: outHex :: [] =>
      match depthS.toNat?, coloursS.toNat?, deltasS.toNat?, predS.toNat?,
            widthS.toNat?, heightS.toNat?, strideS.toNat?,
            tableWidthS.toNat?, parseBytes tableHex, parseBytes indexHex,
            parseBytes outHex with
      | some depth, some colours, some deltas, some pred, some width,
        some height, some stride, some tableWidth, some tb, some ib, some ob =>
          match decodeI32List (tb.data.toList.map (fun v => v.toNat)),
                decodeI32List (ib.data.toList.map (fun v => v.toNat)),
                decodeI32List (ob.data.toList.map (fun v => v.toNat)) with
          | some table, some indices, some expected =>
              match paletteInverse colours deltas pred depth tableWidth width
                  height stride table indices with
              | none => false
              | some out => out == expected
          | _, _, _ => false
      | _, _, _, _, _, _, _, _, _, _, _ => false
  | _ => false


def checkS (args : List String) : Bool :=
  match args with
  | depthS :: coloursS :: deltasS :: predS :: widthS :: heightS :: strideS ::
    tableWidthS :: p1S :: p2S :: p3aS :: p3bS :: p3cS :: p3dS :: p3eS ::
    w0S :: w1S :: w2S :: w3S :: tableHex :: indexHex :: outHex :: [] =>
      match depthS.toNat?, coloursS.toNat?, deltasS.toNat?, predS.toNat?,
            widthS.toNat?, heightS.toNat?, strideS.toNat?,
            tableWidthS.toNat?, p1S.toNat?, p2S.toNat?, p3aS.toNat?,
            p3bS.toNat?, p3cS.toNat?, p3dS.toNat?, p3eS.toNat?,
            w0S.toNat?, w1S.toNat?, w2S.toNat?, w3S.toNat?,
            parseBytes tableHex, parseBytes indexHex, parseBytes outHex with
      | some depth, some colours, some deltas, some pred, some width,
        some height, some stride, some tableWidth, some p1, some p2,
        some p3a, some p3b, some p3c, some p3d, some p3e, some w0,
        some w1, some w2, some w3, some tb, some ib, some ob =>
          match decodeI32List (tb.data.toList.map (fun v => v.toNat)),
                decodeI32List (ib.data.toList.map (fun v => v.toNat)),
                decodeI32List (ob.data.toList.map (fun v => v.toNat)) with
          | some table, some indices, some expected =>
              let wp : WpHeader :=
                { p1 := p1, p2 := p2, p3a := p3a, p3b := p3b, p3c := p3c,
                  p3d := p3d, p3e := p3e, w0 := w0, w1 := w1, w2 := w2,
                  w3 := w3 }
              match paletteInverseWithWp wp colours deltas pred depth
                  tableWidth width height stride table indices with
              | none => false
              | some out => out == expected
          | _, _, _ => false
      | _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _ =>
          false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "A" :: args => checkA args
  | "S" :: args => checkS args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_palette_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} jxl palette vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl palette differential mismatch")
