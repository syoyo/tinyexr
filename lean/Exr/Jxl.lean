/-
  TinyEXR - lossless JPEG XL EXR chunk framing (exr_jxl.c).

  Normal chunks (versions 1 and 2) start with a little-endian TJXL magic and
  version, followed by one length-prefixed JPEG XL stream per image-row slice:
    version 2: UINT -> uint16 planes, HALF -> float16, FLOAT -> float32
    version 1: every channel -> uint16; FLOAT splits into high/low planes
  Streams are cut every max(1, 2^22 / width) rows. Lossy colour chunks
  (version 3) and the JPEG XL codestream payload are outside this model.

  The mantissa trimming (`jx_round`) is modelled bit-for-bit; rounding never
  changes the sign bit or special-value bit patterns.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes
import Mathlib.Tactic

namespace Exr.Jxl

def magic : UInt32 := 0x4C584A54 -- "TJXL" little-endian

def emitHeader (version : UInt32) : Bytes :=
  putU32LE magic ByteArray.empty ++ putU32LE version ByteArray.empty

def parseHeader (b : Bytes) : Option UInt32 :=
  if b.size < 8 then none
  else
    match getU32LE b 0, getU32LE b 4 with
    | some m, some v => if m == magic then some v else none
    | _, _ => none

theorem parseHeader_emitHeader (version : UInt32) :
    parseHeader (emitHeader version) = some version := by
  unfold parseHeader emitHeader
  have hsize : (putU32LE magic ByteArray.empty ++
      putU32LE version ByteArray.empty).size = 8 := by
    simp [putU32LE]
  rw [hsize]
  simp only [Nat.lt_irrefl, ite_false]
  have hm : getU32LE (putU32LE magic ByteArray.empty ++
      putU32LE version ByteArray.empty) 0 = some magic :=
    getU32LE_u32Bytes_append magic (putU32LE version ByteArray.empty)
  have hv : getU32LE (putU32LE magic ByteArray.empty ++
      putU32LE version ByteArray.empty) 4 = some version := by
    have h4 : (4 : Nat) = (putU32LE magic ByteArray.empty).size := by
      simp [putU32LE]
    rw [h4]
    rw [getU32LE_append_right (a := putU32LE magic ByteArray.empty)
      (b := putU32LE version ByteArray.empty)]
    exact getU32LE_u32Bytes_append version ByteArray.empty
  rw [hm, hv]
  simp

/-- JPEG XL group id: 0 uint16, 1 float16, 2 float32. -/
def group (version ptype : Nat) : Nat :=
  if version == 1 then 0
  else if ptype == 1 then 1
  else if ptype == 2 then 2
  else 0

/-- Number of image rows (planes) a non-colour channel occupies per scanline. -/
def planes (version ptype : Nat) : Nat :=
  if ptype == 0 then 2
  else if version == 1 && ptype == 2 then 2
  else 1

/-- Rows allocated for a group in a full-resolution single-channel layout. -/
def groupRows (version lines ptype : Nat) : Nat :=
  lines * planes version ptype

/-- `2^22` pixels per JPEG XL stream, with a floor of one row. -/
def rowsPerStream (width : Nat) : Nat :=
  max 1 (4194304 / width)

theorem rowsPerStream_pos (width : Nat) : 0 < rowsPerStream width := by
  simp [rowsPerStream]

def streamCount (rows per : Nat) : Nat :=
  (rows + per - 1) / per

/-- Mantissa low bits cleared for a `keep`-bit mantissa. -/
def dropBits (keep ptype : Nat) : Nat :=
  if ptype == 1 then (if keep > 0 && keep < 10 then 10 - keep else 0)
  else if ptype == 2 then (if keep > 0 && keep < 23 then 23 - keep else 0)
  else 0

/-- `jx_round`: round a finite HALF/FLOAT magnitude to a multiple of
    `1 << drop`, never to infinity; infinity/NaN patterns pass through. -/
