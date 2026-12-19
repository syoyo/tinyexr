/-
  TinyEXR - verified JPEG XL TOC layout parser (sizes, offsets, section
  table entry construction).

  Mirrors the non-permuted branch of `nj_read_toc` in
  `deps/nanojpxl/src/nanojpxl_decode.c`: byte-alignment padding, per-section
  U32 sizes, the second alignment, cumulative byte offsets and identity
  permutation mapping.  The entropy-coded permutation branch and section
  payload decoding remain separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDecode
import Exr.JxlStream

namespace Exr.JxlToc

open Exr Exr.JxlBits Exr.JxlStream Exr.JxlDecode

/-- One TOC entry: byte offset and length of a section. -/
structure TocEntry where
  off : Nat
  len : Nat
  deriving Repr, DecidableEq

/-- Zero-pad the bit position to the next byte boundary, requiring zero
    padding bits (`nj_br_zero_pad_to_byte`). -/
def zeroPadToByte (b : Bytes) (pos : Nat) : Option Nat :=
  let rem := pos % 8
  if rem == 0 then some pos
  else
    match readBits b pos (8 - rem) with
    | none => none
    | some (v, p') => if v == 0 then some p' else none

private def readSizes (b : Bytes) : Nat → Nat → List Nat → Option (List Nat × Nat)
  | 0, pos, acc => some (acc.reverse, pos)
  | k + 1, pos, acc =>
      match readU32 b pos 0 10 1024 14 17408 22 4211712 30 with
      | none => none
      | some (sz, p1) => readSizes b k p1 (sz :: acc)

private def buildEntries (start : Nat) : List Nat → List TocEntry → List TocEntry
  | [], acc => acc.reverse
  | sz :: rest, acc =>
      buildEntries (start + sz) rest ({ off := start, len := sz } :: acc)

private def cumulative : Nat → List Nat → List Nat
  | _, [] => []
  | start, sz :: rest => start :: cumulative (start + sz) rest

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

private def buildPermEntries (sizes offs perm : List Nat) (acc : List TocEntry) :
    Option (List TocEntry) :=
  match perm with
  | [] => some acc.reverse
  | i :: rest =>
      match listGet? offs i, listGet? sizes i with
      | some o, some l => buildPermEntries sizes offs rest ({ off := o, len := l } :: acc)
      | _, _ => none

/-- Parse a TOC (`nj_read_toc`), supporting the identity path and the
    entropy-coded permutation branch (without LZ77 decoder execution).
    Returns entries and consumed bit position. -/
def readToc (b : Bytes) (count : Nat) (pos0 : Nat := 0) : Option (List TocEntry × Nat) :=
  if count > 65536 then none
  else
    match readBits b pos0 1 with
    | none => none
    | some (permFlag, p1) =>
        if permFlag != 0 then
          match decInitParseFrom b p1 8 with
          | none => none
          | some (hdr, pd) =>
              if hdr.lz77Enabled then none
              else
                let beginRes :=
                  if hdr.usePrefix then some (0, pd)
                  else readBits b pd 32
                match beginRes with
                | none => none
                | some (state0, pb) =>
                    match readPermutation hdr b pb state0 count 0 with
                    | none => none
                    | some (perm, st, pp) =>
                        if !(hdr.usePrefix || st == 0x130000) then none
                        else
                          match zeroPadToByte b pp with
                          | none => none
                          | some p2 =>
                              match readSizes b count p2 [] with
                              | none => none
                              | some (sizes, p3) =>
                                  match zeroPadToByte b p3 with
                                  | none => none
                                  | some p4 =>
                                      let startBytes := p4 / 8
                                      let offs := cumulative startBytes sizes
                                      match buildPermEntries sizes offs perm [] with
                                      | none => none
                                      | some entries => some (entries, p4)
        else
          match zeroPadToByte b p1 with
          | none => none
          | some p2 =>
              match readSizes b count p2 [] with
              | none => none
              | some (sizes, p3) =>
                  match zeroPadToByte b p3 with
                  | none => none
                  | some p4 =>
                      let startBytes := p4 / 8
                      some (buildEntries startBytes sizes [], p4)

/-- Result of `nj_enter_section`. -/
inductive EnterResult where
  | okUnchanged
  | okRange (off len : Nat)
  | corrupt
  deriving Repr, DecidableEq

/-- Validate/select a TOC section (`nj_enter_section`).  A single-section or
    empty TOC leaves the reader unchanged; otherwise the selected entry must
    lie inside the stream. -/
def enterSection (toc : List TocEntry) (brSize i : Nat) : EnterResult :=
  if toc.length ≤ 1 then EnterResult.okUnchanged
  else if i ≥ toc.length then EnterResult.corrupt
  else
    match listGet? toc i with
    | none => EnterResult.corrupt
    | some e =>
        if e.off ≤ brSize && e.len ≤ brSize - e.off then
          EnterResult.okRange e.off e.len
        else EnterResult.corrupt

theorem enterSection_single (toc : List TocEntry) (brSize i : Nat)
    (h : toc.length ≤ 1) : enterSection toc brSize i = EnterResult.okUnchanged := by
  simp [enterSection, h]

theorem zeroPadToByte_aligned (b : Bytes) (pos : Nat)
    (h : pos % 8 = 0) : zeroPadToByte b pos = some pos := by
  unfold zeroPadToByte
  simp [h]

theorem readToc_none_of_count_gt (b : Bytes) (count : Nat)
    (h : 65536 < count) : readToc b count = none := by
  simp [readToc, h]

end Exr.JxlToc
