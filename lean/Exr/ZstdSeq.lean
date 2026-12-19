/-
  TinyEXR - verified Zstandard compressed-block sequence decoding and full
  frame execution.

  Extends `Exr/ZstdPayload.lean` from zero-sequence blocks to nonzero
  sequence decoding and match execution: predefined/RLE/FSE/repeat sequence
  tables, literal-length/match-length/offset code tables, reverse sequence
  bitstream state reads, repeat-offset resolution, literal/match copy with
  window and block bounds, cross-block history and table/rep/Huffman state,
  and full frame block-loop assembly.  Checksum-flagged frames remain opaque
  (XXH64 is not modelled) and are rejected by this full decoder.

  Mirrors `nz_build_seq_table`, `nz_resolve_offset`, `nz_decode_block` and
  `nz_decompress_frame` in `deps/nanozstd/src/nanozstd_decode.c`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.ZstdPayload
import Exr.ZstdHuff
import Exr.ZstdFse

namespace Exr.ZstdSeq

open Exr Exr.ZstdFse Exr.ZstdHuff Exr.ZstdPayload

private def fe (s n ns : Nat) : FseEntry :=
  { symbol := s, nbBits := n, newState := ns }

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

/-- Literal-length baselines indexed by LL code 0..35. -/
def llBase : List Nat :=
  [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 20, 22,
   24, 28, 32, 40, 48, 64, 0x80, 0x100, 0x200, 0x400, 0x800, 0x1000,
   0x2000, 0x4000, 0x8000, 0x10000]

/-- Literal-length extra-bit counts indexed by LL code 0..35. -/
def llBits : List Nat :=
  [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3,
   4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]

/-- Match-length baselines indexed by ML code 0..52. -/
def mlBase : List Nat :=
  [3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
   23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 37, 39, 41, 43, 47,
   51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195, 16387, 32771,
   65539]

/-- Match-length extra-bit counts indexed by ML code 0..52. -/
def mlBits : List Nat :=
  [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
   0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11,
   12, 13, 14, 15, 16]

/-- Predefined Zstandard literal-length FSE decoding table (log 6). -/
def predefLL : List FseEntry :=
  [fe 0 4 0, fe 0 4 16, fe 1 5 32, fe 3 5 0, fe 4 5 0, fe 6 5 0,
   fe 7 5 0, fe 9 5 0, fe 10 5 0, fe 12 5 0, fe 14 6 0, fe 16 5 0,
   fe 18 5 0, fe 19 5 0, fe 21 5 0, fe 22 5 0, fe 24 5 0, fe 25 5 32,
   fe 26 5 0, fe 27 6 0, fe 29 6 0, fe 31 6 0, fe 0 4 32, fe 1 4 0,
   fe 2 5 0, fe 4 5 32, fe 5 5 0, fe 7 5 32, fe 8 5 0, fe 10 5 32,
   fe 11 5 0, fe 13 6 0, fe 16 5 32, fe 17 5 0, fe 19 5 32, fe 20 5 0,
   fe 22 5 32, fe 23 5 0, fe 25 4 0, fe 25 4 16, fe 26 5 32, fe 28 6 0,
   fe 30 6 0, fe 0 4 48, fe 1 4 16, fe 2 5 32, fe 3 5 32, fe 5 5 32,
   fe 6 5 32, fe 8 5 32, fe 9 5 32, fe 11 5 32, fe 12 5 32, fe 15 6 0,
   fe 17 5 32, fe 18 5 32, fe 20 5 32, fe 21 5 32, fe 23 5 32, fe 24 5 32,
   fe 35 6 0, fe 34 6 0, fe 33 6 0, fe 32 6 0]

