/-
  TinyEXR - verified JPEG XL codestream container extraction.

  Models the ISO BMFF wrapper supported by `deps/nanojpxl` (`nj_open_stream`,
  `nj_join_stream`): a bare codestream (`ff 0a` signature) is accepted as-is;
  a container with the 12-byte JPEG XL signature is scanned for `jxlc` / `jxlp`
  boxes whose payloads are concatenated (the first 4 bytes of each `jxlp` box
  are its index and are skipped).  Other boxes are ignored.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes
import Mathlib.Tactic

namespace Exr.JxlCodestream

open Exr

/-- 12-byte ISO BMFF JPEG XL container signature. -/
def containerSignature : Bytes :=
  ByteArray.mk #[0, 0, 0, 0x0c, 0x4a, 0x58, 0x4c, 0x20, 0x0d, 0x0a, 0x87, 0x0a]

theorem containerSignature_size : containerSignature.size = 12 := by
  decide

/-- Big-endian 32-bit read. -/
def getU32BE (b : Bytes) (i : Nat) : Option UInt32 :=
  match getU8 b i, getU8 b (i + 1), getU8 b (i + 2), getU8 b (i + 3) with
  | some a, some c, some d, some e =>
      some ((a.toUInt32 <<< 24) ||| (c.toUInt32 <<< 16) |||
            (d.toUInt32 <<< 8) ||| e.toUInt32)
  | _, _, _, _ => none

/-- Big-endian 64-bit size represented as a `Nat` (C `uint64_t`). -/
def getU64BENat (b : Bytes) (i : Nat) : Option Nat := do
  let b0 ← getU8 b i
  let b1 ← getU8 b (i + 1)
  let b2 ← getU8 b (i + 2)
  let b3 ← getU8 b (i + 3)
  let b4 ← getU8 b (i + 4)
  let b5 ← getU8 b (i + 5)
  let b6 ← getU8 b (i + 6)
  let b7 ← getU8 b (i + 7)
  pure (b0.toNat * 2^56 + b1.toNat * 2^48 + b2.toNat * 2^40 +
        b3.toNat * 2^32 + b4.toNat * 2^24 + b5.toNat * 2^16 +
        b6.toNat * 2^8 + b7.toNat)

/-- Whether the 12-byte container signature is present at offset 0. -/
def hasSignature (b : Bytes) : Bool :=
  12 ≤ b.size && b.extract 0 12 == containerSignature

def boxJxlc : UInt32 := 0x6a786c63
def boxJxlp : UInt32 := 0x6a786c70

private def finish (acc : Bytes) (boxes : Nat) : Option Bytes :=
  if boxes == 0 then none else some acc

/-- Walk container boxes from `pos`, accumulating `jxlc`/`jxlp` payloads.
    `fuel = b.size + 1` is always sufficient since every box advances by at
    least 8 bytes. -/
