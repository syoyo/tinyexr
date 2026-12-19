/-
  TinyEXR - JPEG XL modular generic channel-decode differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_channel_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlChannel

open Exr Exr.JxlChannel Exr.JxlModular Exr.JxlMaTree Exr.JxlProps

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

def parseChannelBlob (bs : Bytes) : Option (Array Channel) :=
  if bs.data.size < 4 then none else
  let n := decU32At bs 0
  let rec go (i off : Nat) (acc : Array Channel) : Option (Array Channel) :=
    if i >= n then
      if off == bs.data.size then some acc else none
    else if off + 16 > bs.data.size then none
    else
      let w := decU32At bs off
      let h := decU32At bs (off + 4)
      let stride := decU32At bs (off + 8)
      let len := decU32At bs (off + 12)
      let dataOff := off + 16
      if dataOff + 4 * len > bs.data.size then none
      else
        let data : Array Int :=
          Array.mk (List.range len |>.map fun j =>
            decI32At bs (dataOff + 4 * j))
        go (i + 1) (dataOff + 4 * len)
          (acc.push { data := data, stride := stride, w := w, h := h })
  go 0 4 #[]

def defaultChannel : Channel :=
  { data := #[], stride := 0, w := 0, h := 0 }

def channelsEq (a b : Array Channel) : Bool :=
  a.size == b.size &&
  (List.range a.size).all fun i =>
    let x := a.getD i defaultChannel
    let y := b.getD i defaultChannel
    x.w == y.w && x.h == y.h && x.stride == y.stride && x.data == y.data

def checkD (args : List String) : Bool :=
  match args with
  | limitS :: streamHex :: p1S :: p2S :: p3aS :: p3bS :: p3cS ::
    p3dS :: p3eS :: w0S :: w1S :: w2S :: w3S :: streamS ::
    inHex :: statusS :: outHex :: [] =>
      match limitS.toNat?, parseBytes streamHex, p1S.toNat?, p2S.toNat?,
            p3aS.toNat?, p3bS.toNat?, p3cS.toNat?, p3dS.toNat?,
            p3eS.toNat?, w0S.toNat?, w1S.toNat?, w2S.toNat?, w3S.toNat?,
            streamS.toNat?, parseBytes inHex, statusS.toNat?,
            parseBytes outHex with
      | some limit, some sb, some p1, some p2, some p3a, some p3b,
        some p3c, some p3d, some p3e, some w0, some w1, some w2, some w3,
        some stream, some ib, some status, some ob =>
          match maConfigRead sb limit with
          | none => false
          | some (cfg, nextPos) =>
              match parseChannelBlob ib with
              | none => false
              | some chansIn =>
                  let wp : WpHeader :=
                    { p1 := p1, p2 := p2, p3a := p3a, p3b := p3b,
                      p3c := p3c, p3d := p3d, p3e := p3e,
                      w0 := w0, w1 := w1, w2 := w2, w3 := w3 }
                  match decodeChannelsGeneric cfg wp stream sb nextPos
                      chansIn with
                  | none => status != 0
                  | some (chansOut, _, _) =>
                      if status != 0 then false
                      else
                        match parseChannelBlob ob with
                        | none => false
                        | some expected => channelsEq chansOut expected
      | _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "D" :: args => checkD args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_channel_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl channel vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl channel differential mismatch")