/-- Predefined Zstandard offset FSE decoding table (log 5). -/
def predefOF : List FseEntry :=
  [fe 0 5 0, fe 6 4 0, fe 9 5 0, fe 15 5 0, fe 21 5 0, fe 3 5 0,
   fe 7 4 0, fe 12 5 0, fe 18 5 0, fe 23 5 0, fe 5 5 0, fe 8 4 0,
   fe 14 5 0, fe 20 5 0, fe 2 5 0, fe 7 4 16, fe 11 5 0, fe 17 5 0,
   fe 22 5 0, fe 4 5 0, fe 8 4 16, fe 13 5 0, fe 19 5 0, fe 1 5 0,
   fe 6 4 16, fe 10 5 0, fe 16 5 0, fe 28 5 0, fe 27 5 0, fe 26 5 0,
   fe 25 5 0, fe 24 5 0]

/-- Predefined Zstandard match-length FSE decoding table (log 6). -/
def predefML : List FseEntry :=
  [fe 0 6 0, fe 1 4 0, fe 2 5 32, fe 3 5 0, fe 5 5 0, fe 6 5 0,
   fe 8 5 0, fe 10 6 0, fe 13 6 0, fe 16 6 0, fe 19 6 0, fe 22 6 0,
   fe 25 6 0, fe 28 6 0, fe 31 6 0, fe 33 6 0, fe 35 6 0, fe 37 6 0,
   fe 39 6 0, fe 41 6 0, fe 43 6 0, fe 45 6 0, fe 1 4 16, fe 2 4 0,
   fe 3 5 32, fe 4 5 0, fe 6 5 32, fe 7 5 0, fe 9 6 0, fe 12 6 0,
   fe 15 6 0, fe 18 6 0, fe 21 6 0, fe 24 6 0, fe 27 6 0, fe 30 6 0,
   fe 32 6 0, fe 34 6 0, fe 36 6 0, fe 38 6 0, fe 40 6 0, fe 42 6 0,
   fe 44 6 0, fe 1 4 32, fe 1 4 48, fe 2 4 16, fe 4 5 32, fe 5 5 32,
   fe 7 5 32, fe 8 5 32, fe 11 6 0, fe 14 6 0, fe 17 6 0, fe 20 6 0,
   fe 23 6 0, fe 26 6 0, fe 29 6 0, fe 52 6 0, fe 51 6 0, fe 50 6 0,
   fe 49 6 0, fe 48 6 0, fe 47 6 0, fe 46 6 0]

/-- Repeat offsets (initial RFC defaults 1, 4, 8). -/
structure RepOffsets where
  r0 : Nat
  r1 : Nat
  r2 : Nat
  deriving Repr, DecidableEq

/-- Per-frame decoder state carried across blocks. -/
structure SeqState where
  llTable : List FseEntry := []
  ofTable : List FseEntry := []
  mlTable : List FseEntry := []
  llLog : Nat := 255
  ofLog : Nat := 255
  mlLog : Nat := 255
  huf : Option HufTree := none
  rep : RepOffsets := { r0 := 1, r1 := 4, r2 := 8 }
  deriving Repr

/-- Build one sequence FSE table (`nz_build_seq_table`):
    mode 0 predefined, 1 RLE, 2 FSE-compressed counts, 3 repeat. -/
def buildFseTable (src : Bytes) (maxSym maxLog mode : Nat)
    (predef : List FseEntry) (predefLog : Nat)
    (cur : List FseEntry) (curLog : Nat) (pos : Nat) :
    Option (List FseEntry × Nat × Nat) :=
  match mode with
  | 0 => some (predef, predefLog, pos)
  | 1 =>
      match getU8 src pos with
      | none => none
      | some b =>
          let sym := b.toNat
          if sym > maxSym then none
          else some ([{ symbol := sym, nbBits := 0, newState := 0 }], 0,
            pos + 1)
  | 2 =>
      match readNCount src pos maxSym maxLog with
      | none => none
      | some nc =>
          let total := (nc.norm.map fun v =>
            if v == -1 then 1 else if v > 0 then v.toNat else 0).foldl
            (· + ·) 0
          if total != 1 <<< nc.tableLog then none else
          match fseBuildDTable nc.tableLog nc.norm nc.maxSymbol with
          | none => none
          | some table => some (table, nc.tableLog, nc.pos)
  | _ =>
      if curLog > maxLog then none else some (cur, curLog, pos)

