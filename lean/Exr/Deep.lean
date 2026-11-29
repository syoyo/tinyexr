/-
  TinyEXR - Lean 4 formalization of the OpenEXR file format.

  Deep data payload model (OpenEXR deep scan-line and deep tile chunks).

  A deep chunk's payload, after the 28/32-byte chunk header
  (`ChunkLayout.headerSize`, in `Exr/File.lean`), holds:

  * a *packed offset table*: one 4-byte cumulative sample count per pixel
    of the chunk's scan-lines, in scan-line-major order;
  * *packed sample data*: for each channel, the chunk's samples stacked
    channel-major.

  This module models the cumulative-count algebra (the count table and the
  cumulative table are exact inverses — the C reader's
  `cnt = cum - prev` chain), the encoder validity check (the C reader
  rejects negative counts), and the unpacked-size accounting:
  the unpacked offset-table size and the unpacked sample size
  (`total × pixelSize`, tied to the chunk's `totals` field by the last
  cumulative count).

  Sample bytes themselves are codec output and are modelled as opaque bytes;
  only their sizes are accounted here.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Exr.Size

namespace Exr

open scoped BigOperators

namespace Deep

/-- Cumulative-count table construction: prefix sums of per-pixel counts. -/
def cumCountsGo (prev : Int32) : List Int32 → List Int32
  | [] => []
  | c :: cs => (prev + c) :: cumCountsGo (prev + c) cs

def cumCounts (cs : List Int32) : List Int32 := cumCountsGo 0 cs

/-- Inverse: recover per-pixel counts from cumulative counts (the C reader's
    `cnt = cum - prev` chain). -/
def diffCountsGo (prev : Int32) : List Int32 → List Int32
  | [] => []
  | c :: cs => (c - prev) :: diffCountsGo c cs

def diffCounts (cs : List Int32) : List Int32 := diffCountsGo 0 cs

theorem add_sub_cancel' (a b : Int32) : (a + b) - a = b := by
  rw [Int32.add_comm a b]
  exact Int32.add_sub_cancel b a

theorem add_sub' (a b : Int32) : a + (b - a) = b := by
  rw [Int32.add_comm a (b - a)]
  exact Int32.sub_add_cancel b a

