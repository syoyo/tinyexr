/-
  TinyEXR - lossless JPEG XL chunk framing/rounding differential checker.
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Jxl

open Exr Exr.Jxl

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def hexVal (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHex : List Char → Option (List UInt8)
  | [] => some []
  | a :: b :: rest => do
      let x ← hexVal a
      let y ← hexVal b
      let tl ← parseHex rest
      pure ((x * 16 + y).toUInt8 :: tl)
  | _ => none

def readU32 : List UInt8 → Option (Nat × List UInt8)
  | a :: b :: c :: d :: rest =>
      some (a.toNat + 256 * b.toNat + 65536 * c.toNat +
            16777216 * d.toNat, rest)
  | _ => none

def skipStreams : Nat → List UInt8 → Option (List UInt8)
  | 0, bs => some bs
  | n + 1, bs => do
      let (len, rest) ← readU32 bs
      if rest.length < len then none else skipStreams n (rest.drop len)

def frameStarts : Nat → Nat → Nat → Nat → List UInt8 → Option (List UInt8) :=
  fun version width lines ptype bs =>
    let groups := (List.range 3).map fun k =>
      if k = group version ptype then
        let rows := groupRows version lines ptype
        let per := rowsPerStream width
        streamCount rows per
      else 0
    groups.foldlM (fun acc n => skipStreams n acc) bs

def checkLine (line : String) : Bool :=
  match fields line with
  | ["J", vs, ws, ls, pts, ks, srcHex, decHex, chunkHex] =>
      match vs.toNat?, ws.toNat?, ls.toNat?, pts.toNat?, ks.toNat?,
            parseHex srcHex.toList, parseHex decHex.toList,
            parseHex chunkHex.toList with
      | some version, some width, some lines, some ptype, some keep,
        some src, some dec, some chunk =>
          let header := (emitHeader version.toUInt32).data.toList
          let headerOk := chunk.take 8 = header
          let parseOk := parseHeader (ByteArray.mk (chunk.take 8).toArray) =
            some version.toUInt32
          let frameOk :=
            if version == 1 || version == 2 then
              frameStarts version width lines ptype (chunk.drop 8) = some []
            else false
          let model := decodeBlock keep ptype src
          let decOk := model = dec
          let lenOk := model.length = src.length
          let idemOk := decodeBlock keep ptype dec = dec
          headerOk && parseOk && frameOk && decOk && lenOk && idemOk
      | _, _, _, _, _, _, _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  for line in ls do
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"mismatch: {line.take 100}"
  IO.println s!"{ls.length} JPEG XL framing/rounding vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "JPEG XL layout differential mismatch")
