/-
  TinyEXR - verified Zstandard payload-internal framing component.

  Models the RFC 8878 / nanozstd frame header parser (`parseFrameHeader`), a
  canonical simple frame-header emitter, the 3-byte block header codec, and a
  total decoder for raw/RLE block payloads.  Compressed (type 2) blocks remain
  the opaque codec boundary.

  The frame-header parser is bit-exactly differential-gated against libzstd's
  `ZSTD_getFrameHeader` by `make zstd-payload-diff`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes
import Exr.ZstdHuff
import Mathlib.Tactic

namespace Exr.ZstdPayload

open Exr
open Exr.ZstdHuff

/-- Zstandard frame magic (little-endian `0xFD2FB528`). -/
def frameMagic : UInt32 := 0xFD2FB528

/-- Maximum Zstandard block size (128 KiB). -/
def maxBlockSize : Nat := 131072

/-- Semantic standard Zstandard frame header. -/
structure FrameHeader where
  headerSize : Nat
  windowSize : Nat
  contentSize : Option Nat
  singleSegment : Bool
  checksum : Bool
  fcsFlag : Nat
  dictId : Nat
  didFlag : Nat
  deriving Repr, DecidableEq

/-- Parse a standard Zstandard frame header, mirroring `nz_parse_frame_header`
    in `deps/nanozstd/src/nanozstd_decode.c`. -/
def parseFrameHeader (b : Bytes) : Option FrameHeader :=
  match getU32LE b 0 with
  | none => none
  | some magic =>
    if magic != frameMagic then none else
    match getU8 b 4 with
    | none => none
    | some fhd =>
      if (fhd &&& 8) != 0 then none else
      let fcsFlag := (fhd >>> 6).toNat
      let single := ((fhd >>> 5) &&& 1) == 1
      let checksum := ((fhd >>> 2) &&& 1) == 1
      let didFlag := (fhd &&& 3).toNat
      let windowOpt : Option Nat :=
        if single then some 0 else
          match getU8 b 5 with
          | none => none
          | some wd =>
            let exp := (wd >>> 3).toNat
            let mant := (wd &&& 7).toNat
            let base := (1 : Nat) <<< (10 + exp)
            some (base + (base / 8) * mant)
      match windowOpt with
      | none => none
      | some windowFromDesc =>
        let pos1 := if single then 5 else 6
        let dictSize :=
          if didFlag == 0 then 0
          else if didFlag == 1 then 1
          else if didFlag == 2 then 2
          else 4
        let dictOpt : Option Nat :=
          if dictSize == 0 then some 0
          else if dictSize == 1 then (getU8 b pos1).map (fun v => v.toNat)
          else if dictSize == 2 then (getU16LE b pos1).map (fun v => v.toNat)
          else (getU32LE b pos1).map (fun v => v.toNat)
        match dictOpt with
        | none => none
        | some dictId =>
          let pos2 := pos1 + dictSize
          let fcsSize :=
            if fcsFlag == 0 then (if single then 1 else 0)
            else if fcsFlag == 1 then 2
            else if fcsFlag == 2 then 4
            else 8
          let csOpt : Option (Option Nat) :=
            if fcsSize == 0 then some none
            else if fcsSize == 1 then
              (getU8 b pos2).map (fun v => some v.toNat)
            else if fcsSize == 2 then
              (getU16LE b pos2).map (fun v => some (v.toNat + 256))
            else if fcsSize == 4 then
              (getU32LE b pos2).map (fun v => some v.toNat)
            else
              (getU64LE b pos2).map (fun v => some v.toNat)
          match csOpt with
          | none => none
          | some contentSize =>
            let headerSize := pos2 + fcsSize
            if headerSize > 18 then none else
            let windowSize := if single then contentSize.getD 0 else windowFromDesc
            some { headerSize, windowSize, contentSize, singleSegment := single,
                   checksum, fcsFlag, dictId, didFlag }

/-- Push `n` little-endian bytes of `v` (low byte first). -/
def pushLEBytes : Nat → Nat → Bytes → Bytes
  | 0, _, acc => acc
  | n + 1, v, acc =>
      pushLEBytes n (v / 256) (acc.push (v % 256).toUInt8)

theorem pushLEBytes_size (n v : Nat) (acc : Bytes) :
    (pushLEBytes n v acc).size = acc.size + n := by
  induction n generalizing v acc with
  | zero => simp [pushLEBytes]
  | succ n ih =>
      rw [pushLEBytes]
      rw [ih (v / 256) (acc.push (v % 256).toUInt8)]
      simp [ByteArray.size_push]
      omega

/-- Canonical simple frame header: single-segment, 4-byte content size,
    no checksum and no dictionary ID. -/
def emitSimpleFrameHeader (contentSize : Nat) : Bytes :=
  (putU32LE frameMagic ByteArray.empty ++ putU8 0xA0 ByteArray.empty) ++
  putU32LE contentSize.toUInt32 ByteArray.empty

theorem emitSimpleFrameHeader_size (contentSize : Nat) :
    (emitSimpleFrameHeader contentSize).size = 9 := by
  simp [emitSimpleFrameHeader, putU32LE, putU8, ByteArray.size_push]

private theorem putU32LE_size (v : UInt32) (acc : Bytes) :
    (putU32LE v acc).size = acc.size + 4 := by
  simp [putU32LE, ByteArray.size_push]

private theorem putU8_size (v : UInt8) (acc : Bytes) :
    (putU8 v acc).size = acc.size + 1 := by
  simp [putU8, ByteArray.size_push]

