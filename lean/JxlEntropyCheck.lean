/-
  TinyEXR - JPEG XL entropy primitives differential checker (C vs Lean).
  Reads records produced by test/v3/jxl_entropy_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlAns

open Exr Exr.JxlEntropy Exr.JxlAns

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

def parseNat (s : String) : Option Nat := s.toNat?

def parseSingle (s : String) : Option (Option Nat) :=
  if s == "-1" then some none else (parseNat s).map some

/-- Parse a concatenation of 8-hex-digit table entries. -/
def parseEntries (s : String) : Option (List Nat) :=
  if s == "-" then some []
  else do
    let ds ← parseHexList s.toList
    if ds.length % 8 != 0 then none else
    let rec go : List Nat → List Nat → Option (List Nat)
      | acc, [] => some acc.reverse
      | acc, a :: b :: c :: d :: e :: f :: g :: h :: rest =>
          let v := ((((((a*16+b)*16+c)*16+d)*16+e)*16+f)*16+g)*16+h
          go (v :: acc) rest
      | _, _ => none
    go [] ds

def checkTable (h : PfxHist) (rootBits rootMask subLen : String)
    (single rootHex subHex : String) : Bool :=
  match parseNat rootBits, parseNat rootMask, parseNat subLen,
        parseSingle single, parseEntries rootHex, parseEntries subHex with
  | some rb, some rm, some sl, some sg, some root, some sub =>
      h.rootBits == rb && h.rootMask == rm && h.subLen == sl &&
      h.singleSymbol == sg && h.root == root && h.sub == sub
  | _, _, _, _, _, _ => false

def checkI (hex logS okS spS splitS msbS lsbS bitsS : String) : Bool :=
  match parseBytes hex, parseNat logS, parseNat okS, parseNat bitsS with
  | some b, some log, some ok, some bits =>
      let r := intConfigParse b 0 log
      if ok == 0 then r.isNone
      else
        match r, parseNat spS, parseNat splitS, parseNat msbS, parseNat lsbS with
        | some (cfg, p), some sp, some split, some msb, some lsb =>
            cfg.splitExponent == sp && cfg.split == split &&
            cfg.msbInToken == msb && cfg.lsbInToken == lsb && p == bits
        | _, _, _, _, _ => false
  | _, _, _, _ => false

def checkU (hex spS msbS lsbS tokS resS bitsS : String) : Bool :=
  match parseBytes hex, parseNat spS, parseNat msbS, parseNat lsbS,
        parseNat tokS, parseNat resS, parseNat bitsS with
  | some b, some sp, some msb, some lsb, some tok, some res, some bits =>
      let cfg : IntConfig := { splitExponent := sp, split := 1 <<< sp,
                               msbInToken := msb, lsbInToken := lsb }
      match readUint b 0 cfg tok with
      | none => false
      | some (v, p) => v == res && p == bits
  | _, _, _, _, _, _, _ => false

def checkB (lensHex okS rbS rmS slS sgS rootHex subHex : String) : Bool :=
  match parseBytes lensHex, parseNat okS with
  | some lb, some ok =>
      let lens := lb.data.toList.map (fun v => v.toNat)
      let r := pfxBuild lens
      if ok == 0 then r.isNone
      else
        match r with
        | none => false
        | some h => checkTable h rbS rmS slS sgS rootHex subHex
  | _, _ => false

def checkR (lensHex streamHex symS bitsS : String) : Bool :=
  match parseBytes lensHex, parseBytes streamHex, parseNat symS, parseNat bitsS with
  | some lb, some stream, some sym, some bits =>
      let lens := lb.data.toList.map (fun v => v.toNat)
      match pfxBuild lens with
      | none => false
      | some h =>
          match pfxRead h stream 0 with
          | none => false
          | some (s, p) => s == sym && p == bits
  | _, _, _, _ => false

def checkS (alphaS streamHex okS bitsS rbS rmS slS sgS rootHex subHex : String) : Bool :=
  match parseNat alphaS, parseBytes streamHex, parseNat okS, parseNat bitsS with
  | some alpha, some stream, some ok, some bits =>
      let r := pfxParseSimple stream 0 alpha
      if ok == 0 then r.isNone
      else
        match r with
        | none => false
        | some (h, p) =>
            p == bits && checkTable h rbS rmS slS sgS rootHex subHex
  | _, _, _, _ => false

def checkQ (alphaS streamHex okS bitsS rbS rmS slS sgS rootHex subHex : String) : Bool :=
  match parseNat alphaS, parseBytes streamHex, parseNat okS, parseNat bitsS with
  | some alpha, some stream, some ok, some bits =>
      let r := pfxParse stream 0 alpha
      if ok == 0 then r.isNone
      else
        match r with
        | none => false
        | some (h, p) =>
            p == bits && checkTable h rbS rmS slS sgS rootHex subHex
  | _, _, _, _ => false