def walkBoxes (b : Bytes) (pos : Nat) (acc : Bytes) (boxes : Nat) :
    Nat → Option Bytes
  | 0 => finish acc boxes
  | fuel + 1 =>
      if pos + 8 ≤ b.size then
        match getU32BE b pos with
        | none => finish acc boxes
        | some size32 =>
          match getU32BE b (pos + 4) with
          | none => finish acc boxes
          | some typ =>
            let size0 : Nat := size32.toNat
            if size0 == 1 then
              if pos + 16 ≤ b.size then
                match getU64BENat b (pos + 8) with
                | none => finish acc boxes
                | some size64 =>
                  let hdr := 16
                  let size := if size64 < hdr then none else some size64
                  match size with
                  | none => none
                  | some sz =>
                    let sz := if sz > b.size - pos then b.size - pos else sz
                    if typ == boxJxlc then
                      let n := sz - hdr
                      walkBoxes b (pos + sz) (acc ++ b.extract (pos + hdr)
                        (pos + hdr + n)) (boxes + 1) fuel
                    else if typ == boxJxlp then
                      if sz < hdr + 4 then none else
                      let n := sz - hdr - 4
                      walkBoxes b (pos + sz) (acc ++ b.extract (pos + hdr + 4)
                        (pos + hdr + 4 + n)) (boxes + 1) fuel
                    else walkBoxes b (pos + sz) acc boxes fuel
              else finish acc boxes
            else if size0 == 0 then
              let sz := b.size - pos
              let hdr := 8
              if typ == boxJxlc then
                let n := sz - hdr
                walkBoxes b (pos + sz) (acc ++ b.extract (pos + hdr)
                  (pos + hdr + n)) (boxes + 1) fuel
              else if typ == boxJxlp then
                if sz < hdr + 4 then none else
                let n := sz - hdr - 4
                walkBoxes b (pos + sz) (acc ++ b.extract (pos + hdr + 4)
                  (pos + hdr + 4 + n)) (boxes + 1) fuel
              else walkBoxes b (pos + sz) acc boxes fuel
            else
              let hdr := 8
              if size0 < hdr then none else
              let sz := if size0 > b.size - pos then b.size - pos else size0
              if typ == boxJxlc then
                let n := sz - hdr
                walkBoxes b (pos + sz) (acc ++ b.extract (pos + hdr)
                  (pos + hdr + n)) (boxes + 1) fuel
              else if typ == boxJxlp then
                if sz < hdr + 4 then none else
                let n := sz - hdr - 4
                walkBoxes b (pos + sz) (acc ++ b.extract (pos + hdr + 4)
                  (pos + hdr + 4 + n)) (boxes + 1) fuel
              else walkBoxes b (pos + sz) acc boxes fuel
      else finish acc boxes

/-- Extract the concatenated JPEG XL codestream payload from a bare codestream
    or ISO BMFF container (`jxlc`/`jxlp` boxes). -/
def extractCodestream (b : Bytes) : Option Bytes :=
  if 2 ≤ b.size && getU8 b 0 == some 0xFF && getU8 b 1 == some 0x0A then
    some b
  else if hasSignature b then
    walkBoxes b 12 ByteArray.empty 0 (b.size + 1)
  else none

theorem extractCodestream_bare (b : Bytes)
    (hs0 : getU8 b 0 = some 0xFF) (hs1 : getU8 b 1 = some 0x0A) :
    extractCodestream b = some b := by
  have hlt0 : 0 < b.size := getU8?_isSome_lt (b := b) (i := 0) (v := 0xFF) hs0
  have hlt1 : 1 < b.size := getU8?_isSome_lt (b := b) (i := 1) (v := 0x0A) hs1
  have hge : 2 ≤ b.size := by omega
  simp [extractCodestream, hge, hs0, hs1]

/-- One byte as a standalone array. -/
private def oneByte (v : UInt8) : Bytes := putU8 v ByteArray.empty

/-- Emit a big-endian 32-bit value onto `acc`. -/
def putU32BE (v : UInt32) (acc : Bytes) : Bytes :=
  acc ++ (oneByte ((v >>> 24) &&& 0xff).toUInt8 ++
    (oneByte ((v >>> 16) &&& 0xff).toUInt8 ++
      (oneByte ((v >>> 8) &&& 0xff).toUInt8 ++
        oneByte (v &&& 0xff).toUInt8)))

theorem putU32BE_size (v : UInt32) (acc : Bytes) :
    (putU32BE v acc).size = acc.size + 4 := by
  simp [putU32BE, oneByte, putU8, ByteArray.size_push, ByteArray.size_append]

private theorem getU8_append_left_local {a b : Bytes} {i : Nat} (h : i < a.size) :
    getU8 (a ++ b) i = getU8 a i := by
  change getU8? (a ++ b) i = getU8? a i
  exact getU8?_append_left (i := i) (by simpa using h)