def roundBits (v : UInt32) (drop : Nat) (sign inf : UInt32) : UInt32 :=
  let mag := v &&& ~~~sign
  if drop = 0 || mag >= inf then v
  else
    let n := drop.toUInt32
    let mask := ((1 : UInt32) <<< n) - 1
    let r := (mag + ((1 : UInt32) <<< (drop - 1).toUInt32)) &&& ~~~mask
    let r := if r >= inf then mag &&& ~~~mask else r
    (v &&& sign) ||| r

theorem roundBits_drop_zero (v : UInt32) (sign inf : UInt32) :
    roundBits v 0 sign inf = v := by
  simp [roundBits]

theorem roundBits_special_passthrough (v : UInt32) (drop : Nat)
    (sign inf : UInt32) (h : (v &&& ~~~sign) >= inf) :
    roundBits v drop sign inf = v := by
  unfold roundBits
  simp [h]

private def le16 (lo hi : UInt8) : UInt32 :=
  lo.toUInt32 ||| (hi.toUInt32 <<< 8)

private def le32 (a b c d : UInt8) : UInt32 :=
  a.toUInt32 ||| (b.toUInt32 <<< 8) ||| (c.toUInt32 <<< 16) |||
    (d.toUInt32 <<< 24)

private def bytes16 (v : UInt32) : List UInt8 :=
  [ (v &&& 0xff).toUInt8, ((v >>> 8) &&& 0xff).toUInt8 ]

private def bytes32 (v : UInt32) : List UInt8 :=
  [ (v &&& 0xff).toUInt8, ((v >>> 8) &&& 0xff).toUInt8,
    ((v >>> 16) &&& 0xff).toUInt8, ((v >>> 24) &&& 0xff).toUInt8 ]

private theorem uint16_bytes_roundtrip (v : UInt32) (hv : v < 65536) :
    le16 ((v &&& 0xff).toUInt8) (((v >>> 8) &&& 0xff).toUInt8) = v := by
  unfold le16
  bv_decide

private theorem uint32_bytes_roundtrip (v : UInt32) :
    le32 ((v &&& 0xff).toUInt8) (((v >>> 8) &&& 0xff).toUInt8)
      (((v >>> 16) &&& 0xff).toUInt8) (((v >>> 24) &&& 0xff).toUInt8) = v := by
  unfold le32
  bv_decide

/-- The decoded block bytes for a lossless JPEG XL chunk: HALF/FLOAT samples
    carry the mantissa-trimmed bit patterns; UINT samples are unchanged. -/
def decodeBlock (keep : Nat) : Nat → List UInt8 → List UInt8
  | _, [] => []
  | 1, a :: b :: rest =>
      let v := le16 a b
      let r := roundBits v (dropBits keep 1) 0x8000 0x7c00
      bytes16 r ++ decodeBlock keep 1 rest
  | 2, a :: b :: c :: d :: rest =>
      let v := le32 a b c d
      let r := roundBits v (dropBits keep 2) 0x80000000 0x7f800000
      bytes32 r ++ decodeBlock keep 2 rest
  | _, xs => xs -- UINT (or malformed trailing bytes) unchanged


/-- Finite HALF patterns round to finite patterns with cleared low bits, the
    same sign, bounded magnitude move, and idempotent output. -/
theorem roundBits_half_spec (v : UInt32) (drop : Nat) (hd : drop < 10)
    (hfin : (v &&& ~~~0x8000) < 0x7c00) :
    let mag := v &&& ~~~0x8000
    let out := roundBits v drop 0x8000 0x7c00
    let mask := ((1 : UInt32) <<< drop.toUInt32) - 1
    (out &&& ~~~0x8000) < 0x7c00 ∧
      (out &&& ~~~0x8000 &&& mask) = 0 ∧
      (out &&& 0x8000) = (v &&& 0x8000) ∧
      (out &&& ~~~0x8000) ≤ mag + mask ∧
      mag ≤ (out &&& ~~~0x8000) + mask ∧
      roundBits out drop 0x8000 0x7c00 = out := by
  unfold roundBits
  dsimp only
  interval_cases drop <;> norm_num
  all_goals repeat (first | assumption | split | bv_decide)

