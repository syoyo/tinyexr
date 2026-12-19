/-
  TinyEXR - JPEG XL modular top-level channel-decode dispatch differential
  checker (C vs Lean).  Reads records produced by
  test/v3/jxl_channels_full_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDecodeChannels

open Exr Exr.JxlBits Exr.JxlStream Exr.JxlModular Exr.JxlDecodeChannels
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

def channelEq (a b : Channel) : Bool :=
  a.w == b.w && a.h == b.h && a.stride == b.stride && a.data == b.data

def channelsEq (a b : Array Channel) : Bool :=
  a.size == b.size &&
  (List.range a.size).all fun i =>
    channelEq (a.getD i defaultChannel) (b.getD i defaultChannel)

def parseMeta (bs : Bytes) : Option (Nat × WpHeader × Nat) :=
  if bs.data.size != 52 then none else
  let limit := decU32At bs 0
  let wp : WpHeader :=
    { p1 := decU32At bs 4, p2 := decU32At bs 8,
      p3a := decU32At bs 12, p3b := decU32At bs 16,
      p3c := decU32At bs 20, p3d := decU32At bs 24,
      p3e := decU32At bs 28,
      w0 := decU32At bs 32, w1 := decU32At bs 36,
      w2 := decU32At bs 40, w3 := decU32At bs 44 }
  let streamIdx := decU32At bs 48
  some (limit, wp, streamIdx)

def checkH (args : List String) : Bool :=
  match args with
  | streamHex :: metaHex :: inHex :: statusS :: stateS :: bitsS :: outHex :: [] =>
      match parseBytes streamHex, parseBytes metaHex, parseBytes inHex,
            statusS.toNat? with
      | some sb, some mb, some ib, some status =>
          match parseMeta mb, parseChannelBlob ib with
          | some (limit, wp, streamIdx), some chansIn =>
              match maConfigRead sb limit with
              | none => false
              | some (cfg, nextPos) =>
                  match decodeChannels cfg wp streamIdx sb nextPos chansIn with
                  | none => status != 0
                  | some (chansOut, rt, posOut) =>
                      if status != 0 then false
                      else
                        match stateS.toNat?, bitsS.toNat?, parseBytes outHex with
                        | some stateExp, some bitsExp, some ob =>
                            match parseChannelBlob ob with
                            | none => false
                            | some expChans =>
                                rt.state == stateExp && posOut == bitsExp &&
                                channelsEq chansOut expChans
                        | _, _, _ => false
          | _, _ => false
      | _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "H" :: args => checkH args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_channels_full_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl full-channel vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl full-channel differential mismatch")