/-- Decode a literals section, returning the decoded literal bytes, next
    block offset and updated Huffman table state.  Handles raw, RLE,
    compressed-Huffman (type 2, embedded direct/FSE tree) and treeless
    (type 3, previous tree) in single- and four-stream framing. -/
def decodeLitSection (b : Bytes) (p q blockMax : Nat)
    (huf : Option HufTree) : Option (Bytes × Nat × Option HufTree) :=
  match parseLiteralsHeader b p with
  | none => none
  | some lh =>
      if lh.regenSize > blockMax then none else
      let litStart := p + lh.headerSize
      match lh.litType with
      | 0 =>
          let litEnd := litStart + lh.regenSize
          if litEnd ≤ q then
            some (b.extract litStart litEnd, litEnd, huf)
          else none
      | 1 =>
          if litStart + 1 > q then none else
          match getU8 b litStart with
          | none => none
          | some v =>
              some (decodeRleChunk v lh.regenSize, litStart + 1, huf)
      | 2 =>
          if !lh.singleStream && lh.regenSize < 6 then none else
          let litEnd := litStart + lh.compSize
          if litEnd > q then none else
          let litData := b.extract litStart litEnd
          match parseHufTree litData with
          | none => none
          | some tree =>
              if tree.consumed > litData.size then none else
              let streamData := litData.extract tree.consumed litData.size
              let outOpt :=
                if lh.singleStream then
                  decodeHufStreamExact tree streamData lh.regenSize
                else
                  decodeFourHufStreams tree streamData lh.regenSize
              match outOpt with
              | none => none
              | some out =>
                  if out.size == lh.regenSize then
                    some (out, litEnd, some tree)
                  else none
      | _ =>
          match huf with
          | none => none
          | some tree =>
              if !lh.singleStream && lh.regenSize < 6 then none else
              let litEnd := litStart + lh.compSize
              if litEnd > q then none else
              let streamData := b.extract litStart litEnd
              let outOpt :=
                if lh.singleStream then
                  decodeHufStreamExact tree streamData lh.regenSize
                else
                  decodeFourHufStreams tree streamData lh.regenSize
              match outOpt with
              | none => none
              | some out =>
                  if out.size == lh.regenSize then
                    some (out, litEnd, huf)
                  else none

/-- Parse the sequence count field (1, 2 or 3 bytes). -/
def parseSeqCount (seq : Bytes) : Option (Nat × Nat) :=
  match getU8 seq 0 with
  | none => none
  | some b0 =>
      let t := b0.toNat
      if t < 128 then some (t, 1)
      else if t < 255 then
        match getU8 seq 1 with
        | none => none
        | some b1 => some ((t - 128) * 256 + b1.toNat, 2)
      else
        match getU16LE seq 1 with
        | none => none
        | some hi => some (hi.toNat + 0x7F00, 3)