private theorem getU8_append_right_off (a b : Bytes) (j : Nat) :
    getU8 (a ++ b) (a.size + j) = getU8 b j := by
  change getU8? (a ++ b) (a.size + j) = getU8? b j
  rw [getU8?_append_right']

private theorem getU8_append_right_start (a b : Bytes) :
    getU8 (a ++ b) a.size = getU8 b 0 := by
  simpa using getU8_append_right_off a b 0

private theorem getU8_oneByte_zero (v : UInt8) :
    getU8 (oneByte v) 0 = some v := by
  have h := getU8_putU8 ByteArray.empty v
  simpa [oneByte, putU8, ByteArray.size_empty] using h

private theorem getU8_putU32BE_0 (v : UInt32) (acc : Bytes) :
    getU8 (putU32BE v acc) acc.size =
      some ((v >>> 24) &&& 0xff).toUInt8 := by
  unfold putU32BE
  rw [getU8_append_right_start acc]
  unfold oneByte
  rw [getU8_append_left_local (by simp [putU8, ByteArray.size_push])]
  exact getU8_oneByte_zero _

private theorem getU8_putU32BE_1 (v : UInt32) (acc : Bytes) :
    getU8 (putU32BE v acc) (acc.size + 1) =
      some ((v >>> 16) &&& 0xff).toUInt8 := by
  unfold putU32BE
  rw [getU8_append_right_off acc]
  have hpos : 1 = (oneByte ((v >>> 24) &&& 0xff).toUInt8).size + 0 := by
    simp [oneByte, putU8, ByteArray.size_push]
  rw [hpos, getU8_append_right_off]
  unfold oneByte
  rw [getU8_append_left_local (by simp [putU8, ByteArray.size_push])]
  exact getU8_oneByte_zero _

private theorem getU8_putU32BE_2 (v : UInt32) (acc : Bytes) :
    getU8 (putU32BE v acc) (acc.size + 2) =
      some ((v >>> 8) &&& 0xff).toUInt8 := by
  unfold putU32BE
  rw [getU8_append_right_off acc]
  have hpos : 2 = (oneByte ((v >>> 24) &&& 0xff).toUInt8).size + 1 := by
    simp [oneByte, putU8, ByteArray.size_push]
  rw [hpos, getU8_append_right_off]
  have hpos2 : 1 = (oneByte ((v >>> 16) &&& 0xff).toUInt8).size + 0 := by
    simp [oneByte, putU8, ByteArray.size_push]
  rw [hpos2, getU8_append_right_off]
  unfold oneByte
  rw [getU8_append_left_local (by simp [putU8, ByteArray.size_push])]
  exact getU8_oneByte_zero _

private theorem getU8_putU32BE_3 (v : UInt32) (acc : Bytes) :
    getU8 (putU32BE v acc) (acc.size + 3) =
      some (v &&& 0xff).toUInt8 := by
  unfold putU32BE
  rw [getU8_append_right_off acc]
  have hpos : 3 = (oneByte ((v >>> 24) &&& 0xff).toUInt8).size + 2 := by
    simp [oneByte, putU8, ByteArray.size_push]
  rw [hpos, getU8_append_right_off]
  have hpos2 : 2 = (oneByte ((v >>> 16) &&& 0xff).toUInt8).size + 1 := by
    simp [oneByte, putU8, ByteArray.size_push]
  rw [hpos2, getU8_append_right_off]
  have hpos3 : 1 = (oneByte ((v >>> 8) &&& 0xff).toUInt8).size + 0 := by
    simp [oneByte, putU8, ByteArray.size_push]
  rw [hpos3, getU8_append_right_off]
  exact getU8_oneByte_zero _

private theorem getU32BE_putU32BE (v : UInt32) (acc : Bytes) :
    getU32BE (putU32BE v acc) acc.size = some v := by
  have h0 := getU8_putU32BE_0 v acc
  have h1 := getU8_putU32BE_1 v acc
  have h2 := getU8_putU32BE_2 v acc
  have h3 := getU8_putU32BE_3 v acc
  unfold getU32BE
  rw [h0, h1, h2, h3]
  dsimp only
  congr 1
  simp only [UInt32.toUInt32_toUInt8]
  bv_decide

private theorem getU32BE_append_left {a b : Bytes} {i : Nat} (h : i + 4 ≤ a.size) :
    getU32BE (a ++ b) i = getU32BE a i := by
  unfold getU32BE
  have h0 : getU8 (a ++ b) i = getU8 a i :=
    getU8_append_left_local (by omega)
  have h1 : getU8 (a ++ b) (i + 1) = getU8 a (i + 1) :=
    getU8_append_left_local (by omega)
  have h2 : getU8 (a ++ b) (i + 2) = getU8 a (i + 2) :=
    getU8_append_left_local (by omega)
  have h3 : getU8 (a ++ b) (i + 3) = getU8 a (i + 3) :=
    getU8_append_left_local (by omega)
  simp only [h0, h1, h2, h3]

private theorem getU32BE_append_right_off (a b : Bytes) (j : Nat) :
    getU32BE (a ++ b) (a.size + j) = getU32BE b j := by
  unfold getU32BE
  have e0 : getU8 (a ++ b) (a.size + j) = getU8 b j := by
    change getU8? (a ++ b) (a.size + j) = getU8? b j
    rw [getU8?_append_right' (a := a) (b := b) (k := j)]
  have e1 : getU8 (a ++ b) (a.size + j + 1) = getU8 b (j + 1) := by
    rw [show a.size + j + 1 = a.size + (j + 1) by omega]
    change getU8? (a ++ b) (a.size + (j + 1)) = getU8? b (j + 1)
    rw [getU8?_append_right' (a := a) (b := b) (k := j + 1)]
  have e2 : getU8 (a ++ b) (a.size + j + 2) = getU8 b (j + 2) := by
    rw [show a.size + j + 2 = a.size + (j + 2) by omega]
    change getU8? (a ++ b) (a.size + (j + 2)) = getU8? b (j + 2)
    rw [getU8?_append_right' (a := a) (b := b) (k := j + 2)]
  have e3 : getU8 (a ++ b) (a.size + j + 3) = getU8 b (j + 3) := by
    rw [show a.size + j + 3 = a.size + (j + 3) by omega]
    change getU8? (a ++ b) (a.size + (j + 3)) = getU8? b (j + 3)
    rw [getU8?_append_right' (a := a) (b := b) (k := j + 3)]
  rw [e0, e1, e2, e3]

/-- Emit a standard 32-bit-size ISO BMFF box (8-byte header + payload). -/
def emitBox (typ : UInt32) (payload : Bytes) : Bytes :=
  (putU32BE (payload.size + 8).toUInt32 ByteArray.empty ++
   putU32BE typ ByteArray.empty) ++ payload

theorem emitBox_size (typ : UInt32) (payload : Bytes) :
    (emitBox typ payload).size = payload.size + 8 := by
  simp [emitBox, putU32BE_size, ByteArray.size_append]
  omega

def emitJxlcContainer (payload : Bytes) : Bytes :=
  containerSignature ++ emitBox boxJxlc payload

def emitJxlpContainer (index : UInt32) (payload : Bytes) : Bytes :=
  containerSignature ++
    emitBox boxJxlp (putU32BE index ByteArray.empty ++ payload)

private theorem walkBoxes_out_of_bounds (b : Bytes) (pos : Nat)
    (acc : Bytes) (boxes fuel : Nat) (h : b.size < pos + 8) :
    walkBoxes b pos acc boxes fuel = finish acc boxes := by
  cases fuel with
  | zero => rfl
  | succ f =>
      rw [walkBoxes]
      have hnot : ¬ pos + 8 ≤ b.size := by omega
      simp [hnot]

private theorem emitBox_getU32BE_0 (typ : UInt32) (payload : Bytes)
    (_hsz : payload.size + 8 < 2^32) :
    getU32BE (emitBox typ payload) 0 = some (payload.size + 8).toUInt32 := by
  unfold emitBox
  have hA : (putU32BE (payload.size + 8).toUInt32 ByteArray.empty).size = 4 := by
    have := putU32BE_size (payload.size + 8).toUInt32 ByteArray.empty
    simpa using this
  have hAB : (putU32BE (payload.size + 8).toUInt32 ByteArray.empty ++
      putU32BE typ ByteArray.empty).size = 8 := by
    rw [ByteArray.size_append, hA]
    have hB := putU32BE_size typ ByteArray.empty
    simp only [ByteArray.size_empty] at hB
    rw [hB]
  rw [getU32BE_append_left (a := (putU32BE (payload.size + 8).toUInt32
      ByteArray.empty ++ putU32BE typ ByteArray.empty))
    (b := payload) (i := 0) (by omega)]
  rw [getU32BE_append_left (a := putU32BE (payload.size + 8).toUInt32
      ByteArray.empty) (b := putU32BE typ ByteArray.empty) (i := 0)
    (by omega)]
  have h := getU32BE_putU32BE (payload.size + 8).toUInt32 ByteArray.empty
  simpa using h

private theorem emitBox_getU32BE_4 (typ : UInt32) (payload : Bytes) :
    getU32BE (emitBox typ payload) 4 = some typ := by
  unfold emitBox
  have hA : (putU32BE (payload.size + 8).toUInt32 ByteArray.empty).size = 4 := by
    have := putU32BE_size (payload.size + 8).toUInt32 ByteArray.empty
    simpa using this
  have hAB : (putU32BE (payload.size + 8).toUInt32 ByteArray.empty ++
      putU32BE typ ByteArray.empty).size = 8 := by
    rw [ByteArray.size_append, hA]
    have hB := putU32BE_size typ ByteArray.empty
    simp only [ByteArray.size_empty] at hB
    rw [hB]
  rw [getU32BE_append_left (a := (putU32BE (payload.size + 8).toUInt32
      ByteArray.empty ++ putU32BE typ ByteArray.empty))
    (b := payload) (i := 4) (by omega)]
  have hpos : 4 = (putU32BE (payload.size + 8).toUInt32 ByteArray.empty).size + 0 := by
    omega
  rw [hpos, getU32BE_append_right_off]
  have h := getU32BE_putU32BE typ ByteArray.empty
  simpa using h

theorem emitJxlcContainer_size (payload : Bytes) :
    (emitJxlcContainer payload).size = payload.size + 20 := by
  simp [emitJxlcContainer, containerSignature_size, emitBox_size,
    ByteArray.size_append]
  omega

theorem hasSignature_append (rest : Bytes) :
    hasSignature (containerSignature ++ rest) = true := by
  unfold hasSignature
  have hsize : containerSignature.size = 12 := containerSignature_size
  have hle : 12 ≤ (containerSignature ++ rest).size := by
    rw [ByteArray.size_append, hsize]
    omega
  simp only [hle, decide_true, Bool.true_and]
  have hextract : (containerSignature ++ rest).extract 0 12 = containerSignature := by
    have h : (12 : Nat) = containerSignature.size := hsize.symm
    rw [h]
    exact ByteArray.extract_append_eq_left (a := containerSignature) (b := rest)
      (i := containerSignature.size) rfl
  rw [hextract]
  rfl

theorem extractCodestream_emitJxlcContainer (payload : Bytes)
    (hsz : payload.size + 8 < 2^32) :
    extractCodestream (emitJxlcContainer payload) = some payload := by
  let frame := emitJxlcContainer payload
  have hframe_size : frame.size = payload.size + 20 := by
    simpa [frame] using emitJxlcContainer_size payload
  have hsig : hasSignature frame = true := by
    dsimp [frame, emitJxlcContainer]
    exact hasSignature_append _
  have hbyte0 : getU8 frame 0 = some 0 := by
    dsimp [frame, emitJxlcContainer]
    rw [getU8_append_left_local (a := containerSignature)
      (b := emitBox boxJxlc payload) (i := 0) (by rw [containerSignature_size]; omega)]
    decide
  have hbare : ¬ (2 ≤ frame.size && getU8 frame 0 == some 0xFF &&
      getU8 frame 1 == some 0x0A) := by
    intro h
    rw [hbyte0] at h
    simp at h
  have h0 : getU32BE frame 12 = some (payload.size + 8).toUInt32 := by
    dsimp [frame, emitJxlcContainer]
    have hbox := emitBox_getU32BE_0 boxJxlc payload hsz
    have hpos : 12 = containerSignature.size + 0 := by
      rw [containerSignature_size]
    rw [hpos, getU32BE_append_right_off]
    exact hbox
  have h4 : getU32BE frame 16 = some boxJxlc := by
    dsimp [frame, emitJxlcContainer]
    have hbox := emitBox_getU32BE_4 boxJxlc payload
    have hpos : 16 = containerSignature.size + 4 := by
      rw [containerSignature_size]
    rw [hpos, getU32BE_append_right_off]
    exact hbox
  have hsize0 : ((payload.size + 8).toUInt32).toNat = payload.size + 8 := by
    have hlt : payload.size + 8 < UInt32.size := by simpa [UInt32.size] using hsz
    rw [Nat.toUInt32, UInt32.toNat_ofNat', Nat.mod_eq_of_lt hlt]
  have hpayload_extract : frame.extract (12 + 8) (12 + 8 + payload.size) = payload := by
    have hframe_eq : frame = (containerSignature ++
        (putU32BE (payload.size + 8).toUInt32 ByteArray.empty ++
          putU32BE boxJxlc ByteArray.empty)) ++ payload := by
      dsimp [frame, emitJxlcContainer, emitBox]
      simp only [ByteArray.append_assoc]
    rw [hframe_eq]
    have hprefix : (containerSignature ++
        (putU32BE (payload.size + 8).toUInt32 ByteArray.empty ++
          putU32BE boxJxlc ByteArray.empty)).size = 20 := by
      simp [containerSignature_size, putU32BE_size, ByteArray.size_append]
    apply ByteArray.extract_append_eq_right
    · rw [hprefix]
    · rw [hprefix]
  unfold extractCodestream
  rw [ite_eq_right hbare]
  rw [hsig]
  simp only [ite_true]
  change walkBoxes frame 12 ByteArray.empty 0 (frame.size + 1) = some payload
  rw [walkBoxes]
  have hle : 12 + 8 ≤ frame.size := by omega
  rw [ite_eq_left hle]
  rw [h0]
  dsimp only
  have hidx4 : 12 + 4 = 16 := by omega
  rw [hidx4, h4]
  dsimp only
  rw [hsize0]
  have hbeq1 : ((payload.size + 8) == 1) = false := by
    rw [beq_eq_false_iff_ne]; omega
  have hbeq0 : ((payload.size + 8) == 0) = false := by
    rw [beq_eq_false_iff_ne]; omega
  have hnotlt8 : ¬ (payload.size + 8 < 8) := by omega
  have hnotgt : ¬ (payload.size + 8 > frame.size - 12) := by omega
  have hsub : (payload.size + 8) - 8 = payload.size := by omega
  have h12sz : 12 + (payload.size + 8) = frame.size := by omega
  have hout := walkBoxes_out_of_bounds frame frame.size payload 1 frame.size (by omega)
  simp [hbeq1, hbeq0, hnotlt8, hnotgt,
    hsub, h12sz, hpayload_extract, hout, finish]

end Exr.JxlCodestream