/-- Finite FLOAT patterns round to finite patterns with cleared low bits, the
    same sign, bounded magnitude move (at most the mask span), and idempotent
    output. -/
theorem roundBits_float_spec (v : UInt32) (drop : Nat) (hd : drop < 23)
    (hfin : (v &&& ~~~0x80000000) < 0x7f800000) :
    let mag := v &&& ~~~0x80000000
    let out := roundBits v drop 0x80000000 0x7f800000
    let mask := ((1 : UInt32) <<< drop.toUInt32) - 1
    (out &&& ~~~0x80000000) < 0x7f800000 ∧
      (out &&& ~~~0x80000000 &&& mask) = 0 ∧
      (out &&& 0x80000000) = (v &&& 0x80000000) ∧
      (out &&& ~~~0x80000000) ≤ mag + mask ∧
      mag ≤ (out &&& ~~~0x80000000) + mask ∧
      roundBits out drop 0x80000000 0x7f800000 = out := by
  unfold roundBits
  dsimp only
  interval_cases drop <;> norm_num
  all_goals repeat (first | assumption | split | bv_decide)

theorem dropBits_half_lt (keep : Nat) : dropBits keep 1 < 10 := by
  unfold dropBits
  by_cases h : (keep > 0 && keep < 10) = true
  · have h' := h
    simp only [Bool.and_eq_true, decide_eq_true_eq] at h'
    simp [h]
    omega
  · simp [h]

theorem dropBits_float_lt (keep : Nat) : dropBits keep 2 < 23 := by
  unfold dropBits
  by_cases h : (keep > 0 && keep < 23) = true
  · have h' := h
    simp only [Bool.and_eq_true, decide_eq_true_eq] at h'
    simp [h]
    omega
  · simp [h]

private theorem mag_ge_of_not_lt (v sign inf : UInt32)
    (h : ¬ (v &&& ~~~sign) < inf) : (v &&& ~~~sign) >= inf := by
  rw [UInt32.lt_iff_toNat_lt] at h
  rw [show ((v &&& ~~~sign) >= inf) = (inf ≤ (v &&& ~~~sign)) from rfl]
  rw [UInt32.le_iff_toNat_le]
  omega

theorem roundBits_half_idem (v : UInt32) (drop : Nat) (hd : drop < 10) :
    roundBits (roundBits v drop 0x8000 0x7c00) drop 0x8000 0x7c00 =
      roundBits v drop 0x8000 0x7c00 := by
  by_cases hfin : (v &&& ~~~0x8000) < 0x7c00
  · exact (roundBits_half_spec v drop hd hfin).2.2.2.2.2
  · have hge := mag_ge_of_not_lt v 0x8000 0x7c00 hfin
    have hv : roundBits v drop 0x8000 0x7c00 = v := by
      unfold roundBits
      dsimp only
      simp [hge]
    rw [hv]
    exact hv

theorem roundBits_float_idem (v : UInt32) (drop : Nat) (hd : drop < 23) :
    roundBits (roundBits v drop 0x80000000 0x7f800000) drop 0x80000000 0x7f800000 =
      roundBits v drop 0x80000000 0x7f800000 := by
  by_cases hfin : (v &&& ~~~0x80000000) < 0x7f800000
  · exact (roundBits_float_spec v drop hd hfin).2.2.2.2.2
  · have hge := mag_ge_of_not_lt v 0x80000000 0x7f800000 hfin
    have hv : roundBits v drop 0x80000000 0x7f800000 = v := by
      unfold roundBits
      dsimp only
      simp [hge]
    rw [hv]
    exact hv


/-- Lossless JPEG XL block rounding preserves the byte length of every channel
    payload, including malformed trailing bytes. -/
