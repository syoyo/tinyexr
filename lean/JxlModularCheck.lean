/-
  TinyEXR - JPEG XL modular stream-header differential checker (C vs Lean).
  Reads records produced by test/v3/jxl_modular_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlModular

open Exr Exr.JxlBits Exr.JxlModular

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

def parseNats (xs : List String) : Option (List Nat) :=
  xs.mapM (fun s => s.toNat?)

def validWp (w : WpHeader) (p1 p2 p3a p3b p3c p3d p3e w0 w1 w2 w3 : Nat) : Bool :=
  w.p1 == p1 && w.p2 == p2 && w.p3a == p3a && w.p3b == p3b &&
  w.p3c == p3c && w.p3d == p3d && w.p3e == p3e &&
  w.w0 == w0 && w.w1 == w1 && w.w2 == w2 && w.w3 == w3

def checkW (args : List String) : Bool :=
  match args with
  | hex :: ns =>
      match parseBytes hex, parseNats ns with
      | some b, some [p1, p2, p3a, p3b, p3c, p3d, p3e, w0, w1, w2, w3, bits] =>
          match wpHeaderRead b 0 with
          | none => false
          | some (w, p) =>
              p == bits && validWp w p1 p2 p3a p3b p3c p3d p3e w0 w1 w2 w3
      | _, _ => false
  | _ => false

def chunkTransforms (acc : List PaletteTransform) : List Nat → Option (List PaletteTransform)
  | [] => some acc.reverse
  | c :: d :: p :: rest =>
      chunkTransforms ({ colours := c, deltas := d, predictor := p } :: acc) rest
  | _ => none

def checkM (args : List String) : Bool :=
  match args with
  | hex :: ns =>
      match parseBytes hex, parseNats ns with
      | some b, some (status :: useG :: bits :: pp1 :: pp2 :: pp3a :: pp3b ::
          pp3c :: pp3d :: pp3e :: pw0 :: pw1 :: pw2 :: pw3 :: nt :: rest) =>
          if rest.length != 3 * nt then false
          else
            let result := readHeader b 0
            match status with
            | 0 =>
                match chunkTransforms [] rest, result with
                | some ts, (HeaderResult.ok h, p) =>
                    p == bits && h.useGlobalTree == (useG == 1) &&
                    validWp h.wp pp1 pp2 pp3a pp3b pp3c pp3d pp3e
                      pw0 pw1 pw2 pw3 &&
                    h.transforms == ts
                | _, _ => false
            | 1 =>
                match result with
                | (HeaderResult.unsupported, _) => true
                | _ => false
            | 2 =>
                match result with
                | (HeaderResult.corrupt, _) => true
                | _ => false
            | _ => false
      | _, _ => false
  | _ => false

def checkWLine (line : String) : Bool :=
  match fields line with
  | "W" :: args => checkW args
  | _ => false

def checkMLine (line : String) : Bool :=
  match fields line with
  | "M" :: args => checkM args
  | _ => false

def checkLine (line : String) : Bool :=
  if line.startsWith "W " then checkWLine line
  else if line.startsWith "M " then checkMLine line
  else false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_modular_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} jxl modular vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl modular differential mismatch")
