/-
  TinyEXR - JPEG XL modular gradient-only / RLE fast-path differential
  checker (C vs Lean).  Reads records produced by
  test/v3/jxl_rle_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlRle

open Exr Exr.JxlBits Exr.JxlStream Exr.JxlRle Exr.JxlProps Exr.JxlChannel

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

def checkI (args : List String) : Bool :=
  match args with
  | hex :: nDistS :: distS :: expS :: [] =>
      match parseBytes hex, nDistS.toNat?, distS.toNat?, expS.toNat? with
      | some b, some nDist, some dist, some exp =>
          match decInitParseFrom b 0 nDist with
          | none => false
          | some (hdr, _) =>
              (if decIsRle hdr dist then 1 else 0) == exp
      | _, _, _, _ => false
  | _ => false

def checkU (args : List String) : Bool :=
  match args with
  | prefS :: lzS :: distS :: expS :: [] =>
      match prefS.toNat?, lzS.toNat?, distS.toNat?, expS.toNat? with
      | some pref, some lz, some dist, some exp =>
          let hdr : DecHeader :=
            { lz77Enabled := lz != 0, minSymbol := 0, minLength := 0,
              lzLenConf := zeroIntConfig, numDist := 0, numClusters := 0,
              clusters := [], usePrefix := pref != 0, logAlphabetSize := 15,
              configs := [], pfx := [], ans := [], nextPos := 0 }
          (if decIsRle hdr dist then 1 else 0) == exp
      | _, _, _, _ => false
  | _ => false

def checkG (args : List String) : Bool :=
  match args with
  | hex :: nDistS :: clusterS :: multS :: lastS :: copyS :: decodedS ::
    inHex :: statusS :: f1 :: f2 :: f3 :: f4 :: f5 :: [] =>
      match parseBytes hex, nDistS.toNat?, clusterS.toNat?,
            multS.toNat?, lastS.toNat?, copyS.toNat?, decodedS.toNat?,
            parseBytes inHex, statusS.toNat? with
      | some b, some nDist, some cluster, some mult, some last0,
        some copy0, some decoded0, some ib, some status =>
          match decInitParseFrom b 0 nDist, parseOneChannel ib with
          | some (hdr, headerPos), some chIn =>
              let st0 : RleState :=
                { last := last0, copy := copy0, decoded := decoded0 }
              match decGradient hdr b headerPos cluster mult st0 chIn with
              | none => status != 0
              | some (st, chOut, posOut) =>
                  if status != 0 then false
                  else
                    match f1.toNat?, f2.toNat?, f3.toNat?, f4.toNat?,
                          parseBytes f5 with
                    | some oLast, some oCopy, some oDecoded, some oBits,
                      some obs =>
                        match parseOneChannel obs with
                        | some expCh =>
                            st.last == oLast && st.copy == oCopy &&
                            st.decoded == oDecoded && posOut == oBits &&
                            channelEq chOut expCh
                        | none => false
                    | _, _, _, _, _ => false
          | _, _ => false
      | _, _, _, _, _, _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "I" :: args => checkI args
  | "U" :: args => checkU args
  | "G" :: args => checkG args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_rle_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl rle vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl rle differential mismatch")
