/-
  TinyEXR - extended ZSTD chunk-layout differential checker:
  arbitrary flat origin/sampling, deep sample-count data, deep count table.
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
def u64s (s : String) : Option UInt64 := s.toNat?.map Nat.toUInt64
def isInt (s : String) : Option Int := s.toInt?

def parseChans : List String → Option (List Chan)
  | a :: b :: c :: rest => do
      let xs ← nos a
      let ys ← nos b
      let es ← nos c
      let tl ← parseChans rest
      pure ({ xs := xs, ys := ys, es := es } :: tl)
  | [] => some []
  | _ => none

def parseNats (n : Nat) (xs : List String) : Option (List Nat) :=
  if xs.length < n then none else
  (xs.take n).mapM nos

def lineSums (w : Nat) (counts : List Nat) : List Nat :=
  (List.range (counts.length / w)).map fun line =>
    ((List.range w).map fun x => counts.getD (line * w + x) 0).foldl (· + ·) 0

def layoutCheck (l : Layout) (delta : Bool) (fmt flags : Nat) (frame : Nat)
    (n : Nat) (header src inner : List UInt8) : Bool :=
  let wantFmt := if delta then 2 else 1
  let wantFlags := if delta then 1 else 0
  let wantHeader := (emitHeader wantFmt.toUInt32 wantFlags.toUInt32 frame.toUInt64).data.toList
  fmt == wantFmt && flags == wantFlags && header == wantHeader &&
  src.length == n && inner.length % 2 == 0 &&
  encodeInner delta l src == some inner && decodeInner delta l inner == some src

def checkTail (kind : String) (w lines : Nat) (chans : List Chan) (x y : Int)
    (deep : Bool) (deepTotals : List Nat) (tail : List String) : Bool :=
  match tail with
  | [fmtS, flagsS, frameS, nS, headerHex, srcHex, innerHex] =>
      match nos fmtS, nos flagsS, u64s frameS, nos nS, parseHex headerHex.toList,
            parseHex srcHex.toList, parseHex innerHex.toList with
      | some fmt, some flags, some frame, some n, some header, some src, some inner =>
          let l : Layout := { width := w, lines := lines, chans := chans,
                              x := x, y := y, deep := deep,
                              deepTotals := deepTotals,
                              table := kind == "B" }
          let delta := kind == "G"
          layoutCheck l delta fmt flags frame.toNat n header src inner
      | _, _, _, _, _, _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "G" :: ws :: ls :: nchs :: xs :: ys :: rest =>
      match ws.toNat?, ls.toNat?, nchs.toNat?, isInt xs, isInt ys with
      | some w, some lines, some nch, some x, some y =>
          if rest.length < nch * 3 + 7 then false else
          match parseChans (rest.take (nch * 3)) with
          | some chans => checkTail "G" w lines chans x y false [] (rest.drop (nch * 3))
          | none => false
      | _, _, _, _, _ => false
  | "D" :: ws :: ls :: nchs :: xs :: ys :: rest =>
      match ws.toNat?, ls.toNat?, nchs.toNat?, isInt xs, isInt ys with
      | some w, some lines, some nch, some x, some y =>
          let needC := nch * 3 + w * lines + 7
          if rest.length < needC then false else
          match parseChans (rest.take (nch * 3)) with
          | none => false
          | some chans =>
              match parseNats (w * lines) (rest.drop (nch * 3)) with
              | none => false
              | some counts =>
                  checkTail "D" w lines chans x y true (lineSums w counts)
                    (rest.drop (nch * 3 + w * lines))
      | _, _, _, _, _ => false
  | "C" :: ws :: ls :: nchs :: xs :: ys :: rest =>
      match ws.toNat?, ls.toNat?, nchs.toNat?, isInt xs, isInt ys with
      | some w, some lines, some nch, some x, some y =>
          let needC := nch * 3 + w * lines + 7
          if rest.length < needC then false else
          match parseChans (rest.take (nch * 3)) with
          | none => false
          | some chans =>
              match parseNats (w * lines) (rest.drop (nch * 3)) with
              | none => false
              | some cum =>
                  checkTail "C" w lines chans x y true (cumLineTotals w lines cum)
                    (rest.drop (nch * 3 + w * lines))
      | _, _, _, _, _ => false
  | "B" :: ws :: ls :: rest =>
      match ws.toNat?, ls.toNat? with
      | some w, some lines => checkTail "B" w lines [] 0 0 false [] rest
      | _, _ => false
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/zstd_layout_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 5 then IO.println s!"bad line {idx}"
  IO.println s!"{ls.length} extended ZSTD layout vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "extended ZSTD layout mismatch")
