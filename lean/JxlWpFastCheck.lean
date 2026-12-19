/-
  TinyEXR - JPEG XL modular weighted-predictor channel fast-path differential
  checker (C vs Lean).  Reads records produced by
  test/v3/jxl_wpfast_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlWpFast

open Exr Exr.JxlBits Exr.JxlStream Exr.JxlModular Exr.JxlWpFast
  Exr.JxlProps Exr.JxlMaTree Exr.JxlChannel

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

def decodeU32List (bs : List Nat) : Option (List Nat) :=
  let rec go : List Nat → Option (List Nat)
    | [] => some []
    | a :: b :: c :: d :: rest => do
        let tl ← go rest
        let u := a + 256 * b + 65536 * c + 16777216 * d
        pure (u :: tl)
    | _ => none
  go bs

def parseOneChannel (bs : Bytes) : Option Channel :=
  if bs.data.size < 16 then none else
  let w := decU32At bs 0
  let h := decU32At bs 4
  let stride := decU32At bs 8
  let len := decU32At bs 12
  if 16 + 4 * len > bs.data.size then none else
  let data : Array Int :=
    Array.mk (List.range len |>.map fun j => decI32At bs (16 + 4 * j))
  some { data := data, stride := stride, w := w, h := h }

def channelEq (a b : Channel) : Bool :=
  a.w == b.w && a.h == b.h && a.stride == b.stride && a.data == b.data

def dummyHeader : DecHeader :=
  { lz77Enabled := false, minSymbol := 0, minLength := 0,
    lzLenConf := zeroIntConfig, numDist := 0, numClusters := 0,
    clusters := [], usePrefix := false, logAlphabetSize := 15,
    configs := [], pfx := [], ans := [], nextPos := 0 }

def parseTreeCfg (bs : Bytes) : Option MaConfig :=
  if bs.data.size < 12 then none else
  let root := decU32At bs 0
  let nraw := decU32At bs 4
  let nleaves := decU32At bs 8
  if 12 + 12 * nraw + 16 * nleaves != bs.data.size then none else
  let raw : List MaNode :=
    (List.range nraw).map fun i =>
      let off := 12 + 12 * i
      { property := decI32At bs off,
        value := decI32At bs (off + 4),
        child := decU32At bs (off + 8) }
  let leaves : List MaLeaf :=
    (List.range nleaves).map fun i =>
      let off := 12 + 12 * nraw + 16 * i
      { offset := decI32At bs off,
        multiplier := decU32At bs (off + 4),
        cluster := decU32At bs (off + 8),
        predictor := decU32At bs (off + 12) }
  some
    { raw := raw, nraw := nraw, root := root, leaves := leaves,
      nleaves := nleaves, nflat := 0, dec := dummyHeader }

def checkR (args : List String) : Bool :=
  match args with
  | treeHex :: channelS :: streamS :: statusS :: loS :: hiS :: lutHex :: [] =>
      match parseBytes treeHex, channelS.toInt?, streamS.toInt?,
            statusS.toNat?, loS.toInt?, hiS.toInt?, parseBytes lutHex with
      | some tb, some channel, some stream, some status, some loExp,
        some hiExp, some lb =>
          match parseTreeCfg tb with
          | none => false
          | some cfg =>
              match wpFastRange cfg with
              | none => status == 0
              | some (lo, hi) =>
                  if status == 0 then false
                  else if lo != loExp || hi != hiExp then false
                  else
                    match decodeU32List (lb.data.toList.map (fun v => v.toNat)) with
                    | none => false
                    | some lutExp =>
                        (wpFill cfg lo hi channel stream).toList == lutExp
      | _, _, _, _, _, _, _ => false
  | _ => false

def parseMeta (bs : Bytes) :
    Option (Nat × WpHeader × Int × Int × Bool × Bool × Nat) :=
  if bs.data.size != 68 then none else
  let limit := decU32At bs 0
  let wp : WpHeader :=
    { p1 := decU32At bs 4, p2 := decU32At bs 8,
      p3a := decU32At bs 12, p3b := decU32At bs 16,
      p3c := decU32At bs 20, p3d := decU32At bs 24,
      p3e := decU32At bs 28,
      w0 := decU32At bs 32, w1 := decU32At bs 36,
      w2 := decU32At bs 40, w3 := decU32At bs 44 }
  let channel := decI32At bs 48
  let stream := decI32At bs 52
  let sat := decU32At bs 56 != 0
  let useLut := decU32At bs 60 != 0
  let initState := decU32At bs 64
  some (limit, wp, channel, stream, sat, useLut, initState)

def checkF (args : List String) : Bool :=
  match args with
  | streamHex :: metaHex :: inHex :: statusS :: f1 :: f2 :: f3 :: [] =>
      match parseBytes streamHex, parseBytes metaHex, parseBytes inHex,
            statusS.toNat? with
      | some sb, some mb, some ib, some status =>
          match parseMeta mb, parseOneChannel ib with
          | some (limit, wp, channel, stream, sat, useLut, initState),
            some chIn =>
              match maConfigRead sb limit with
              | none => false
              | some (cfg, nextPos) =>
                  let call :=
                    if useLut then
                      match wpFastRange cfg with
                      | none => none
                      | some (lo, hi) =>
                          let lut := wpFill cfg lo hi channel stream
                          wpChannel cfg wp (some lut) lo hi channel stream sat
                            sb nextPos initState chIn
                    else
                      wpChannel cfg wp none 0 0 channel stream sat sb nextPos
                        initState chIn
                  match call with
                  | none => status != 0
                  | some (chOut, stateOut, posOut) =>
                      if status != 0 then false
                      else
                        match f1.toNat?, f2.toNat?, parseBytes f3 with
                        | some expState, some expPos, some ob =>
                            match parseOneChannel ob with
                            | some expCh =>
                                stateOut == expState && posOut == expPos &&
                                channelEq chOut expCh
                            | none => false
                        | _, _, _ => false
          | _, _ => false
      | _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "R" :: args => checkR args
  | "F" :: args => checkF args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_wpfast_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl wpfast vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl wpfast differential mismatch")
