/-
  TinyEXR - JPEG XL modular predictor state/value differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_predict_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlPredictor

open Exr Exr.JxlPredictor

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

def runPredict (state : PredState) (predictor : Nat) :
    List Int → List Int → Bool
  | [], [] => true
  | s :: ss, p :: ps =>
      let pred := predictSample state predictor 0
      pred == p && runPredict (predRecord state s) predictor ss ps
  | _, _ => false

def checkP (args : List String) : Bool :=
  match args with
  | wS :: hS :: predS :: samplesHex :: predsHex :: [] =>
      match wS.toNat?, hS.toNat?, predS.toNat?, parseBytes samplesHex,
            parseBytes predsHex with
      | some w, some h, some predictor, some sb, some pb =>
          match decodeI32List (sb.data.toList.map (fun v => v.toNat)),
                decodeI32List (pb.data.toList.map (fun v => v.toNat)) with
          | some samples, some preds =>
              samples.length == w * h && preds.length == w * h &&
              runPredict (predReset w) predictor samples preds
          | _, _ => false
      | _, _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "P" :: args => checkP args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_predict_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl predictor vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl predictor differential mismatch")