private theorem getU32LE_emitSimple_0 (cs : Nat) :
    getU32LE (emitSimpleFrameHeader cs) 0 = some frameMagic := by
  have hp1 : ((putU32LE frameMagic ByteArray.empty) ++
      putU8 0xA0 ByteArray.empty).size = 5 := by
    rw [ByteArray.size_append, putU32LE_size, putU8_size]
    rfl
  unfold emitSimpleFrameHeader
  rw [getU32LE_append_left (a := (putU32LE frameMagic ByteArray.empty ++
      putU8 0xA0 ByteArray.empty))
    (b := putU32LE cs.toUInt32 ByteArray.empty) (i := 0) (by omega)]
  rw [getU32LE_append_left (a := putU32LE frameMagic ByteArray.empty)
    (b := putU8 0xA0 ByteArray.empty) (i := 0)
    (by simp [putU32LE_size, ByteArray.size_empty])]
  have h := getU32LE_putU32LE (ByteArray.empty) frameMagic
  simpa [frameMagic] using h

private theorem getU8_emitSimple_4 (cs : Nat) :
    getU8 (emitSimpleFrameHeader cs) 4 = some 0xA0 := by
  have hp1 : ((putU32LE frameMagic ByteArray.empty) ++
      putU8 0xA0 ByteArray.empty).size = 5 := by
    rw [ByteArray.size_append, putU32LE_size, putU8_size]
    rfl
  unfold emitSimpleFrameHeader
  unfold getU8
  rw [getU8?_append_left (a := (putU32LE frameMagic ByteArray.empty ++
      putU8 0xA0 ByteArray.empty))
    (b := putU32LE cs.toUInt32 ByteArray.empty) (i := 4) (by omega)]
  rw [getU8?_append_right (a := putU32LE frameMagic ByteArray.empty)
    (b := putU8 0xA0 ByteArray.empty) (i := 4) (by simp [putU32LE_size, ByteArray.size_empty])]
  have hidx : 4 - (putU32LE frameMagic ByteArray.empty).size =
      ByteArray.empty.size := by
    rw [putU32LE_size]
    simp
  rw [hidx]
  simpa [putU8] using getU8?_push_eq ByteArray.empty (0xA0 : UInt8)

private theorem getU32LE_emitSimple_5 (cs : Nat) :
    getU32LE (emitSimpleFrameHeader cs) 5 = some cs.toUInt32 := by
  have hp1 : ((putU32LE frameMagic ByteArray.empty) ++
      putU8 0xA0 ByteArray.empty).size = 5 := by
    rw [ByteArray.size_append, putU32LE_size, putU8_size]
    rfl
  unfold emitSimpleFrameHeader
  have hpos : 5 = ((putU32LE frameMagic ByteArray.empty) ++
      putU8 0xA0 ByteArray.empty).size + 0 := by omega
  rw [hpos]
  rw [getU32LE_append_right' (a := (putU32LE frameMagic ByteArray.empty ++
      putU8 0xA0 ByteArray.empty))
    (b := putU32LE cs.toUInt32 ByteArray.empty) (j := 0)]
  exact getU32LE_putU32LE ByteArray.empty cs.toUInt32

