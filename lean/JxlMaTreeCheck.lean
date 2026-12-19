/-
  TinyEXR - JPEG XL modular MA-tree header/config differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_ma_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlMaFlat

open Exr Exr.JxlBits Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlProps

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

def checkM (args : List String) : Bool :=
  match args with
  | limitS :: hex :: okS :: bitsS :: canonHex :: [] =>
      match limitS.toNat?, parseBytes hex, okS.toNat?, bitsS.toNat? with
      | some limit, some b, some ok, some bits =>
          match maConfigRead b limit with
          | none => ok == 1
          | some (cfg, p) =>
              if ok != 0 || p != bits then false
              else
                match parseBytes canonHex with
                | none => false
                | some cb =>
                    serializeMa cfg == cb.data.toList.map (fun v => v.toNat)
      | _, _, _, _ => false
  | _ => false

def chunk4 (bs : List Nat) : Option (List UInt32) :=
  let rec go : List Nat → Option (List UInt32)
    | [] => some []
    | a :: b :: c :: d :: rest => do
        let tl ← go rest
        pure ((a + 256 * b + 65536 * c + 16777216 * d).toUInt32 :: tl)
    | _ => none
  go bs

def bytesNat (s : String) : Option (List Nat) :=
  (parseBytes s).map (fun b => b.data.toList.map (fun v => v.toNat))

def decodeCache (bs : List Nat) : Option (List Int) := do
  let ws ← chunk4 bs
  pure (ws.map fun w =>
    let n := w.toNat
    if n ≥ 2147483648 then (n : Int) - 4294967296 else (n : Int))

def checkF (args : List String) : Bool :=
  match args with
  | limitS :: hex :: flatHex :: [] =>
      match limitS.toNat?, parseBytes hex, bytesNat flatHex with
      | some limit, some b, some exp =>
          match maConfigRead b limit with
          | none => false
          | some (cfg, _) =>
              match flattenMa cfg with
              | none => false
              | some (fs, _) => serializeFlat fs == exp
      | _, _, _ => false
  | _ => false

def checkL (args : List String) : Bool :=
  match args with
  | limitS :: hex :: cacheHex :: leafHex :: [] =>
      match limitS.toNat?, parseBytes hex, bytesNat cacheHex, bytesNat leafHex with
      | some limit, some b, some cacheB, some expLeaf =>
          match maConfigRead b limit with
          | none => false
          | some (cfg, _) =>
              match flattenMa cfg, decodeCache cacheB with
              | some (fs, _), some cache =>
                  match maGetLeaf fs cache with
                  | none => false
                  | some lf => serializeLeaf lf == expLeaf
              | _, _ => false
      | _, _, _, _ => false
  | _ => false


def byteAt (bs : Bytes) (i : Nat) : Nat :=
  (bs.data.getD i 0).toNat

def decU32At (bs : Bytes) (off : Nat) : Nat :=
  byteAt bs off + 256 * byteAt bs (off + 1) +
  65536 * byteAt bs (off + 2) + 16777216 * byteAt bs (off + 3)

def decI32At (bs : Bytes) (off : Nat) : Int :=
  let u := decU32At bs off
  if u ≥ 2147483648 then (u : Int) - 4294967296 else (u : Int)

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

def checkX (args : List String) : Bool :=
  match args with
  | limitS :: hex :: cacheHex :: ctxHex :: leafHex :: [] =>
      match limitS.toNat?, parseBytes hex, bytesNat cacheHex,
            parseBytes ctxHex, bytesNat leafHex with
      | some limit, some b, some cacheB, some cb, some expLeaf =>
          match maConfigRead b limit with
          | none => false
          | some (cfg, _) =>
              match flattenMa cfg, decodeCache cacheB,
                    parsePropContext cb with
              | some (fs, _), some cache, some ctx =>
                  match maGetLeafFull fs cache (some ctx) with
                  | none => false
                  | some lf => serializeLeaf lf == expLeaf
              | _, _, _ => false
      | _, _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "M" :: args => checkM args
  | "F" :: args => checkF args
  | "L" :: args => checkL args
  | "X" :: args => checkX args
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_ma_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  IO.println s!"{ls.length} jxl ma-tree vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl ma-tree differential mismatch")
