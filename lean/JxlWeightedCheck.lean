/-
  TinyEXR - JPEG XL modular weighted predictor differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_weight_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlWeighted

open Exr Exr.JxlWeighted Exr.JxlModular Exr.JxlPredictor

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

def byteAt (bs : Bytes) (i : Nat) : Nat :=
  (bs.data.getD i 0).toNat

def decU32At (bs : Bytes) (off : Nat) : Nat :=
  byteAt bs off + 256 * byteAt bs (off + 1) +
  65536 * byteAt bs (off + 2) + 16777216 * byteAt bs (off + 3)

def decI32At (bs : Bytes) (off : Nat) : Int :=
  let u := decU32At bs off
  if u ≥ 2147483648 then (u : Int) - 4294967296 else (u : Int)

def decI64At (bs : Bytes) (off : Nat) : Int :=
  let rec go (i acc : Nat) : Nat :=
    if i >= 8 then acc
    else go (i + 1) (acc + byteAt bs (off + i) * 2 ^ (8 * i))
  let u := go 0 0
  if u ≥ 9223372036854775808 then
    (u : Int) - 18446744073709551616
  else (u : Int)

def parseWpAt (bs : Bytes) (off : Nat) : WpHeader :=
  { p1 := decU32At bs off,
    p2 := decU32At bs (off + 4),
    p3a := decU32At bs (off + 8),
    p3b := decU32At bs (off + 12),
    p3c := decU32At bs (off + 16),
    p3d := decU32At bs (off + 20),
    p3e := decU32At bs (off + 24),
    w0 := decU32At bs (off + 28),
    w1 := decU32At bs (off + 32),
    w2 := decU32At bs (off + 36),
    w3 := decU32At bs (off + 40) }

def parseState (bs : Bytes) : Option SCPred :=
  let width := decU32At bs 0
  let cap := decU32At bs 12
  let expected := 128 + 20 * cap
  if bs.data.size != expected then none else
  let arr4 (off : Nat) : Array Nat :=
    Array.mk (List.range 4 |>.map fun i => decU32At bs (off + 4 * i))
  let trueRow : Array Int :=
    Array.mk (List.range cap |>.map fun i => decI32At bs (128 + 4 * i))
  let subRow : Array Nat :=
    Array.mk (List.range (cap * 4) |>.map fun i =>
      decU32At bs (128 + 4 * cap + 4 * i))
  some
    { width := width,
      x := decU32At bs 4,
      y := decU32At bs 8,
      rowCap := cap,
      wp := parseWpAt bs 16,
      defaultWp := decU32At bs 60 != 0,
      trueErrW := decI32At bs 64,
      trueErrNw := decI32At bs 68,
      trueErrN := decI32At bs 72,
      trueErrNe := decI32At bs 76,
      subpredErrNwWw := arr4 80,
      subpredErrNW := arr4 96,
      subpredErrNe := arr4 112,
      trueErrRow := trueRow,
      subpredErrRow := subRow }

def parseResult (bs : Bytes) : Option SCResult :=
  if bs.data.size != 48 then none else
  let subs : Array Int :=
    Array.mk (List.range 4 |>.map fun i => decI64At bs (16 + 8 * i))
  some
    { prediction := decI64At bs 0,
      maxError := decI32At bs 8,
      subpred := subs }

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

def parseInt (s : String) : Option Int := s.toInt?

def checkLine (line : String) : Bool :=
  match fields line with
  | "W" :: errS :: wnS :: outS :: [] =>
      match errS.toNat?, wnS.toNat?, outS.toNat? with
      | some err, some wn, some out => scWeightOne err wn == out
      | _, _, _ => false
  | "Q" :: stateHex :: nS :: nwS :: neS :: wS :: nnS :: resHex :: [] =>
      match parseBytes stateHex, parseInt nS, parseInt nwS, parseInt neS,
            parseInt wS, parseInt nnS, parseBytes resHex with
      | some sb, some n, some nw, some ne, some w, some nn, some rb =>
          match parseState sb, parseResult rb with
          | some sc, some res =>
              scPredict sc n nw ne w nn == res
          | _, _ => false
      | _, _, _, _, _, _, _ => false
  | "S" :: stateHex :: sampleS :: resHex :: outHex :: [] =>
      match parseBytes stateHex, parseInt sampleS, parseBytes resHex,
            parseBytes outHex with
      | some sb, some sample, some rb, some ob =>
          match parseState sb, parseResult rb, parseState ob with
          | some sc, some res, some expected =>
              scRecord sc res sample == expected
          | _, _, _ => false
      | _, _, _, _ => false
  | "R" :: widthS :: heightS :: p1S :: p2S :: p3aS :: p3bS :: p3cS ::
    p3dS :: p3eS :: w0S :: w1S :: w2S :: w3S :: predS :: samplesHex ::
    predsHex :: [] =>
      match widthS.toNat?, heightS.toNat?, p1S.toNat?, p2S.toNat?,
            p3aS.toNat?, p3bS.toNat?, p3cS.toNat?, p3dS.toNat?,
            p3eS.toNat?, w0S.toNat?, w1S.toNat?, w2S.toNat?, w3S.toNat?,
            predS.toNat?, parseBytes samplesHex, parseBytes predsHex with
      | some width, some height, some p1, some p2, some p3a, some p3b,
        some p3c, some p3d, some p3e, some w0, some w1, some w2, some w3,
        some pred, some sb, some pb =>
          match decodeI32List (sb.data.toList.map (fun v => v.toNat)),
                decodeI32List (pb.data.toList.map (fun v => v.toNat)) with
          | some samples, some preds =>
              let wp : WpHeader :=
                { p1 := p1, p2 := p2, p3a := p3a, p3b := p3b, p3c := p3c,
                  p3d := p3d, p3e := p3e, w0 := w0, w1 := w1, w2 := w2,
                  w3 := w3 }
              let rec run (ws : WeightedState) : List Int → List Int → Bool
                | [], [] => true
                | s :: ss, p :: ps =>
                    weightedPredict ws pred == p &&
                    run (weightedRecord ws s) ss ps
                | _, _ => false
              samples.length == width * height &&
                preds.length == width * height &&
                run (weightedReset width wp) samples preds
          | _, _ => false
      | _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_weight_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl weighted predictor vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl weighted predictor differential mismatch")