theorem decodeBlock_length (keep : Nat) : ∀ (ptype : Nat) (bs : List UInt8),
    (decodeBlock keep ptype bs).length = bs.length := by
  intro ptype bs
  let motive (n : Nat) : Prop :=
    ∀ (ptype : Nat) (bs : List UInt8), bs.length = n →
      (decodeBlock keep ptype bs).length = bs.length
  have h : ∀ n, motive n := by
    intro n
    induction n using Nat.strong_induction_on with
    | h n ih =>
        intro ptype bs hlen
        rcases ptype with _ | _ | _ | m
        · cases bs <;> simp [decodeBlock]
        · cases bs with
          | nil => simp [decodeBlock]
          | cons a rest =>
              cases rest with
              | nil => simp [decodeBlock]
              | cons b tail =>
                  have hlt : tail.length < n := by
                    rw [← hlen]
                    simp
                  have hrec := ih tail.length hlt 1 tail rfl
                  simp [decodeBlock, bytes16, hrec]
        · cases bs with
          | nil => simp [decodeBlock]
          | cons a rest =>
              cases rest with
              | nil => simp [decodeBlock]
              | cons b as1 =>
                  cases as1 with
                  | nil => simp [decodeBlock]
                  | cons c as2 =>
                      cases as2 with
                      | nil => simp [decodeBlock]
                      | cons d tail =>
                          have hlt : tail.length < n := by
                            rw [← hlen]
                            simp
                            omega
                          have hrec := ih tail.length hlt 2 tail rfl
                          simp [decodeBlock, bytes32, hrec]
        · cases bs <;> simp [decodeBlock]
  exact h bs.length ptype bs rfl


theorem roundBits_half_lt65536 (v : UInt32) (drop : Nat) (hd : drop < 10)
    (hv : v < 65536) :
    roundBits v drop 0x8000 0x7c00 < 65536 := by
  by_cases hfin : (v &&& ~~~0x8000) < 0x7c00
  · have h1 := (roundBits_half_spec v drop hd hfin).1
    bv_decide
  · have hge := mag_ge_of_not_lt v 0x8000 0x7c00 hfin
    have hv_eq : roundBits v drop 0x8000 0x7c00 = v := by
      unfold roundBits
      dsimp only
      simp [hge]
    rw [hv_eq]
    exact hv

/-- Lossless JPEG XL block rounding is idempotent for every channel payload,
    including partial trailing samples. -/
