/-
  TinyEXR - lossy JPEG XL v3 framing differential checker.
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlLossy

open Exr.JxlLossy

def fields (s : String) : List String := (s.splitOn " ").filter (· != "")

def hexVal (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHex (s : String) : Option (List UInt8) :=
  let rec go : List Char → Option (List UInt8)
    | [] => some []
    | a :: b :: rest => do
        let x ← hexVal a
        let y ← hexVal b
        let tl ← go rest
        pure ((x * 16 + y).toUInt8 :: tl)
    | _ => none
  go s.toList

def parseChans : List String → Option (List ChDesc)
  | [] => some []
  | nb :: pt :: xs :: ys :: rest => do
      let bytes ← parseHex nb
      let nameByte ← bytes.head?
      let n ← (pt).toNat?
      let x ← xs.toNat?
      let y ← ys.toNat?
      let tl ← parseChans rest
      pure ({ name := Char.ofNat nameByte.toNat, ptype := n, xs := x, ys := y } :: tl)
  | _ => none

def checkLine (line : String) : Bool :=
  match fields line with
  | "L" :: ws :: ls :: nchs :: rest =>
      match ws.toNat?, ls.toNat? with
      | some w, some lines =>
          if rest.isEmpty then false else
          let chunkHex := rest.getLast?
          match nchs.toNat?, chunkHex, parseHex (chunkHex.getD ""),
                parseChans rest.dropLast with
          | some n, some _, some chunk, some chans =>
              chans.length == n && lossyFrameCheck w lines chans chunk
          | _, _, _, _ => false
      | _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_lossy_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  for line in ls do
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"mismatch: {line.take 100}"
  IO.println s!"{ls.length} lossy JPEG XL v3 framing vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "lossy JPEG XL v3 framing mismatch")
