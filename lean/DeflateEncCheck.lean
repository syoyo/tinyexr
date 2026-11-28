/-
  TinyEXR - DEFLATE encoder LZ77 differential checker (C vectors vs Lean model).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.DeflateEncoder
import Exr.DeflateLzParse

open Exr.Deflate.Encoder

def encFields (s : String) : List String := (s.splitOn " ").filter (fun f => f != "")

def encNat (s : String) : Nat := s.toNat?.getD 0

def encHexVal (c : Char) : Nat :=
  if c >= '0' && c <= '9' then c.toNat - '0'.toNat
  else if c >= 'a' && c <= 'f' then c.toNat - 'a'.toNat + 10
  else if c >= 'A' && c <= 'F' then c.toNat - 'A'.toNat + 10
  else 0

def encParseHexNat (s : String) : Nat := s.foldl (fun acc c => acc * 16 + encHexVal c) 0

def encParseBytes (s : String) : List UInt8 :=
  let cs := s.toList
  (List.range (cs.length / 2)).map (fun i =>
    UInt8.ofNat (encParseHexNat (String.ofList ((cs.drop (i * 2)).take 2))))

def encParseTok (s : String) : Option (Nat × Nat) :=
  match s.splitOn ":" with
  | [a, b] => some (encNat a, encNat b)
  | _ => none

def encParseToks (fields : List String) : Option (List Tok) :=
  fields.foldr (fun f acc =>
    match encParseTok f, acc with
    | some (l, d), some ts => some ({ len := l, dist := d } :: ts)
    | _, _ => none) (some [])

/-- Exact token-stream equality: the whole greedy hash-chain parse must agree
    with the C encoder token for token. -/
def encTokensExact (raw : List UInt8) (fields : List String) : Bool :=
  match encParseToks fields with
  | none => false
  | some ts => LZ.parse raw == ts

def encTokensValid (raw : List UInt8) : List String → Nat → Bool
  | [], pos => pos == raw.length
  | t :: rest, pos =>
      match encParseTok t with
      | none => false
      | some (len, dist) =>
          if len == 0 then
            pos < raw.length && encTokensValid raw rest (pos + 1)
          else if 3 <= len && len <= 258 && 0 < dist && dist <= 32768 &&
              dist <= pos && pos + len <= raw.length then
            (List.range len).all (fun k =>
              raw.getD (pos - dist + k) 0 == raw.getD (pos + k) 0) &&
              encTokensValid raw rest (pos + len)
          else false

def encCheckLine (line : String) : Bool :=
  let f := encFields line
  if f.length < 2 then true else
  match f.getD 0 "" with
  | "H" =>
      f.length >= 5 &&
      let raw := encParseBytes (f.getD 1 "")
      let i := encNat (f.getD 2 "")
      let hb := encNat (f.getD 3 "")
      let expected := encNat (f.getD 4 "")
      10 <= hb && hb <= 17 &&
      hash4 raw i (32 - hb) == expected
  | "M" =>
      f.length >= 6 &&
      let raw := encParseBytes (f.getD 1 "")
      let a := encNat (f.getD 2 "")
      let b := encNat (f.getD 3 "")
      let maxlen := encNat (f.getD 4 "")
      let expected := encNat (f.getD 5 "")
      matchLen raw a b maxlen == expected
  | "T" => encTokensExact (encParseBytes (f.getD 1 "")) (f.drop 2)
  | _ => true

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "/tmp/opencode/deflate_enc_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (fun l => l != "")
  let mut bad := 0
  for (idx, line) in List.zip (List.range ls.length) ls do
    if !encCheckLine line then
      bad := bad + 1
      IO.println s!"mismatch at line {idx + 1}: {line.take 160}"
  IO.println s!"{ls.length} DEFLATE encoder LZ77 vectors checked, {bad} mismatches"
  if bad != 0 then
    throw (IO.userError "DEFLATE encoder differential mismatch")