def parseBuckets (hex : String) : Option (List AnsBucket) := do
  let bs ← parseBytes hex
  let bytes := bs.data.toList.map (fun v => v.toNat)
  let rec go : List Nat → Option (List AnsBucket)
    | [] => some []
    | a0 :: a1 :: a2 :: a3 :: a4 :: a5 :: a6 :: a7 :: rest => do
        let tl ← go rest
        pure ({ aliasSymbol := a0, aliasCutoff := a1,
                dist := a2 + 256 * a3,
                aliasOffset := a4 + 256 * a5,
                aliasDistXor := a6 + 256 * a7 } :: tl)
    | _ => none
  go bytes

def checkA (hex valS bitsS : String) : Bool :=
  match parseBytes hex, parseNat valS, parseNat bitsS with
  | some b, some val, some bits =>
      match ansReadU8 b 0 with
      | some (v, p) => v == val && p == bits
      | none => false
  | _, _, _ => false

def checkP (hex valS bitsS : String) : Bool :=
  match parseBytes hex, parseNat valS, parseNat bitsS with
  | some b, some val, some bits =>
      match ansReadPrefix b 0 with
      | some (v, p) => v == val && p == bits
      | none => false
  | _, _, _ => false

def checkN (logS hex okS bitsS lbS bmS nbS bucketsHex : String) : Bool :=
  match parseNat logS, parseBytes hex, parseNat okS, parseNat bitsS with
  | some log, some b, some ok, some bits =>
      match ansParse b 0 log with
      | none => ok == 0
      | some (h, p) =>
          if ok == 0 then false
          else
            match parseNat lbS, parseNat bmS, parseNat nbS,
                  parseBuckets bucketsHex with
            | some lb, some bm, some nb, some buckets =>
                p == bits && h.logBucketSize == lb && h.bucketMask == bm &&
                h.nbuckets == nb && h.buckets == buckets
            | _, _, _, _ => false
  | _, _, _, _ => false

def checkM (lbS bmS nbS bucketsHex stateS streamHex symS newStateS bitsS : String) : Bool :=
  match parseNat lbS, parseNat bmS, parseNat nbS, parseBuckets bucketsHex,
        parseNat stateS, parseBytes streamHex, parseNat symS,
        parseNat newStateS, parseNat bitsS with
  | some lb, some bm, some nb, some buckets, some state, some stream,
    some sym, some newState, some bits =>
      let h : AnsHist := { buckets := buckets, nbuckets := nb,
                           logBucketSize := lb, bucketMask := bm }
      match ansReadSymbol h stream 0 state with
      | none => false
      | some (s, st, p) => s == sym && st == newState && p == bits
  | _, _, _, _, _, _, _, _, _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "I" :: hex :: logS :: okS :: spS :: splitS :: msbS :: lsbS :: bitsS :: [] =>
      checkI hex logS okS spS splitS msbS lsbS bitsS
  | "U" :: hex :: spS :: msbS :: lsbS :: tokS :: resS :: bitsS :: [] =>
      checkU hex spS msbS lsbS tokS resS bitsS
  | "B" :: lensHex :: okS :: rbS :: rmS :: slS :: sgS :: rootHex :: subHex :: [] =>
      checkB lensHex okS rbS rmS slS sgS rootHex subHex
  | "R" :: lensHex :: streamHex :: symS :: bitsS :: [] =>
      checkR lensHex streamHex symS bitsS
  | "S" :: alphaS :: streamHex :: okS :: bitsS :: rbS :: rmS :: slS :: sgS ::
      rootHex :: subHex :: [] =>
      checkS alphaS streamHex okS bitsS rbS rmS slS sgS rootHex subHex
  | "Q" :: alphaS :: streamHex :: okS :: bitsS :: rbS :: rmS :: slS :: sgS ::
      rootHex :: subHex :: [] =>
      checkQ alphaS streamHex okS bitsS rbS rmS slS sgS rootHex subHex
  | "A" :: hex :: valS :: bitsS :: [] => checkA hex valS bitsS
  | "P" :: hex :: valS :: bitsS :: [] => checkP hex valS bitsS
  | "N" :: logS :: hex :: okS :: bitsS :: lbS :: bmS :: nbS :: bucketsHex :: [] =>
      checkN logS hex okS bitsS lbS bmS nbS bucketsHex
  | "M" :: lbS :: bmS :: nbS :: bucketsHex :: stateS :: streamHex :: symS ::
      newStateS :: bitsS :: [] =>
      checkM lbS bmS nbS bucketsHex stateS streamHex symS newStateS bitsS
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_entropy_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 160}"
  IO.println s!"{ls.length} jxl entropy vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl entropy differential mismatch")