theorem parseFrameHeader_emitSimpleFrameHeader (cs : Nat) (hcs : cs < 2^32) :
    parseFrameHeader (emitSimpleFrameHeader cs) = some
      { headerSize := 9, windowSize := cs, contentSize := some cs,
        singleSegment := true, checksum := false, fcsFlag := 2,
        dictId := 0, didFlag := 0 } := by
  have hcslt : cs < UInt32.size := by simpa [UInt32.size] using hcs
  have hcsto : cs.toUInt32.toNat = cs := by
    rw [Nat.toUInt32, UInt32.toNat_ofNat', Nat.mod_eq_of_lt hcslt]
  have hfcsFlag : ((0xA0 : UInt8) >>> 6).toNat = 2 := by decide
  have hsingle : (((0xA0 : UInt8) >>> 5) &&& 1 == 1) = true := by decide
  have hchecksum : (((0xA0 : UInt8) >>> 2) &&& 1 == 1) = false := by decide
  have hdidFlag : ((0xA0 : UInt8) &&& 3).toNat = 0 := by decide
  unfold parseFrameHeader
  rw [getU32LE_emitSimple_0 cs]
  dsimp only
  rw [ite_eq_right (by decide : ¬ (frameMagic != frameMagic))]
  rw [getU8_emitSimple_4 cs]
  dsimp only
  rw [ite_eq_right (by decide : ¬ ((0xA0 : UInt8) &&& 8 != 0))]
  simp [hfcsFlag, hsingle, hchecksum, hdidFlag, getU32LE_emitSimple_5 cs, hcsto]

private theorem getU8_append_left (a b : Bytes) (i : Nat) (h : i < a.size) :
    getU8 (a ++ b) i = getU8 a i := by
  change getU8? (a ++ b) i = getU8? a i
  exact getU8?_append_left (i := i) (by simpa using h)

private theorem getU32LE_emitSimple_0_append (cs : Nat) (rest : Bytes) :
    getU32LE (emitSimpleFrameHeader cs ++ rest) 0 = some frameMagic := by
  have hsz := emitSimpleFrameHeader_size cs
  rw [getU32LE_append_left (a := emitSimpleFrameHeader cs) (b := rest)
    (i := 0) (by omega)]
  exact getU32LE_emitSimple_0 cs

private theorem getU8_emitSimple_4_append (cs : Nat) (rest : Bytes) :
    getU8 (emitSimpleFrameHeader cs ++ rest) 4 = some 0xA0 := by
  have hsz := emitSimpleFrameHeader_size cs
  rw [getU8_append_left (a := emitSimpleFrameHeader cs) (b := rest)
    (i := 4) (by omega)]
  exact getU8_emitSimple_4 cs

private theorem getU32LE_emitSimple_5_append (cs : Nat) (rest : Bytes) :
    getU32LE (emitSimpleFrameHeader cs ++ rest) 5 = some cs.toUInt32 := by
  have hsz := emitSimpleFrameHeader_size cs
  rw [getU32LE_append_left (a := emitSimpleFrameHeader cs) (b := rest)
    (i := 5) (by omega)]
  exact getU32LE_emitSimple_5 cs

theorem parseFrameHeader_emitSimpleFrameHeader_append
    (cs : Nat) (hcs : cs < 2^32) (rest : Bytes) :
    parseFrameHeader (emitSimpleFrameHeader cs ++ rest) = some
      { headerSize := 9, windowSize := cs, contentSize := some cs,
        singleSegment := true, checksum := false, fcsFlag := 2,
        dictId := 0, didFlag := 0 } := by
  have hcslt : cs < UInt32.size := by simpa [UInt32.size] using hcs
  have hcsto : cs.toUInt32.toNat = cs := by
    rw [Nat.toUInt32, UInt32.toNat_ofNat', Nat.mod_eq_of_lt hcslt]
  have hfcsFlag : ((0xA0 : UInt8) >>> 6).toNat = 2 := by decide
  have hsingle : (((0xA0 : UInt8) >>> 5) &&& 1 == 1) = true := by decide
  have hchecksum : (((0xA0 : UInt8) >>> 2) &&& 1 == 1) = false := by decide
  have hdidFlag : ((0xA0 : UInt8) &&& 3).toNat = 0 := by decide
  unfold parseFrameHeader
  rw [getU32LE_emitSimple_0_append cs rest]
  dsimp only
  rw [ite_eq_right (by decide : ¬ (frameMagic != frameMagic))]
  rw [getU8_emitSimple_4_append cs rest]
  dsimp only
  rw [ite_eq_right (by decide : ¬ ((0xA0 : UInt8) &&& 8 != 0))]
  simp [hfcsFlag, hsingle, hchecksum, hdidFlag,
    getU32LE_emitSimple_5_append cs rest, hcsto]

/-- Block type codes (raw=0, RLE=1, compressed=2, reserved=3 rejected). -/
structure BlockHeader where
  last : Bool
  blockType : Nat
  blockSize : Nat
  deriving Repr, DecidableEq

/-- Parse a 3-byte Zstandard block header at `pos`; reserved type 3 is
    rejected (mirroring the decoder loop). -/
def parseBlockHeader (b : Bytes) (pos : Nat) : Option BlockHeader :=
  match getU8 b pos, getU8 b (pos + 1), getU8 b (pos + 2) with
  | some b0, some b1, some b2 =>
      let w := b0.toNat + 256 * b1.toNat + 65536 * b2.toNat
      let typ := (w / 2) % 4
      if typ == 3 then none
      else some { last := w % 2 == 1, blockType := typ, blockSize := w / 8 }
  | _, _, _ => none

/-- 24-bit little-endian block-header word. -/
def blockHeaderWord (bh : BlockHeader) : Nat :=
  bh.blockSize * 8 + bh.blockType * 2 + (if bh.last then 1 else 0)

/-- Emit a 3-byte block header. -/
def emitBlockHeader (bh : BlockHeader) : Bytes :=
  let w := blockHeaderWord bh
  putU8 (w % 256).toUInt8 ByteArray.empty ++
  (putU8 ((w / 256) % 256).toUInt8 ByteArray.empty ++
   putU8 ((w / 65536) % 256).toUInt8 ByteArray.empty)

private theorem getU8_append_right_off (a b : Bytes) (j : Nat) :
    getU8 (a ++ b) (a.size + j) = getU8 b j := by
  change getU8? (a ++ b) (a.size + j) = getU8? b j
  rw [getU8?_append_right (a := a) (b := b) (i := a.size + j) (by omega)]
  congr 1
  omega

private theorem getU8_putU8_zero (v : UInt8) :
    getU8 (putU8 v ByteArray.empty) 0 = some v := by
  have h := getU8_putU8 ByteArray.empty v
  simpa only [putU8, ByteArray.size_empty] using h

private theorem getU8_putU8_append_zero (v : UInt8) (rest : Bytes) :
    getU8 (putU8 v ByteArray.empty ++ rest) 0 = some v := by
  change getU8? (putU8 v ByteArray.empty ++ rest) 0 = some v
  rw [getU8?_append_left (a := putU8 v ByteArray.empty) (b := rest)
    (i := 0) (by simp only [putU8, ByteArray.size_push, ByteArray.size_empty]; omega)]
  exact getU8_putU8_zero v

private theorem getU8_emitBlock_0 (bh : BlockHeader) :
    getU8 (emitBlockHeader bh) 0 =
      some ((blockHeaderWord bh % 256).toUInt8) := by
  dsimp only [emitBlockHeader]
  exact getU8_putU8_append_zero _
    (putU8 ((blockHeaderWord bh / 256) % 256).toUInt8 ByteArray.empty ++
      putU8 ((blockHeaderWord bh / 65536) % 256).toUInt8 ByteArray.empty)

private theorem getU8_emitBlock_1 (bh : BlockHeader) :
    getU8 (emitBlockHeader bh) 1 =
      some (((blockHeaderWord bh / 256) % 256).toUInt8) := by
  dsimp only [emitBlockHeader]
  have hpre : 1 = (putU8 (blockHeaderWord bh % 256).toUInt8
      ByteArray.empty).size + 0 := by
    simp only [putU8, ByteArray.size_push, ByteArray.size_empty]
  rw [hpre, getU8_append_right_off]
  exact getU8_putU8_append_zero _
    (putU8 ((blockHeaderWord bh / 65536) % 256).toUInt8 ByteArray.empty)

private theorem getU8_emitBlock_2 (bh : BlockHeader) :
    getU8 (emitBlockHeader bh) 2 =
      some (((blockHeaderWord bh / 65536) % 256).toUInt8) := by
  dsimp only [emitBlockHeader]
  have hpre : 2 = (putU8 (blockHeaderWord bh % 256).toUInt8
      ByteArray.empty).size + 1 := by
    simp only [putU8, ByteArray.size_push, ByteArray.size_empty]
  rw [hpre, getU8_append_right_off]
  have hpre2 : 1 = (putU8 ((blockHeaderWord bh / 256) % 256).toUInt8
      ByteArray.empty).size + 0 := by
    simp only [putU8, ByteArray.size_push, ByteArray.size_empty]
  rw [hpre2, getU8_append_right_off]
  exact getU8_putU8_zero _

theorem emitBlockHeader_size (bh : BlockHeader) :
    (emitBlockHeader bh).size = 3 := by
  simp [emitBlockHeader, putU8, ByteArray.size_push]

theorem parseBlockHeader_emitBlockHeader (bh : BlockHeader)
    (htype : bh.blockType < 3) (hsize : bh.blockSize < 2^21) :
    parseBlockHeader (emitBlockHeader bh) 0 = some bh := by
  let L : Nat := if bh.last then 1 else 0
  have hL2 : L < 2 := by
    dsimp only [L]
    split <;> omega
  have hw : blockHeaderWord bh = 8 * bh.blockSize + 2 * bh.blockType + L := by
    dsimp only [blockHeaderWord, L]
    omega
  have hwlt : blockHeaderWord bh < 2^24 := by
    rw [hw]
    omega
  have hT4 : bh.blockType < 4 := by omega
  have hb0 : ((blockHeaderWord bh % 256).toUInt8).toNat =
      blockHeaderWord bh % 256 := by
    have hlt : blockHeaderWord bh % 256 < 256 := by omega
    rw [Nat.toUInt8, UInt8.toNat_ofNat', Nat.mod_eq_of_lt (by omega)]
  have hb1 : (((blockHeaderWord bh / 256) % 256).toUInt8).toNat =
      (blockHeaderWord bh / 256) % 256 := by
    have hlt : (blockHeaderWord bh / 256) % 256 < 256 := by omega
    rw [Nat.toUInt8, UInt8.toNat_ofNat', Nat.mod_eq_of_lt (by omega)]
  have hb2 : (((blockHeaderWord bh / 65536) % 256).toUInt8).toNat =
      (blockHeaderWord bh / 65536) % 256 := by
    have hlt : (blockHeaderWord bh / 65536) % 256 < 256 := by omega
    rw [Nat.toUInt8, UInt8.toNat_ofNat', Nat.mod_eq_of_lt (by omega)]
  have hrecomb : (blockHeaderWord bh % 256) +
      256 * ((blockHeaderWord bh / 256) % 256) +
      65536 * ((blockHeaderWord bh / 65536) % 256) = blockHeaderWord bh := by
    omega
  have htyp : ((blockHeaderWord bh % 256) +
      256 * ((blockHeaderWord bh / 256) % 256) +
      65536 * ((blockHeaderWord bh / 65536) % 256)) / 2 % 4 = bh.blockType := by
    rw [hrecomb, hw]
    omega
  have hlast : (((blockHeaderWord bh % 256) +
      256 * ((blockHeaderWord bh / 256) % 256) +
      65536 * ((blockHeaderWord bh / 65536) % 256)) % 2 == 1) =
      bh.last := by
    rw [hrecomb, hw]
    cases hbl : bh.last <;> simp [L, hbl] <;> omega
  have hsizeEq : (((blockHeaderWord bh % 256) +
      256 * ((blockHeaderWord bh / 256) % 256) +
      65536 * ((blockHeaderWord bh / 65536) % 256)) / 8) = bh.blockSize := by
    rw [hrecomb, hw]
    omega
  have hne : ¬ (bh.blockType == 3) := by
    simp only [beq_iff_eq]
    omega
  unfold parseBlockHeader
  rw [getU8_emitBlock_0 bh, getU8_emitBlock_1 bh, getU8_emitBlock_2 bh]
  dsimp only
  rw [hb0, hb1, hb2, htyp]
  rw [ite_eq_right hne]
  rw [Option.some.injEq]
  cases bh with
  | mk bl bt bs =>
    dsimp only at hlast hsizeEq ⊢
    rw [hlast]
    simp only [hsizeEq]

private theorem parseBlockHeader_at_of_matches (b : Bytes) (pos : Nat)
    (bh : BlockHeader)
    (h0 : getU8 b pos = getU8 (emitBlockHeader bh) 0)
    (h1 : getU8 b (pos + 1) = getU8 (emitBlockHeader bh) 1)
    (h2 : getU8 b (pos + 2) = getU8 (emitBlockHeader bh) 2)
    (htype : bh.blockType < 3) (hsize : bh.blockSize < 2^21) :
    parseBlockHeader b pos = some bh := by
  have hb := parseBlockHeader_emitBlockHeader bh htype hsize
  unfold parseBlockHeader at hb ⊢
  rw [h0, h1, h2]
  exact hb

private theorem parseBlockHeader_appendBlock (pre post : Bytes) (bh : BlockHeader)
    (htype : bh.blockType < 3) (hsize : bh.blockSize < 2^21) :
    parseBlockHeader (pre ++ (emitBlockHeader bh ++ post)) pre.size = some bh := by
  apply parseBlockHeader_at_of_matches
  · have hright := getU8_append_right_off pre
      (emitBlockHeader bh ++ post) 0
    have hleft : getU8 (emitBlockHeader bh ++ post) 0 =
        getU8 (emitBlockHeader bh) 0 := by
      apply getU8_append_left
      rw [emitBlockHeader_size]
      omega
    simpa using hright.trans hleft
  · have hright := getU8_append_right_off pre
      (emitBlockHeader bh ++ post) 1
    have hleft : getU8 (emitBlockHeader bh ++ post) 1 =
        getU8 (emitBlockHeader bh) 1 := by
      apply getU8_append_left
      rw [emitBlockHeader_size]
      omega
    simpa using hright.trans hleft
  · have hright := getU8_append_right_off pre
      (emitBlockHeader bh ++ post) 2
    have hleft : getU8 (emitBlockHeader bh ++ post) 2 =
        getU8 (emitBlockHeader bh) 2 := by
      apply getU8_append_left
      rw [emitBlockHeader_size]
      omega
    simpa using hright.trans hleft
  · exact htype
  · exact hsize

/-- `n` copies of byte `v` as a `ByteArray`. -/
def decodeRleChunk (v : UInt8) (n : Nat) : Bytes :=
  ByteArray.mk (Array.mk (List.replicate n v))

theorem decodeRleChunk_size (v : UInt8) (n : Nat) :
    (decodeRleChunk v n).size = n := by
  change (Array.mk (List.replicate n v)).size = n
  exact Array.size_replicate

/-- Little-endian `n`-byte integer as `Nat`. -/
def getULE (n : Nat) (b : Bytes) (pos : Nat) : Option Nat :=
  match n with
  | 0 => some 0
  | m + 1 => do
      let lo ← getU8 b pos
      let hi ← getULE m b (pos + 1)
      pure (lo.toNat + 256 * hi)

/-- Zstandard literals-section header fields (RFC 8878). -/
structure LiteralsHeader where
  litType : Nat        -- 0 raw, 1 RLE, 2 compressed, 3 treeless
  sizeFormat : Nat     -- 0..3
  regenSize : Nat
  compSize : Nat       -- 0 for raw/RLE literal blocks
  headerSize : Nat
  singleStream : Bool
  deriving Repr, DecidableEq

/-- Parse the literals-section header at `pos` (without validating against the
    block maximum or payload extent). -/
def parseLiteralsHeader (b : Bytes) (pos : Nat) : Option LiteralsHeader :=
  match getU8 b pos with
  | none => none
  | some b0 =>
    let litType := (b0 &&& 3).toNat
    let sizeFormat := ((b0 >>> 2) &&& 3).toNat
    if litType ≤ 1 then
      if sizeFormat == 0 || sizeFormat == 2 then
        some { litType, sizeFormat, regenSize := (b0 >>> 3).toNat,
               compSize := 0, headerSize := 1, singleStream := true }
      else if sizeFormat == 1 then
        match getU8 b (pos + 1) with
        | none => none
        | some b1 =>
            some { litType, sizeFormat,
                   regenSize := (b0 >>> 4).toNat + b1.toNat * 16,
                   compSize := 0, headerSize := 2, singleStream := true }
      else
        match getULE 2 b (pos + 1) with
        | none => none
        | some hi =>
            some { litType, sizeFormat,
                   regenSize := (b0 >>> 4).toNat + hi * 16,
                   compSize := 0, headerSize := 3, singleStream := true }
    else
      match getULE 3 b pos with
      | none => none
      | some lhc24 =>
        if sizeFormat == 0 || sizeFormat == 1 then
          some { litType, sizeFormat,
                 regenSize := (lhc24 / 16) % 1024,
                 compSize := (lhc24 / 16384) % 1024,
                 headerSize := 3, singleStream := sizeFormat == 0 }
        else if sizeFormat == 2 then
          match getULE 4 b pos with
          | none => none
          | some lhc32 =>
              some { litType, sizeFormat,
                     regenSize := (lhc32 / 16) % 16384,
                     compSize := (lhc32 / 262144) % 16384,
                     headerSize := 4, singleStream := false }
        else
          match getULE 5 b pos with
          | none => none
          | some lhc40 =>
              some { litType, sizeFormat,
                     regenSize := (lhc40 / 16) % 262144,
                     compSize := (lhc40 / 4194304) % 262144,
                     headerSize := 5, singleStream := false }

/-- Whether bytes `[start, stop)` encode zero sequences (`00` or `80 00`).
    An absent sequences byte is rejected, matching libzstd. -/
def zeroSeqTail (b : Bytes) (start stop : Nat) : Bool :=
  if start > stop then false else
  let rest := stop - start
  if rest == 1 then getU8 b start == some 0
  else if rest == 2 then
    getU8 b start == some 0x80 && getU8 b (start + 1) == some 0
  else false

/-- Convert decoded symbol values to bytes. -/
def bytesFromSyms (syms : List Nat) : Bytes :=
  ByteArray.mk (Array.mk (syms.map fun n => n.toUInt8))

/-- Decode exactly `count` symbols from one Huffman stream and require the
    stream to be fully consumed. -/
def decodeHufStreamExact (tree : HufTree) (stream : Bytes)
    (count : Nat) : Option Bytes :=
  if count == 0 then some ByteArray.empty
  else
    match decodeHufStream tree stream count with
    | none => none
    | some (syms, remaining) =>
        if remaining == 0 && syms.length == count then
          some (bytesFromSyms syms)
        else none

/-- Decode the four-stream Huffman literal framing: 6-byte little-endian
    sizes for streams 0..2 (stream 3 size is implicit), segment split
    `seg = ceil(regen/4)`, `rest = regen - 3*seg ≤ seg`. -/
def decodeFourHufStreams (tree : HufTree) (streams : Bytes)
    (regenSize : Nat) : Option Bytes :=
  if streams.size < 6 then none else
  let seg := (regenSize + 3) / 4
  if regenSize < 3 * seg then none else
  let rest := regenSize - 3 * seg
  if rest > seg then none else
  match getU16LE streams 0, getU16LE streams 2, getU16LE streams 4 with
  | some s1u, some s2u, some s3u =>
      let s1 := s1u.toNat
      let s2 := s2u.toNat
      let s3 := s3u.toNat
      let totalHdr := 6 + s1 + s2 + s3
      if streams.size < totalHdr then none else
      let s4 := streams.size - totalHdr
      let st0 := streams.extract 6 (6 + s1)
      let st1 := streams.extract (6 + s1) (6 + s1 + s2)
      let st2 := streams.extract (6 + s1 + s2) (6 + s1 + s2 + s3)
      let st3 := streams.extract (6 + s1 + s2 + s3)
        (6 + s1 + s2 + s3 + s4)
      match decodeHufStreamExact tree st0 seg,
            decodeHufStreamExact tree st1 seg,
            decodeHufStreamExact tree st2 seg,
            decodeHufStreamExact tree st3 rest with
      | some d0, some d1, some d2, some d3 =>
          some (d0 ++ d1 ++ d2 ++ d3)
      | _, _, _, _ => none
  | _, _, _ => none

/-- Decode a compressed block whose literals section is raw/RLE or a
    compressed-Huffman section with an embedded tree (zeroth or four streams)
    and whose sequences section is empty/zero.  Treeless literals (`litType 3`)
    and nonzero sequences remain opaque. -/
def decodeCompressedZeroSeq (b : Bytes) (p q blockMax : Nat) : Option Bytes :=
  match parseLiteralsHeader b p with
  | none => none
  | some lh =>
    if lh.regenSize > blockMax then none else
    match lh.litType with
    | 0 =>
        let litStart := p + lh.headerSize
        let litEnd := litStart + lh.regenSize
        if litEnd ≤ q ∧ zeroSeqTail b litEnd q then
          some (b.extract litStart litEnd)
        else none
    | 1 =>
        let litStart := p + lh.headerSize
        if litStart + 1 > q then none else
        match getU8 b litStart with
        | none => none
        | some v =>
          if zeroSeqTail b (litStart + 1) q then
            some (decodeRleChunk v lh.regenSize)
          else none
    | 2 =>
        if !lh.singleStream && lh.regenSize < 6 then none else
        let litStart := p + lh.headerSize
        let litEnd := litStart + lh.compSize
        if litEnd > q ∨ !zeroSeqTail b litEnd q then none else
        let litData := b.extract litStart litEnd
        match parseHufTree litData with
        | none => none
        | some tree =>
            if tree.consumed > litData.size then none else
            let streamData := litData.extract tree.consumed litData.size
            if lh.singleStream then
              match decodeHufStreamExact tree streamData lh.regenSize with
              | none => none
              | some out =>
                  if out.size == lh.regenSize then some out else none
            else
              match decodeFourHufStreams tree streamData lh.regenSize with
              | none => none
              | some out =>
                  if out.size == lh.regenSize then some out else none
    | _ => none

/-- Decode one block payload at `pos` (after its 3-byte header), returning the
    decoded chunk and the next input position.  Raw/RLE blocks and compressed
    blocks with raw/RLE literals plus zero sequences are decoded; Huffman
    literal payloads and nonzero sequences remain opaque. -/
def decodeOneBlock (b : Bytes) (stop pos blockMax : Nat) (bh : BlockHeader) :
    Option (Bytes × Nat) :=
  match bh.blockType with
  | 0 =>
      if pos + 3 + bh.blockSize ≤ stop then
        some (b.extract (pos + 3) (pos + 3 + bh.blockSize),
          pos + 3 + bh.blockSize)
      else none
  | 1 =>
      if pos + 4 ≤ stop then
        match getU8 b (pos + 3) with
        | some v => some (decodeRleChunk v bh.blockSize, pos + 4)
        | none => none
      else none
  | 2 =>
      let q := pos + 3 + bh.blockSize
      if q ≤ stop then
        match decodeCompressedZeroSeq b (pos + 3) q blockMax with
        | none => none
        | some chunk => some (chunk, q)
      else none
  | _ => none

/-- Decode a sequence of raw/RLE blocks from `pos` until a last block is seen;
    rejects trailing bytes, invalid block types, truncated payloads and blocks
    larger than `blockMax`. -/
def decodeBlocksAux (b : Bytes) (stop pos blockMax : Nat) : Nat → Option Bytes
  | 0 => none
  | fuel + 1 =>
      match parseBlockHeader b pos with
      | none => none
      | some bh =>
          if bh.blockSize > blockMax then none
          else
            match decodeOneBlock b stop pos blockMax bh with
            | none => none
            | some (chunk, next) =>
                if bh.last then
                  if next == stop then some chunk else none
                else
                  match decodeBlocksAux b stop next blockMax fuel with
                  | none => none
                  | some rest => some (chunk ++ rest)

/-- Decode a raw/RLE-block Zstandard frame, checking the content size when
    present.  A checksum-flagged frame reserves the final 4 bytes; the XXH64
    checksum value itself remains opaque. -/
def decodeRawRleFrame (b : Bytes) : Option Bytes :=
  match parseFrameHeader b with
  | none => none
  | some h =>
    if h.headerSize > b.size then none else
    let stop := if h.checksum then b.size - 4 else b.size
    if stop < h.headerSize then none else
    let blockMax := min h.windowSize maxBlockSize
    match decodeBlocksAux b stop h.headerSize blockMax (b.size + 1) with
    | none => none
    | some payload =>
      match h.contentSize with
      | some cs => if payload.size == cs then some payload else none
      | none => some payload

/-- Header for a single last raw block covering `payload`. -/
def rawBlockHeader (payload : Bytes) : BlockHeader :=
  { last := true, blockType := 0, blockSize := payload.size }

/-- Header for a single last RLE block of length `n`. -/
def rleBlockHeader (n : Nat) : BlockHeader :=
  { last := true, blockType := 1, blockSize := n }

/-- Canonical simple frame containing one raw block with `payload`. -/
def emitSingleRawFrame (payload : Bytes) : Bytes :=
  emitSimpleFrameHeader payload.size ++
    (emitBlockHeader (rawBlockHeader payload) ++ payload)

/-- Canonical simple frame containing one RLE block repeating `v` `n` times. -/
def emitSingleRleFrame (v : UInt8) (n : Nat) : Bytes :=
  emitSimpleFrameHeader n ++
    (emitBlockHeader (rleBlockHeader n) ++ putU8 v ByteArray.empty)

private theorem emitSingleRawFrame_size (payload : Bytes) :
    (emitSingleRawFrame payload).size = 12 + payload.size := by
  simp [emitSingleRawFrame, ByteArray.size_append, emitSimpleFrameHeader_size,
    emitBlockHeader_size, rawBlockHeader]
  omega

private theorem emitSingleRleFrame_size (v : UInt8) (n : Nat) :
    (emitSingleRleFrame v n).size = 13 := by
  simp [emitSingleRleFrame, ByteArray.size_append, emitSimpleFrameHeader_size,
    emitBlockHeader_size, rleBlockHeader, putU8, ByteArray.size_push,
    ByteArray.size_empty]

theorem decodeRawRleFrame_emitSingleRaw (payload : Bytes)
    (hsize : payload.size < maxBlockSize) :
    decodeRawRleFrame (emitSingleRawFrame payload) = some payload := by
  have hsizeK : payload.size < 131072 := by simpa [maxBlockSize] using hsize
  have hsize21 : payload.size < 2^21 := by omega
  let hdr := emitSimpleFrameHeader payload.size
  let blk := emitBlockHeader (rawBlockHeader payload)
  let frame := hdr ++ (blk ++ payload)
  have hhdr_size : hdr.size = 9 := emitSimpleFrameHeader_size _
  have hblk_size : blk.size = 3 := emitBlockHeader_size _
  have hframe_size : frame.size = 12 + payload.size := by
    simp [frame, hdr, blk, ByteArray.size_append, emitSimpleFrameHeader_size,
      emitBlockHeader_size]
    omega
  have hhdr : parseFrameHeader frame = some
      { headerSize := 9, windowSize := payload.size,
        contentSize := some payload.size, singleSegment := true,
        checksum := false, fcsFlag := 2, dictId := 0, didFlag := 0 } := by
    have hcs : payload.size < 2^32 := by omega
    have h := parseFrameHeader_emitSimpleFrameHeader_append payload.size hcs
      (blk ++ payload)
    simpa [frame, hdr] using h
  have hblock : parseBlockHeader frame 9 = some (rawBlockHeader payload) := by
    have h := parseBlockHeader_appendBlock hdr payload (rawBlockHeader payload)
      (by simp [rawBlockHeader])
      (by simpa [rawBlockHeader] using hsize21)
    simpa [frame, hdr, hhdr_size] using h
  have hframe_ge : 9 ≤ frame.size := by omega
  have hblockMax : min payload.size maxBlockSize = payload.size := by
    exact Nat.min_eq_left (by omega : payload.size ≤ maxBlockSize)
  have hextract : frame.extract (9 + 3) (9 + 3 + payload.size) = payload := by
    have hassoc : frame = (hdr ++ blk) ++ payload := by
      dsimp [frame]
      rw [ByteArray.append_assoc]
    rw [hassoc]
    apply ByteArray.extract_append_eq_right
    · rw [ByteArray.size_append, hhdr_size, hblk_size]
    · rw [ByteArray.size_append, hhdr_size, hblk_size]
  have hdec : decodeBlocksAux frame frame.size 9 payload.size
      (frame.size + 1) = some payload := by
    rw [decodeBlocksAux]
    simp only [hblock]
    simp only [rawBlockHeader]
    have hle : 9 + 3 + payload.size ≤ frame.size := by omega
    have hne : ¬ (payload.size > payload.size) := by omega
    simp only [decodeOneBlock, hle, hne, ite_false, ite_true]
    have hnext : 9 + 3 + payload.size = frame.size := by omega
    rw [hextract]
    simp [hnext]
  change decodeRawRleFrame frame = some payload
  unfold decodeRawRleFrame
  rw [hhdr]
  dsimp only
  rw [ite_eq_right (by omega : ¬ (9 > frame.size))]
  rw [ite_eq_right (by decide : ¬ (false = true))]
  rw [ite_eq_right (by omega : ¬ (frame.size < 9))]
  rw [hblockMax, hdec]
  simp

theorem decodeRawRleFrame_emitSingleRle (v : UInt8) (n : Nat)
    (hsize : n < maxBlockSize) :
    decodeRawRleFrame (emitSingleRleFrame v n) = some (decodeRleChunk v n) := by
  have hsizeK : n < 131072 := by simpa [maxBlockSize] using hsize
  have hsize21 : n < 2^21 := by omega
  let hdr := emitSimpleFrameHeader n
  let blk := emitBlockHeader (rleBlockHeader n)
  let byt := putU8 v ByteArray.empty
  let frame := hdr ++ (blk ++ byt)
  have hhdr_size : hdr.size = 9 := emitSimpleFrameHeader_size n
  have hblk_size : blk.size = 3 := emitBlockHeader_size _
  have hbyt_size : byt.size = 1 := by
    simp [byt, putU8, ByteArray.size_push, ByteArray.size_empty]
  have hframe_size : frame.size = 13 := by
    simp [frame, ByteArray.size_append, hhdr_size, hblk_size, hbyt_size]
  have hhdr : parseFrameHeader frame = some
      { headerSize := 9, windowSize := n, contentSize := some n,
        singleSegment := true, checksum := false, fcsFlag := 2,
        dictId := 0, didFlag := 0 } := by
    have hcs : n < 2^32 := by omega
    have h := parseFrameHeader_emitSimpleFrameHeader_append n hcs (blk ++ byt)
    simpa [frame, hdr] using h
  have hblock : parseBlockHeader frame 9 = some (rleBlockHeader n) := by
    have h := parseBlockHeader_appendBlock hdr byt (rleBlockHeader n)
      (by simp [rleBlockHeader])
      (by simpa [rleBlockHeader] using hsize21)
    simpa [frame, hdr, hhdr_size] using h
  have hframe_ge : 9 ≤ frame.size := by omega
  have hblockMax : min n maxBlockSize = n :=
    Nat.min_eq_left (by omega : n ≤ maxBlockSize)
  have hgetv : getU8 frame (9 + 3) = some v := by
    have hright := getU8_append_right_off hdr (blk ++ byt) 3
    have h9 : hdr.size = 9 := hhdr_size
    have htarget : getU8 frame (9 + 3) = getU8 (blk ++ byt) 3 := by
      simpa [frame, h9] using hright
    rw [htarget]
    have hright2 := getU8_append_right_off blk byt 0
    have hblk3 : blk.size = 3 := hblk_size
    have hbt : getU8 (blk ++ byt) 3 = getU8 byt 0 := by
      simpa [hblk3] using hright2
    rw [hbt]
    exact getU8_putU8_zero v
  have hdec : decodeBlocksAux frame frame.size 9 n
      (frame.size + 1) = some (decodeRleChunk v n) := by
    rw [decodeBlocksAux]
    simp only [hblock]
    simp only [rleBlockHeader]
    have hle : 9 + 4 ≤ frame.size := by omega
    have hne : ¬ (n > n) := by omega
    simp only [decodeOneBlock, hle, hne, ite_false, ite_true]
    have hpos : 9 + 3 = 12 := by omega
    rw [hpos] at hgetv ⊢
    rw [hgetv]
    simp [hframe_size]
  change decodeRawRleFrame frame = some (decodeRleChunk v n)
  unfold decodeRawRleFrame
  rw [hhdr]
  dsimp only
  rw [ite_eq_right (by omega : ¬ (9 > frame.size))]
  rw [ite_eq_right (by decide : ¬ (false = true))]
  rw [ite_eq_right (by omega : ¬ (frame.size < 9))]
  rw [hblockMax, hdec]
  dsimp only
  rw [decodeRleChunk_size]
  simp

/-- Emit a 1-byte-header raw literals section (`payload.size < 32`) followed
    by the zero-sequence byte `00`. -/
def emitRawLitSection (payload : Bytes) (_hsize : payload.size < 32) : Bytes :=
  putU8 ((payload.size <<< 3).toUInt8) ByteArray.empty ++
    (payload ++ putU8 0 ByteArray.empty)

theorem emitRawLitSection_size (payload : Bytes) (hsize : payload.size < 32) :
    (emitRawLitSection payload hsize).size = payload.size + 2 := by
  simp [emitRawLitSection, putU8, ByteArray.size_append, ByteArray.size_push,
    ByteArray.size_empty]
  omega

private theorem rawLitHdr_bits (n : Nat) (h : n < 32) :
    let hdr := (n <<< 3).toUInt8
    (hdr &&& 3).toNat = 0 ∧
    ((hdr >>> 2) &&& 3).toNat = (n % 2) * 2 ∧
    (hdr >>> 3).toNat = n := by
  dsimp only
  interval_cases n <;> decide

theorem decodeCompressedZeroSeq_rawLit (payload : Bytes)
    (hsize : payload.size < 32) :
    let lit := emitRawLitSection payload hsize
    decodeCompressedZeroSeq lit 0 lit.size lit.size = some payload := by
  intro lit
  have hsize_lit : lit.size = payload.size + 2 :=
    emitRawLitSection_size payload hsize
  have hhdr : getU8 lit 0 = some ((payload.size <<< 3).toUInt8) := by
    unfold lit emitRawLitSection
    exact getU8_putU8_append_zero _ (payload ++ putU8 0 ByteArray.empty)
  have hbits := rawLitHdr_bits payload.size hsize
  have hA : (putU8 ((payload.size <<< 3).toUInt8) ByteArray.empty).size = 1 := by
    simp [putU8, ByteArray.size_push, ByteArray.size_empty]
  have hlast : getU8 lit (1 + payload.size) = some 0 := by
    unfold lit emitRawLitSection
    have hpos : 1 + payload.size =
        (putU8 ((payload.size <<< 3).toUInt8) ByteArray.empty).size + payload.size := by
      rw [hA]
    rw [hpos, getU8_append_right_off]
    have hpos2 : payload.size = payload.size + 0 := by omega
    rw [hpos2, getU8_append_right_off]
    exact getU8_putU8_zero 0
  have hextract : lit.extract (0 + 1) (0 + 1 + payload.size) = payload := by
    unfold lit emitRawLitSection
    have hend : 0 + 1 + payload.size =
        (putU8 ((payload.size <<< 3).toUInt8) ByteArray.empty).size + payload.size := by
      rw [hA]
    have hstart0 : 0 + 1 =
        (putU8 ((payload.size <<< 3).toUInt8) ByteArray.empty).size + 0 := by
      rw [hA]
    rw [hend, hstart0]
    rw [ByteArray.extract_append_size_add (i := 0) (j := payload.size)]
    exact ByteArray.extract_append_eq_left (a := payload)
      (b := putU8 0 ByteArray.empty) rfl
  unfold decodeCompressedZeroSeq parseLiteralsHeader
  rw [hhdr]
  dsimp only
  rw [hbits.1]
  simp only [Nat.zero_le, ite_true]
  have hmod : payload.size % 2 = 0 ∨ payload.size % 2 = 1 := by omega
  have honebyte :
      (((((payload.size <<< 3).toUInt8 >>> 2) &&& 3).toNat == 0 ||
        (((payload.size <<< 3).toUInt8 >>> 2) &&& 3).toNat == 2) = true) := by
    rw [hbits.2.1]
    rcases hmod with hm | hm <;> simp [hm]
  simp only [honebyte, ite_true]
  rw [hbits.2.2]
  have hnotgt : ¬ payload.size > lit.size := by
    rw [hsize_lit]; omega
  have hle : 0 + 1 + payload.size ≤ lit.size := by
    rw [hsize_lit]; omega
  have htail : zeroSeqTail lit (0 + 1 + payload.size) lit.size = true := by
    unfold zeroSeqTail
    have hnot : ¬ (0 + 1 + payload.size) > lit.size := by omega
    rw [ite_eq_right hnot]
    have hstart_eq : 0 + 1 + payload.size = 1 + payload.size := by omega
    rw [hstart_eq]
    have hrest : lit.size - (1 + payload.size) = 1 := by
      rw [hsize_lit]; omega
    dsimp only
    rw [hrest]
    simp only [beq_self_eq_true, ite_true]
    rw [hlast]
    rfl
  simp [hnotgt, hle, htail, hextract]
end Exr.ZstdPayload
