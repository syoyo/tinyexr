/-
  TinyEXR - JPEG XL modular property cache / extra-channel differential
  checker (C vs Lean).  Reads records produced by
  test/v3/jxl_props_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlProps

open Exr Exr.JxlProps Exr.JxlWeighted Exr.JxlModular Exr.JxlPredictor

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

def parsePropsAt (bs : Bytes) (off : Nat) : Props :=
  let cache : Array Int :=
    Array.mk (List.range 16 |>.map fun i => decI32At bs (off + 4 * i))
  let subs : Array Int :=
    Array.mk (List.range 4 |>.map fun i => decI64At bs (off + 88 + 8 * i))
  { cache := cache,
    hasSc := decU32At bs (off + 64) != 0,
    sc := { prediction := decI64At bs (off + 72),
            maxError := decI32At bs (off + 80),
            subpred := subs } }

def parsePropsList (bs : Bytes) (npx : Nat) : List Props :=
  List.range npx |>.map fun i => parsePropsAt bs (i * 120)

def runPlain (ps : PredState) (channel stream : Int) :
    List Int → List Props → Bool
  | [], [] => true
  | s :: ss, exp :: exps =>
      propsCompute ps none channel stream == exp &&
      runPlain (predRecord ps s) channel stream ss exps
  | _, _ => false

def runWeightedProps (ws : WeightedState) (channel stream : Int) :
    List Int → List Props → Bool
  | [], [] => true
  | s :: ss, exp :: exps =>
      propsCompute ws.ps (some ws.sc) channel stream == exp &&
      runWeightedProps (weightedRecord ws s) channel stream ss exps
  | _, _ => false

def parseChannel (bs : Bytes) (off : Nat) :
    Option (Channel × Nat) :=
  if off + 16 > bs.data.size then none else
  let w := decU32At bs off
  let h := decU32At bs (off + 4)
  let stride := decU32At bs (off + 8)
  let len := decU32At bs (off + 12)
  let dataOff := off + 16
  if dataOff + 4 * len > bs.data.size then none else
  let data : Array Int :=
    Array.mk (List.range len |>.map fun i => decI32At bs (dataOff + 4 * i))
  some ({ data := data, stride := stride, w := w, h := h },
        dataOff + 4 * len)

def parseChannels (bs : Bytes) (n : Nat) :
    Option (Array (Option Channel)) :=
  let rec go (i off : Nat) (acc : Array (Option Channel)) :
      Option (Array (Option Channel)) :=
    if i >= n then
      if off == bs.data.size then some acc else none
    else
      match parseChannel bs off with
      | none => none
      | some (ch, next) => go (i + 1) next (acc.push (some ch))
  go 0 36 #[]

def parsePropContext (bs : Bytes) : Option PropContext :=
  if bs.data.size < 36 then none else
  let x := decU32At bs 0
  let y := decU32At bs 4
  let nprev := decU32At bs 8
  let nchans := decU32At bs 32
  if nprev > 5 then none else
  let prev : Array Nat :=
    Array.mk (List.range nprev |>.map fun i => decU32At bs (12 + 4 * i))
  match parseChannels bs nchans with
  | none => none
  | some chans => some { x := x, y := y, prev := prev, chans := chans }

def checkLine (line : String) : Bool :=
  match fields line with
  | "P" :: weightedS :: widthS :: heightS :: p1S :: p2S :: p3aS ::
    p3bS :: p3cS :: p3dS :: p3eS :: w0S :: w1S :: w2S :: w3S ::
    channelS :: streamS :: samplesHex :: propsHex :: [] =>
      match weightedS.toNat?, widthS.toNat?, heightS.toNat?,
            p1S.toNat?, p2S.toNat?, p3aS.toNat?, p3bS.toNat?,
            p3cS.toNat?, p3dS.toNat?, p3eS.toNat?, w0S.toNat?,
            w1S.toNat?, w2S.toNat?, w3S.toNat?, channelS.toInt?,
            streamS.toInt?, parseBytes samplesHex, parseBytes propsHex with
      | some weighted, some width, some height, some p1, some p2, some p3a,
        some p3b, some p3c, some p3d, some p3e, some w0, some w1, some w2,
        some w3, some channel, some stream, some sb, some pb =>
          match decodeI32List (sb.data.toList.map (fun v => v.toNat)) with
          | some samples =>
              let npx := width * height
              let exps := parsePropsList pb npx
              samples.length == npx &&
              if weighted == 0 then
                runPlain (predReset width) channel stream samples exps
              else
                let wp : WpHeader :=
                  { p1 := p1, p2 := p2, p3a := p3a, p3b := p3b,
                    p3c := p3c, p3d := p3d, p3e := p3e,
                    w0 := w0, w1 := w1, w2 := w2, w3 := w3 }
                runWeightedProps (weightedReset width wp) channel stream
                  samples exps
          | none => false
      | _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _ => false
  | "E" :: propExtraS :: ctxHex :: expectedS :: [] =>
      match propExtraS.toNat?, parseBytes ctxHex, expectedS.toInt? with
      | some propExtra, some cb, some expected =>
          match parsePropContext cb with
          | some ctx => propsGetExtra ctx propExtra == expected
          | none => false
      | _, _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_props_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl props vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl props differential mismatch")
