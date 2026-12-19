/-
  TinyEXR - OpenEXR ZSTD chunk-layout differential checker (C vs Lean).
  Input records are produced by test/v3/zstd_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.ZstdExr

open Exr.ZstdExr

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

def nos (s : String) : Option Nat := s.toNat?
def u32s (s : String) : Option UInt32 := s.toNat?.map Nat.toUInt32
def u64s (s : String) : Option UInt64 := s.toNat?.map Nat.toUInt64

def parseChans : List String → Option (List Chan)
  | a :: b :: c :: rest => do
      let xs ← nos a
      let ys ← nos b
      let es ← nos c
      let tl ← parseChans rest
      pure ({ xs := xs, ys := ys, es := es } :: tl)
  | [] => some []
  | _ => none

def checkLine (line : String) : Bool :=
  match fields line with
  | "Z" :: w :: lines :: nch :: rest =>
      match nos nch with
      | none => false
      | some nc =>
        let need := nc * 3
        if rest.length < need + 7 then false
        else
          let chanFields := rest.take need
          let tail := rest.drop need
          match parseChans chanFields, tail with
          | some chans, [format, flags, frame, n, headerHex, srcHex, innerHex] =>
              match u32s format, u32s flags, u64s frame, nos n,
                    parseHex headerHex.toList, parseHex srcHex.toList,
                    parseHex innerHex.toList, nos w, nos lines with
              | some fm, some fl, some fs, some nn, some h, some src, some inner,
                some ww, some ll =>
                  let l : Layout := { width := ww, lines := ll, chans := chans }
                  let wantHeader : List UInt8 :=
                    (emitHeader fm fl fs).data.toList
                  let encOk := encodeInner true l src == some inner
                  let decOk := decodeInner true l inner == some src
                  let lenOk := src.length == nn && inner.length % 2 == 0
                  let parseOk :=
                    match parseHeader (ByteArray.mk wantHeader.toArray) with
                    | some (pf, pfl, pfs) => pf == fm && pfl == fl && pfs == fs
                    | none => false
                  let headerOk := wantHeader == h
                  headerOk && encOk && decOk && lenOk && parseOk
              | _, _, _, _, _, _, _, _, _ => false
          | _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/zstd_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"bad line {idx}"
  IO.println s!"{ls.length} zstd layout vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "zstd layout differential mismatch")