/-- Sticky reverse-bit read helper. -/
def revRead (b : Bytes) (rem : Nat) (ov0 : Bool) (n : Nat) :
    Nat × Nat × Bool :=
  let (v, rem', ov) := rbitsRead b rem n
  (v, rem', ov0 || ov)

/-- Resolve an offset code into a distance and updated repeat offsets
    (`nz_resolve_offset`). -/
def resolveOffset (rep : RepOffsets) (ofCode extra : Nat) (ll0 : Bool) :
    Nat × RepOffsets :=
  if ofCode == 0 then
    if ll0 then
      (rep.r1, { r0 := rep.r1, r1 := rep.r0, r2 := rep.r2 })
    else
      (rep.r0, { r0 := rep.r0, r1 := rep.r1, r2 := rep.r2 })
  else if ofCode == 1 then
    let code := 1 + (if ll0 then 1 else 0) + extra
    if code == 1 then
      (rep.r1, { r0 := rep.r1, r1 := rep.r0, r2 := rep.r2 })
    else if code == 2 then
      (rep.r2, { r0 := rep.r2, r1 := rep.r0, r2 := rep.r1 })
    else
      (rep.r0 - 1, { r0 := rep.r0 - 1, r1 := rep.r0, r2 := rep.r1 })
  else
    let offset := (1 <<< ofCode) + extra - 3
    (offset, { r0 := offset, r1 := rep.r0, r2 := rep.r1 })

/-- Copy `n` match bytes from `offset` bytes back, byte by byte so overlapping
    copies replicate correctly. -/
def copyMatchFuel (offset : Nat) : Nat → Bytes → Option Bytes
  | 0, acc => some acc
  | n + 1, acc =>
      if offset == 0 || offset > acc.size then none
      else
        match getU8 acc (acc.size - offset) with
        | none => none
        | some v => copyMatchFuel offset n (acc.push v)

def copyMatch (out : Bytes) (offset n : Nat) : Option Bytes :=
  if offset == 0 || offset > out.size then none
  else copyMatchFuel offset n out

/-- Execute the sequence bitstream: per-sequence extra bits, next states,
    offset resolution, literal consumption and match copy, then append the
    remaining literals. -/
def seqLoop (llT ofT mlT : List FseEntry)
    (stream lit : Bytes) (blockStart blockMax window : Nat)
    (left litPos sll sof sml remaining : Nat) (ov0 : Bool)
    (rep : RepOffsets) (out : Bytes) : Option (Bytes × RepOffsets) :=
  match left with
  | 0 =>
      if ov0 || remaining != 0 then none
      else
        let done := out.size - blockStart
        if litPos > lit.size || done > blockMax then none
        else
          let remLit := lit.size - litPos
          if remLit > blockMax - done then none
          else some (out ++ lit.extract litPos lit.size, rep)
  | left + 1 =>
      match listGet? llT sll, listGet? ofT sof, listGet? mlT sml with
      | some le, some oe, some me =>
          let llCode := le.symbol
          let mlCode := me.symbol
          let ofCode := oe.symbol
          match listGet? llBase llCode, listGet? llBits llCode,
                listGet? mlBase mlCode, listGet? mlBits mlCode with
          | some llb, some llBn, some mlb, some mlBn =>
              let (ofExtra, r1, o1) := revRead stream remaining ov0 ofCode
              let (mlExtra, r2, o2) := revRead stream r1 o1 mlBn
              let (llExtra, r3, o3) := revRead stream r2 o2 llBn
              if o3 then none else
              let last := left == 0
              let (nsll, nsof, nsml, r4, o4) :=
                if last then (sll, sof, sml, r3, o3)
                else
                  let (vll, a1, b1) := revRead stream r3 o3 le.nbBits
                  let (vml, a2, b2) := revRead stream a1 b1 me.nbBits
                  let (vof, a3, b3) := revRead stream a2 b2 oe.nbBits
                  (le.newState + vll, oe.newState + vof,
                    me.newState + vml, a3, b3)
              if o4 then none else
              let llVal := llb + llExtra
              let mlVal := mlb + mlExtra
              let (offset, rep1) := resolveOffset rep ofCode ofExtra
                (llCode == 0)
              let done := out.size - blockStart
              if litPos > lit.size || done > blockMax then none
              else if llVal > lit.size - litPos ||
                      llVal > blockMax - done then none
              else
                let out1 := out ++ lit.extract litPos (litPos + llVal)
                let litPos1 := litPos + llVal
                let done1 := out1.size - blockStart
                if done1 > blockMax then none
                else if offset == 0 || offset > out1.size ||
                        offset > window then none
                else if mlVal > blockMax - done1 then none
                else
                  match copyMatch out1 offset mlVal with
                  | none => none
                  | some out2 =>
                      seqLoop llT ofT mlT stream lit blockStart blockMax
                        window left litPos1 nsll nsof nsml r4 o4 rep1 out2
          | _, _, _, _ => none
      | _, _, _ => none

/-- Set up the reverse bit reader, read initial LL/OF/ML states and run the
    sequence loop. -/
def decodeSequences (llT ofT mlT : List FseEntry)
    (llLog ofLog mlLog : Nat) (stream lit : Bytes)
    (blockStart blockMax window nbSeq : Nat) (rep : RepOffsets)
    (out : Bytes) : Option (Bytes × RepOffsets) :=
  match rbitsStart stream with
  | none => none
  | some rem0 =>
      let (sll, rem1, ov1) := revRead stream rem0 false llLog
      let (sof, rem2, ov2) := revRead stream rem1 ov1 ofLog
      let (sml, rem3, ov3) := revRead stream rem2 ov2 mlLog
      if ov3 || sll ≥ 1 <<< llLog || sof ≥ 1 <<< ofLog ||
          sml ≥ 1 <<< mlLog then none
      else
        seqLoop llT ofT mlT stream lit blockStart blockMax window nbSeq 0
          sll sof sml rem3 false rep out

/-- Decode one compressed block payload `[p, q)` with full literals and
    sequence execution, updating the accumulated frame output and state. -/
def decodeCompBlock (b : Bytes) (p q blockMax window : Nat)
    (out : Bytes) (st : SeqState) : Option (Bytes × SeqState) :=
  match decodeLitSection b p q blockMax st.huf with
  | none => none
  | some (lit, litEnd, huf') =>
      if litEnd > q then none else
      let st1 := { st with huf := huf' }
      if litEnd == q then
        if lit.size > blockMax then none
        else some (out ++ lit, st1)
      else
        let seq := b.extract litEnd q
        match parseSeqCount seq with
        | none => none
        | some (nbSeq, pos1) =>
            if nbSeq == 0 then
              if pos1 != seq.size then none
              else if lit.size > blockMax then none
              else some (out ++ lit, st1)
            else if pos1 >= seq.size then none
            else
              match getU8 seq pos1 with
              | none => none
              | some modes =>
                  if modes.toNat % 4 != 0 then none else
                  let cur := pos1 + 1
                  let tbl := seq.extract cur seq.size
                  let mLL := (modes.toNat >>> 6) % 4
                  let mOF := (modes.toNat >>> 4) % 4
                  let mML := (modes.toNat >>> 2) % 4
                  match buildFseTable tbl 35 9 mLL predefLL 6 st1.llTable
                      st1.llLog 0 with
                  | none => none
                  | some (llT, llL, pLL) =>
                    match buildFseTable tbl 31 8 mOF predefOF 5 st1.ofTable
                        st1.ofLog pLL with
                    | none => none
                    | some (ofT, ofL, pOF) =>
                      match buildFseTable tbl 52 9 mML predefML 6 st1.mlTable
                          st1.mlLog pOF with
                      | none => none
                      | some (mlT, mlL, pML) =>
                        if cur + pML >= seq.size then none else
                        let stream := seq.extract (cur + pML) seq.size
                        let blockStart := out.size
                        match decodeSequences llT ofT mlT llL ofL mlL stream
                            lit blockStart blockMax window nbSeq st1.rep out with
                        | none => none
                        | some (out', rep') =>
                          some (out', { st1 with llTable := llT, ofTable := ofT, mlTable := mlT, llLog := llL, ofLog := ofL, mlLog := mlL, rep := rep' })

/-- Decode a block sequence until a last block is seen, carrying frame output
    and decoder state. -/
private def decodeSeqBlocksAux (b : Bytes) (stop pos blockMax window : Nat)
    (fuel : Nat) (out : Bytes) (st : SeqState) : Option Bytes :=
  match fuel with
  | 0 => none
  | fuel + 1 =>
      match parseBlockHeader b pos with
      | none => none
      | some bh =>
          if bh.blockSize > blockMax then none else
          let payloadStart := pos + 3
          match bh.blockType with
          | 0 =>
              let next := payloadStart + bh.blockSize
              if next > stop then none else
              let out1 := out ++ b.extract payloadStart next
              if bh.last then
                if next == stop then some out1 else none
              else
                decodeSeqBlocksAux b stop next blockMax window fuel out1 st
          | 1 =>
              if payloadStart + 1 > stop then none else
              match getU8 b payloadStart with
              | none => none
              | some v =>
                  let out1 := out ++ decodeRleChunk v bh.blockSize
                  let next := payloadStart + 1
                  if bh.last then
                    if next == stop then some out1 else none
                  else
                    decodeSeqBlocksAux b stop next blockMax window fuel out1 st
          | 2 =>
              let q := payloadStart + bh.blockSize
              if q > stop then none else
              match decodeCompBlock b payloadStart q blockMax window out st with
              | none => none
              | some (out1, st1) =>
                  if bh.last then
                    if q == stop then some out1 else none
                  else
                    decodeSeqBlocksAux b stop q blockMax window fuel out1 st1
          | _ => none

/-- Full Zstandard frame decoder matching `nz_decompress_frame`: frame header,
    raw/RLE/compressed blocks, block bounds, last/trailing/content-size checks.
    Frames with a dictionary ID or checksum flag are rejected (unsupported /
    XXH64 not modelled). -/
def decodeSeqFrame (b : Bytes) : Option Bytes :=
  match parseFrameHeader b with
  | none => none
  | some h =>
      if h.dictId != 0 || h.checksum then none
      else if h.headerSize > b.size then none
      else
        let blockMax := min h.windowSize maxBlockSize
        let st0 : SeqState := {}
        match decodeSeqBlocksAux b b.size h.headerSize blockMax h.windowSize
            (b.size + 1) ByteArray.empty st0 with
        | none => none
        | some payload =>
            match h.contentSize with
            | some cs => if payload.size == cs then some payload else none
            | none => some payload

theorem resolveOffset_code0_not_ll0 (rep : RepOffsets) (extra : Nat) :
    resolveOffset rep 0 extra false = (rep.r0, rep) := by
  simp [resolveOffset]

theorem resolveOffset_code0_ll0 (rep : RepOffsets) (extra : Nat) :
    resolveOffset rep 0 extra true =
      (rep.r1, { r0 := rep.r1, r1 := rep.r0, r2 := rep.r2 }) := by
  simp [resolveOffset]

theorem resolveOffset_ge_two (rep : RepOffsets) (ofCode extra : Nat)
    (ll0 : Bool) (h0 : ofCode ≠ 0) (h1 : ofCode ≠ 1) :
    resolveOffset rep ofCode extra ll0 =
      ((1 <<< ofCode) + extra - 3,
        { r0 := (1 <<< ofCode) + extra - 3, r1 := rep.r0, r2 := rep.r1 }) := by
  unfold resolveOffset
  have hb0 : (ofCode == 0) = false := by simp [h0]
  have hb1 : (ofCode == 1) = false := by simp [h1]
  simp [hb0, hb1]

theorem decodeSeqFrame_none_of_checksum (b : Bytes) (h : FrameHeader)
    (hp : parseFrameHeader b = some h) (hc : h.checksum = true) :
    decodeSeqFrame b = none := by
  unfold decodeSeqFrame
  rw [hp]
  simp [hc]

theorem decodeSeqFrame_none_of_dictId (b : Bytes) (h : FrameHeader)
    (hp : parseFrameHeader b = some h) (hd : h.dictId ≠ 0) :
    decodeSeqFrame b = none := by
  unfold decodeSeqFrame
  rw [hp]
  have hb : (h.dictId != 0) = true := by simp [hd]
  simp [hb]

theorem decodeSeqFrame_none_of_header_gt (b : Bytes) (h : FrameHeader)
    (hp : parseFrameHeader b = some h) (hdict : h.dictId = 0)
    (hchk : h.checksum = false) (hgt : h.headerSize > b.size) :
    decodeSeqFrame b = none := by
  unfold decodeSeqFrame
  rw [hp]
  simp [hdict, hchk, hgt]

end Exr.ZstdSeq