theorem diffCounts_cumCountsGo (prev : Int32) (cs : List Int32) :
    diffCountsGo prev (cumCountsGo prev cs) = cs := by
  induction cs generalizing prev with
  | nil => rfl
  | cons c cs ih =>
    show ((prev + c) - prev) :: diffCountsGo (prev + c) (cumCountsGo (prev + c) cs) = c :: cs
    rw [add_sub_cancel' prev c]
    exact congrArg (List.cons c) (ih (prev := prev + c))

theorem diffCounts_cumCounts (cs : List Int32) :
    diffCounts (cumCounts cs) = cs :=
  diffCounts_cumCountsGo 0 cs

theorem cumCounts_diffCountsGo (prev : Int32) (cs : List Int32) :
    cumCountsGo prev (diffCountsGo prev cs) = cs := by
  induction cs generalizing prev with
  | nil => rfl
  | cons c cs ih =>
    show (prev + (c - prev)) :: cumCountsGo (prev + (c - prev)) (diffCountsGo c cs) = c :: cs
    rw [add_sub' prev c]
    exact congrArg (List.cons c) (ih (prev := c))

theorem cumCounts_diffCounts (cs : List Int32) :
    cumCounts (diffCounts cs) = cs :=
  cumCounts_diffCountsGo 0 cs

/-- Total number of samples in a count table. -/
def totalOf (cs : List Int32) : Int32 := cs.foldl (· + ·) 0

theorem foldl_add_eq (cs : List Int32) (a : Int32) :
    cs.foldl (· + ·) a = a + cs.foldl (· + ·) 0 := by
  induction cs generalizing a with
  | nil => simp
  | cons c cs ih =>
    rw [List.foldl_cons, List.foldl_cons, ih (a := a + c), ih (a := 0 + c),
      Int32.zero_add, Int32.add_assoc]

theorem totalOf_cons (c : Int32) (cs : List Int32) :
    totalOf (c :: cs) = c + totalOf cs := by
  unfold totalOf
  rw [List.foldl_cons, foldl_add_eq, Int32.zero_add]

/-- The last cumulative count is the chunk's total (`totals[ci] = prev` in the
    C reader): the final accumulator equals the running total. -/
theorem cumCountsGo_last (prev : Int32) (cs : List Int32) :
    (cumCountsGo prev cs).getLast?.getD prev = prev + totalOf cs := by
  induction cs generalizing prev with
  | nil =>
    show ([] : List Int32).getLast?.getD prev = prev + totalOf []
    simp [totalOf, Int32.add_zero]
  | cons c cs ih =>
    show ((prev + c) :: cumCountsGo (prev + c) cs).getLast?.getD prev
        = prev + totalOf (c :: cs)
    rw [List.getLast?_cons, ih (prev := prev + c), totalOf_cons, Int32.add_assoc]
    rfl

theorem cumCounts_last (cs : List Int32) :
    (cumCounts cs).getLast?.getD 0 = totalOf cs := by
  have h := cumCountsGo_last 0 cs
  rw [Int32.zero_add] at h
  exact h

/-- Nonnegative modular differences. This algebraic predicate does not
    validate signed wire cumulative counts; use `validTable` below. -/
def modularValidTable (cs : List Int32) : Prop :=
  ∀ c ∈ diffCounts cs, 0 ≤ c

theorem cumCounts_modular_valid {cs : List Int32} (hnonneg : ∀ c ∈ cs, 0 ≤ c) :
    modularValidTable (cumCounts cs) := by
  unfold modularValidTable
  rw [diffCounts_cumCounts]
  exact hnonneg

/-- Validate cumulative wire counts using widened subtraction, as the C
    reader does. Wrapping signed-32-bit subtraction is not a validity check. -/
def validTableGo (prev : Int) : List Int32 → Prop
  | [] => True
  | c :: cs => prev ≤ c.toInt ∧ validTableGo c.toInt cs

def validTable (cs : List Int32) : Prop := validTableGo 0 cs

/-! Mathematical count algebra, with no machine-integer wraparound. Tile rows
    are encoded separately; the accumulator resets for each row. -/
namespace Checked

def cumCountsGo (prev : Nat) : List Nat → List Nat
  | [] => []
  | c :: cs => (prev + c) :: cumCountsGo (prev + c) cs

def cumCounts (cs : List Nat) : List Nat := cumCountsGo 0 cs

def diffCountsGo (prev : Nat) : List Nat → Option (List Nat)
  | [] => some []
  | c :: cs => if prev ≤ c then
      (diffCountsGo c cs).map ((c - prev) :: ·)
    else none

def diffCounts (cs : List Nat) : Option (List Nat) := diffCountsGo 0 cs

theorem diffCountsGo_cumCountsGo (prev : Nat) (cs : List Nat) :
    diffCountsGo prev (cumCountsGo prev cs) = some cs := by
  induction cs generalizing prev with
  | nil => rfl
  | cons c cs ih =>
    simp [cumCountsGo, diffCountsGo, ih]

theorem diffCounts_cumCounts (cs : List Nat) :
    diffCounts (cumCounts cs) = some cs := diffCountsGo_cumCountsGo 0 cs

/-- Wire cumulative counts must fit signed 32-bit integers. -/
def encodeRow (cs : List Nat) : Option (List Nat) :=
  if cs.sum ≤ 2147483647 then some (cumCounts cs) else none

theorem decode_encodeRow (cs : List Nat) (h : cs.sum ≤ 2147483647) :
    (encodeRow cs).bind diffCounts = some cs := by
  simp [encodeRow, h, diffCounts_cumCounts]

def encodeRows (rows : List (List Nat)) : Option (List (List Nat)) := rows.mapM encodeRow

def decodeRows (rows : List (List Nat)) : Option (List (List Nat)) := rows.mapM diffCounts

theorem decodeRows_encodeRows (rows : List (List Nat))
    (h : ∀ row ∈ rows, row.sum ≤ 2147483647) :
    (encodeRows rows).bind decodeRows = some rows := by
  induction rows with
  | nil => rfl
  | cons row rows ih =>
    have hr := h row List.mem_cons_self
    have ht := ih (fun r hm => h r (List.mem_cons_of_mem row hm))
    simp only [encodeRows, List.mapM_cons, encodeRow, ite_eq_left hr] at *
    cases he : List.mapM encodeRow rows with
    | none => simp [he] at ht
    | some encoded =>
      simp only [he, Option.bind_some, Option.pure_def] at ht ⊢
      change List.mapM diffCounts encoded = some rows at ht
      simp [decodeRows, List.mapM_cons, diffCounts_cumCounts, ht]

/-- The chunk total is the sum of row totals, with no signed-32-bit cap on
    the combined total of a deep tile. -/
def totalSamples (rows : List (List Nat)) : Nat := (rows.map List.sum).sum

theorem rejects_wrapped_cumulative :
    ¬ validTable ([2147483647, -2147483648] : List Int32) := by
  unfold validTable
  simp only [validTableGo]
  decide

theorem tile_rows_reset :
    encodeRows [[1, 2], [3, 4]] = some [[1, 3], [3, 7]] := by decide

theorem rejects_overflowing_row : encodeRow [2147483647, 1] = none := by decide

theorem total_across_rows_is_wide :
    totalSamples [[2147483647], [2147483647]] = 4294967294 := by decide

end Checked

/-- Uncompressed bytes of a deep chunk's packed offset table:
    one 4-byte cumulative count per pixel in the chunk's scan-lines. -/
def offsetTableBytes (width nlines : Nat) : Nat :=
  width * nlines * 4

theorem offsetTableBytes_eq (width nlines : Nat) :
    offsetTableBytes width nlines = 4 * (width * nlines) := by
  unfold offsetTableBytes
  rw [Nat.mul_comm]

/-- A deep chunk's header fields, after the shared `ChunkLayout` chunk
    header: `packedOffsetTableSize`, `packedSampleSize` and
    `unpackedSampleSize` in bytes. -/
structure DeepChunk where
  nlines : Nat
  totalSamples : Nat
  packedOffsetTableSize : Nat
  packedSampleSize : Nat
  unpackedSampleSize : Nat

namespace DeepChunk

/-- Uncompressed sample bytes of a chunk: `total × pixelSize`, the C check
    `usds == total * sample_size`. -/
def sampleBytes (totalSamples : Nat) (cs : List Channel) : Nat :=
  totalSamples * pixelSize cs

/-- On-disk chunk size: shared chunk header plus the two compressed payload
    regions. -/
def onDiskBytes (c : DeepChunk) (layout : ChunkLayout) : Nat :=
  layout.headerSize + c.packedOffsetTableSize + c.packedSampleSize

/-- A deep chunk is well-formed for a part of `width`, channel list `cs` and
    per-pixel count table `counts` when the table covers exactly the chunk's
    pixels, its total matches the chunk's sample count, and the unpacked
    sample size matches the channel sizes. -/
def WellFormed (c : DeepChunk) (width : Nat) (cs : List Channel)
    (counts : List Int32) : Prop :=
  counts.length = width * c.nlines ∧
  (counts.map Int32.toInt).sum = (c.totalSamples : Int) ∧
  c.unpackedSampleSize = sampleBytes c.totalSamples cs ∧
  (∀ n ∈ counts, 0 ≤ n.toInt) ∧
  (∀ row ∈ List.range c.nlines,
    (((counts.drop (row * width)).take width).map Int32.toInt).sum ≤ 2147483647)

theorem WellFormed.offsetTableSize {c : DeepChunk} {width : Nat}
    {cs : List Channel} {counts : List Int32} (h : c.WellFormed width cs counts) :
    offsetTableBytes width c.nlines = 4 * counts.length := by
  rw [offsetTableBytes_eq, h.1]

theorem WellFormed.sampleSize {c : DeepChunk} {width : Nat}
    {cs : List Channel} {counts : List Int32} (h : c.WellFormed width cs counts) :
    c.unpackedSampleSize = c.totalSamples * pixelSize cs :=
  h.2.2.1

lemma list_sum_range_eq_finset_int (f : Nat → Int) (n : Nat) :
    ((List.range n).map f).sum = ∑ i ∈ Finset.range n, f i := by
  induction n with
  | zero => simp
  | succ n ih =>
      rw [List.range_succ, List.map_append, List.sum_append, Finset.sum_range_succ, ih]
      simp

lemma list_sum_rows_int (f : Nat → Int) (n : Nat) :
    ((List.range n).map f).sum = ∑ i ∈ Finset.range n, f i := by
  induction n with
  | zero => simp
  | succ n ih =>
      rw [List.range_succ, List.map_append, List.sum_append, Finset.sum_range_succ, ih]
      simp

lemma list_sum_rows (l : List Int) (w n : Nat) (hlen : l.length = w * n) :
    ((List.range n).map (fun r => ((l.drop (r * w)).take w).sum)).sum = l.sum := by
  induction n generalizing l with
  | zero =>
      have : l = [] := by apply List.length_eq_zero_iff.mp; omega
      subst l
      simp
  | succ n ih =>
      have hlen2 : (l.drop w).length = w * n := by
        simp only [List.length_drop]
        rw [hlen, Nat.mul_succ]
        omega
      have hpart := ih (l.drop w) hlen2
      rw [list_sum_rows_int]
      rw [Finset.sum_range_succ']
      have hrow_succ : ∀ r, (l.drop ((r + 1) * w)).take w =
          ((l.drop w).drop (r * w)).take w := by
        intro r
        rw [List.drop_drop]
        congr 2
        rw [Nat.succ_mul]
        omega
      have hsum : (∑ r ∈ Finset.range n,
          ((l.drop ((r + 1) * w)).take w).sum) = (l.drop w).sum := by
        rw [Finset.sum_congr rfl (fun r hr => congrArg List.sum (hrow_succ r))]
        rw [← list_sum_rows_int]
        exact hpart
      rw [hsum]
      have hrow0 : (l.drop (0 * w)).take w = l.take w := by simp
      rw [hrow0]
      rw [add_comm, ← List.sum_append, List.take_append_drop]


theorem WellFormed.rowSums_total {c : DeepChunk} {width : Nat} {cs : List Channel}
    {counts : List Int32} (h : c.WellFormed width cs counts) :
    (∑ row ∈ Finset.range c.nlines,
      (((counts.drop (row * width)).take width).map Int32.toInt).sum) =
        (c.totalSamples : Int) := by
  rw [← h.2.1]
  rw [← list_sum_range_eq_finset_int]
  have hm := list_sum_rows (counts.map Int32.toInt) width c.nlines (by simpa using h.1)
  simpa [List.map_drop, List.map_take] using hm


lemma list_sum_nonneg_of_all (l : List Int) (h : ∀ x ∈ l, 0 ≤ x) : 0 ≤ l.sum := by
  induction l with
  | nil => simp
  | cons x xs ih =>
      simp only [List.sum_cons]
      exact add_nonneg (h x (by simp)) (ih (fun y hy => h y (by simp [hy])))

lemma take_sum_le_drop_sum (l : List Int) (h : ∀ x ∈ l, 0 ≤ x) (a b : Nat) :
    ((l.drop a).take b).sum ≤ (l.drop a).sum := by
  have hdecomp := congrArg List.sum (List.take_append_drop b (l.drop a))
  simp only [List.sum_append] at hdecomp
  have hrest : 0 ≤ ((l.drop a).drop b).sum := by
    apply list_sum_nonneg_of_all
    intro x hx
    exact h x (List.mem_of_mem_drop (List.mem_of_mem_drop hx))
  omega

lemma list_sum_nonneg_prefix_le (l : List Int) (h : ∀ x ∈ l, 0 ≤ x) (a b : Nat) :
    ((l.drop a).take b).sum ≤ l.sum := by
  have h1 := take_sum_le_drop_sum l h a b
  have hprefix : 0 ≤ (l.take a).sum := by
    apply list_sum_nonneg_of_all
    intro x hx
    exact h x (List.mem_of_mem_take hx)
  have hdrop : 0 ≤ (l.drop a).sum := by
    apply list_sum_nonneg_of_all
    intro x hx
    exact h x (List.mem_of_mem_drop hx)
  have hdecomp := congrArg List.sum (List.take_append_drop a l)
  simp only [List.sum_append] at hdecomp
  omega

theorem WellFormed.row_sum_le_total {c : DeepChunk} {width : Nat} {cs : List Channel}
    {counts : List Int32} (h : c.WellFormed width cs counts) (row : Nat) :
    (((counts.drop (row * width)).take width).map Int32.toInt).sum ≤ (c.totalSamples : Int) := by
  have hnonneg : ∀ x ∈ counts.map Int32.toInt, 0 ≤ x := by
    intro x hx
    obtain ⟨v, hv, rfl⟩ := List.mem_map.mp hx
    simpa using h.2.2.2.1 v hv
  have hle := list_sum_nonneg_prefix_le (counts.map Int32.toInt) hnonneg (row * width) width
  rw [← h.2.1]
  simpa [List.map_drop, List.map_take] using hle


/-- Decode `n` little-endian Int32 values starting at byte index `4*i`. -/
def decodeCountsGo (v : Bytes) (i n : Nat) (acc : List Int32) : Option (List Int32) :=
  match n with
  | 0 => some acc.reverse
  | n + 1 =>
      match getI32LE v (4 * i) with
      | none => none
      | some w => decodeCountsGo v (i + 1) n (w :: acc)

lemma decodeCountsGo_length (v : Bytes) (i n : Nat) (acc xs : List Int32) :
    decodeCountsGo v i n acc = some xs → xs.length = n + acc.length := by
  induction n generalizing i acc with
  | zero =>
      intro h
      simp [decodeCountsGo] at h
      cases h
      simp
  | succ n ih =>
      cases hget : getI32LE v (4 * i) with
      | none =>
          simp [decodeCountsGo, hget]
      | some w =>
          simp only [decodeCountsGo, hget]
          intro h
          have ht := ih (i + 1) (w :: acc) h
          simp only [List.length_cons] at ht ⊢
          omega

def decodeCounts (v : Bytes) : Option (List Int32) :=
  if v.size % 4 == 0 then decodeCountsGo v 0 (v.size / 4) [] else none

lemma decodeCounts_mod4 {v : Bytes} {xs : List Int32}
    (h : decodeCounts v = some xs) : v.size % 4 = 0 := by
  unfold decodeCounts at h
  split at h
  · rename_i hc
    simpa using hc
  · contradiction

lemma decodeCounts_length {v : Bytes} {xs : List Int32}
    (h : decodeCounts v = some xs) : xs.length = v.size / 4 := by
  unfold decodeCounts at h
  split at h
  · have := decodeCountsGo_length v 0 (v.size / 4) [] xs h
    simpa using this
  · contradiction

/-- If the inflated offset-table payload decodes to the chunk's cumulative
    count table, its byte length is exactly the model's uncompressed size. -/
theorem WellFormed.inflated_offsets_size {c : DeepChunk} {width : Nat} {cs : List Channel}
    {counts : List Int32} (h : c.WellFormed width cs counts) {offsets : Bytes}
    (hd : decodeCounts offsets = some (cumCounts counts)) :
    offsets.size = offsetTableBytes width c.nlines := by
  have hlen := decodeCounts_length hd
  have hcumGo : ∀ (prev : Int32) (cs : List Int32),
      (cumCountsGo prev cs).length = cs.length := by
    intro prev cs
    induction cs generalizing prev with
    | nil => rfl
    | cons x xs ih => simp [cumCountsGo, ih]
  have hcum : (cumCounts counts).length = counts.length := by
    unfold cumCounts
    exact hcumGo 0 counts
  rw [hcum] at hlen
  rw [h.1] at hlen
  have hmod := decodeCounts_mod4 hd
  rw [offsetTableBytes_eq]
  omega

/-- If the inflated sample payload has the chunk's unpacked sample size, its
    length is the product of the sample count and the channel pixel size. -/
theorem WellFormed.inflated_sample_size {c : DeepChunk} {width : Nat} {cs : List Channel}
    {counts : List Int32} (h : c.WellFormed width cs counts) {samples : List UInt8}
    (hlen : samples.length = c.unpackedSampleSize) :
    samples.length = c.totalSamples * pixelSize cs := by
  rw [hlen]
  exact h.2.2.1


/-- Emit a count table as little-endian Int32 bytes, in order. -/
def emitCountsGo (acc : Bytes) : List Int32 → Bytes
  | [] => acc
  | x :: xs => emitCountsGo (putI32LE x acc) xs

def emitCounts (xs : List Int32) : Bytes := emitCountsGo ByteArray.empty xs

lemma emitCountsGo_size (acc : Bytes) : ∀ xs,
    (emitCountsGo acc xs).size = acc.size + 4 * xs.length := by
  intro xs
  induction xs generalizing acc with
  | nil => simp [emitCountsGo]
  | cons x xs ih =>
      simp [emitCountsGo, ih, putI32LE, putU32LE, ByteArray.size_push]
      omega

lemma emitCounts_size (xs : List Int32) : (emitCounts xs).size = 4 * xs.length := by
  simpa [emitCounts] using emitCountsGo_size ByteArray.empty xs


/-- A well-formed chunk's emitted cumulative-count table has exactly the
    model's uncompressed offset-table byte length. -/
theorem WellFormed.emit_offsets_size {c : DeepChunk} {width : Nat} {cs : List Channel}
    {counts : List Int32} (h : c.WellFormed width cs counts) :
    (emitCounts (cumCounts counts)).size = offsetTableBytes width c.nlines := by
  rw [emitCounts_size]
  have hcum : (cumCounts counts).length = counts.length := by
    have hcumGo : ∀ (prev : Int32) (cs' : List Int32),
        (cumCountsGo prev cs').length = cs'.length := by
      intro prev cs'
      induction cs' generalizing prev with
      | nil => rfl
      | cons x xs ih => simp [cumCountsGo, ih]
    exact hcumGo 0 counts
  rw [hcum, h.1, offsetTableBytes_eq]


def emitBytes : List Int32 → Bytes
  | [] => ByteArray.empty
  | x :: xs => putI32LE x ByteArray.empty ++ emitBytes xs

lemma emitBytes_size : ∀ xs : List Int32, (emitBytes xs).size = 4 * xs.length
  | [] => by simp [emitBytes]
  | x :: xs => by
      simp [emitBytes, putI32LE, putU32LE, ByteArray.size_push, emitBytes_size xs]
      omega

lemma getI32LE_emitBytes : ∀ (xs : List Int32) (i : Nat), i < xs.length →
    getI32LE (emitBytes xs) (4 * i) = some (xs.getD i 0)
  | [], i, hi => by simp at hi
  | x :: xs, i, hi => by
      cases i with
      | zero =>
          simp only [emitBytes, Nat.mul_zero]
          unfold getI32LE
          rw [getU32LE_append_left]
          · simp only [putI32LE]
            change (do let v ← getU32LE (putU32LE x.toUInt32 ByteArray.empty) ByteArray.empty.size
                       pure v.toInt32) = some x
            rw [getU32LE_putU32LE]
            simp
          · simp [putI32LE, putU32LE, ByteArray.size_push]
      | succ i =>
          have hi' : i < xs.length := by simpa using hi
          simp only [emitBytes]
          have hidx : 4 * (i + 1) = (putI32LE x ByteArray.empty).size + 4 * i := by
            simp [putI32LE, putU32LE, ByteArray.size_push]
            omega
          rw [hidx]
          unfold getI32LE
          rw [getU32LE_append_right']
          have h := getI32LE_emitBytes xs i hi'
          simpa [getI32LE] using h

lemma decodeCountsGo_append_shift (a b : Bytes) (k : Nat) (ha : a.size = 4 * k) :
    ∀ (n j : Nat) (acc : List Int32),
      decodeCountsGo (a ++ b) (k + j) n acc = decodeCountsGo b j n acc := by
  intro n
  induction n with
  | zero =>
      intro j acc
      simp [decodeCountsGo]
  | succ n ih =>
      intro j acc
      unfold decodeCountsGo
      have hidx : 4 * (k + j) = a.size + 4 * j := by rw [ha, Nat.mul_add]
      unfold getI32LE
      rw [hidx, getU32LE_append_right']
      cases hget : getU32LE b (4 * j) with
      | none => simp
      | some w =>
          simp
          have h := ih (j + 1) (w.toInt32 :: acc)
          simpa [Nat.add_assoc] using h

lemma decodeCountsGo_emitBytes_acc (xs : List Int32) (acc : List Int32) :
    decodeCountsGo (emitBytes xs) 0 xs.length acc = some (acc.reverse ++ xs) := by
  induction xs generalizing acc with
  | nil => simp [decodeCountsGo]
  | cons x xs ih =>
      simp only [emitBytes, List.length_cons]
      unfold decodeCountsGo
      have hg : getI32LE (putI32LE x ByteArray.empty ++ emitBytes xs) 0 = some x := by
        unfold getI32LE
        rw [getU32LE_append_left]
        · simp only [putI32LE]
          change (do let v ← getU32LE (putU32LE x.toUInt32 ByteArray.empty) ByteArray.empty.size
                     pure v.toInt32) = some x
          rw [getU32LE_putU32LE]
          simp
        · simp [putI32LE, putU32LE, ByteArray.size_push]
      rw [hg]
      change decodeCountsGo (putI32LE x ByteArray.empty ++ emitBytes xs) 1 xs.length (x :: acc) =
        some (acc.reverse ++ x :: xs)
      have hs : (putI32LE x ByteArray.empty).size = 4 * 1 := by
        simp [putI32LE, putU32LE, ByteArray.size_push]
      have hshift := decodeCountsGo_append_shift (putI32LE x ByteArray.empty) (emitBytes xs) 1 hs xs.length 0 (x :: acc)
      simp at hshift
      rw [hshift]
      rw [ih (x :: acc)]
      simp [List.reverse_cons]

theorem decodeCounts_emitBytes (xs : List Int32) : decodeCounts (emitBytes xs) = some xs := by
  unfold decodeCounts
  have hmod : (emitBytes xs).size % 4 = 0 := by rw [emitBytes_size]; omega
  have hdiv : (emitBytes xs).size / 4 = xs.length := by rw [emitBytes_size]; omega
  rw [ite_eq_left (by simp [hmod])]
  rw [hdiv]
  simpa using decodeCountsGo_emitBytes_acc xs []



/-- A well-formed chunk's emitted cumulative-count buffer decodes back to
    the exact cumulative count table. -/
theorem WellFormed.offset_roundtrip {c : DeepChunk} {width : Nat} {cs : List Channel}
    {counts : List Int32} (_h : c.WellFormed width cs counts) :
    decodeCounts (emitBytes (cumCounts counts)) = some (cumCounts counts) :=
  decodeCounts_emitBytes (cumCounts counts)

end DeepChunk

end Deep

end Exr