theorem decodeBlock_idem (keep : Nat) : ∀ (ptype : Nat) (bs : List UInt8),
    decodeBlock keep ptype (decodeBlock keep ptype bs) =
      decodeBlock keep ptype bs := by
  intro ptype bs
  let motive (n : Nat) : Prop :=
    ∀ (ptype : Nat) (bs : List UInt8), bs.length = n →
      decodeBlock keep ptype (decodeBlock keep ptype bs) =
        decodeBlock keep ptype bs
  have h : ∀ n, motive n := by
    intro n
    induction n using Nat.strong_induction_on with
    | h n ih =>
        intro ptype bs hlen
        rcases ptype with _ | _ | _ | m
        · cases bs <;> simp [decodeBlock]
        · cases bs with
          | nil => simp [decodeBlock]
          | cons a rest =>
              cases rest with
              | nil => simp [decodeBlock]
              | cons b tail =>
                  have hlt : tail.length < n := by rw [← hlen]; simp
                  let v : UInt32 := le16 a b
                  let r : UInt32 := roundBits v (dropBits keep 1) 0x8000 0x7c00
                  have hvlt : v < 65536 := by
                    unfold v le16
                    bv_decide
                  have hrlt : r < 65536 := roundBits_half_lt65536 v (dropBits keep 1)
                    (dropBits_half_lt keep) hvlt
                  have hrec := ih tail.length hlt 1 tail rfl
                  have hle : le16 ((r &&& 0xff).toUInt8)
                      (((r >>> 8) &&& 0xff).toUInt8) = r :=
                    uint16_bytes_roundtrip r (by exact_mod_cast hrlt)
                  have hround : roundBits r (dropBits keep 1) 0x8000 0x7c00 = r :=
                    roundBits_half_idem v (dropBits keep 1) (dropBits_half_lt keep)
                  have hstep : decodeBlock keep 1 (a :: b :: tail) =
                      bytes16 r ++ decodeBlock keep 1 tail := rfl
                  rw [hstep]
                  let lo : UInt8 := (r &&& 0xff).toUInt8
                  let hi : UInt8 := ((r >>> 8) &&& 0xff).toUInt8
                  have hbytes : bytes16 r = [lo, hi] := rfl
                  rw [hbytes]
                  have houter : decodeBlock keep 1 ([lo, hi] ++ decodeBlock keep 1 tail) =
                      bytes16 (roundBits (le16 lo hi) (dropBits keep 1) 0x8000 0x7c00) ++
                        decodeBlock keep 1 (decodeBlock keep 1 tail) := rfl
                  rw [houter]
                  have hle' : le16 lo hi = r := by
                    simpa [lo, hi] using hle
                  rw [hle', hround]
                  change bytes16 r ++ decodeBlock keep 1 (decodeBlock keep 1 tail) =
                    bytes16 r ++ decodeBlock keep 1 tail
                  rw [hrec]
        · cases bs with
          | nil => simp [decodeBlock]
          | cons a rest =>
              cases rest with
              | nil => simp [decodeBlock]
              | cons b as1 =>
                  cases as1 with
                  | nil => simp [decodeBlock]
                  | cons c as2 =>
                      cases as2 with
                      | nil => simp [decodeBlock]
                      | cons d tail =>
                          have hlt : tail.length < n := by
                            rw [← hlen]
                            simp
                            omega
                          have hrec := ih tail.length hlt 2 tail rfl
                          let v : UInt32 := le32 a b c d
                          let r : UInt32 := roundBits v (dropBits keep 2) 0x80000000 0x7f800000
                          have hle : le32 ((r &&& 0xff).toUInt8)
                              (((r >>> 8) &&& 0xff).toUInt8)
                              (((r >>> 16) &&& 0xff).toUInt8)
                              (((r >>> 24) &&& 0xff).toUInt8) = r :=
                            uint32_bytes_roundtrip r
                          have hround : roundBits r (dropBits keep 2) 0x80000000 0x7f800000 = r :=
                            roundBits_float_idem v (dropBits keep 2) (dropBits_float_lt keep)
                          have hstep : decodeBlock keep 2 (a :: b :: c :: d :: tail) =
                              bytes32 r ++ decodeBlock keep 2 tail := rfl
                          rw [hstep]
                          let b0 : UInt8 := (r &&& 0xff).toUInt8
                          let b1 : UInt8 := ((r >>> 8) &&& 0xff).toUInt8
                          let b2 : UInt8 := ((r >>> 16) &&& 0xff).toUInt8
                          let b3 : UInt8 := ((r >>> 24) &&& 0xff).toUInt8
                          have hbytes : bytes32 r = [b0, b1, b2, b3] := rfl
                          rw [hbytes]
                          have houter : decodeBlock keep 2
                                ([b0, b1, b2, b3] ++ decodeBlock keep 2 tail) =
                              bytes32 (roundBits (le32 b0 b1 b2 b3) (dropBits keep 2)
                                0x80000000 0x7f800000) ++
                                decodeBlock keep 2 (decodeBlock keep 2 tail) := rfl
                          rw [houter]
                          have hle' : le32 b0 b1 b2 b3 = r := by
                            simpa [b0, b1, b2, b3] using hle
                          rw [hle', hround]
                          change bytes32 r ++ decodeBlock keep 2 (decodeBlock keep 2 tail) =
                            bytes32 r ++ decodeBlock keep 2 tail
                          rw [hrec]
        · cases bs <;> simp [decodeBlock]
  exact h bs.length ptype bs rfl

end Exr.Jxl
