/-
  TinyEXR - checked semantic model and equivalence proof for the in-tree
  DEFLATE fast decode loop.

  The C fast loop looks a full Huffman symbol (main table plus long-code
  subtable) up from the next bits and bundles its extra-bit count. This module
  models that lookup from the canonical code lengths, proves it returns the
  same symbol and consumes the same bits as the exact `decodeSym`, and models
  the unrolled literal / match fast loop. Every successful fast iteration is
  proved to equal one to three recursive layers of the exact `decodeSyms`
  symbol loop, so a fast run ending at EOB or handing its cursor to the exact
  tail cannot change the decoded result.

  The concrete C table layout is gated separately against the semantic lookup
  (`make deflate-fast-diff`); physical bit-buffer refill bounds are in
  `Exr.DeflateFastBounds.lean`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.DeflateDynamic
import Exr.DeflateFastBounds
import Mathlib.Tactic

namespace Exr.DeflateFast

open Exr

set_option linter.unusedVariables false

/-- Flattened bit offset of a cursor; `BitR.bit` must stay below 8. -/
def bitOffset (r : BitR) : Nat := r.pos * 8 + r.bit

/-- Cursor at a flattened bit offset. -/
def cursorAt (data : List UInt8) (off : Nat) : BitR :=
  { data := data, pos := off / 8, bit := off % 8 }

/-- Little-endian bit at a flattened offset (0 past the end). -/
def dataBit (data : List UInt8) (off : Nat) : Nat :=
  ((data.getD (off / 8) 0).toNat >>> (off % 8)) &&& 1

theorem bitAt_eq (r : BitR) (hb : r.bit < 8) :
    bitAt r =
      if bitOffset r < r.data.length * 8 then some (dataBit r.data (bitOffset r))
      else none := by
  unfold bitAt dataBit bitOffset
  have hdiv : (r.pos * 8 + r.bit) / 8 = r.pos := by
    rw [Nat.mul_comm, Nat.mul_add_div (by decide), Nat.div_eq_of_lt hb, Nat.add_zero]
  have hmod : (r.pos * 8 + r.bit) % 8 = r.bit := by
    rw [Nat.mul_comm r.pos 8, Nat.mul_add_mod, Nat.mod_eq_of_lt hb]
  by_cases h : r.pos < r.data.length
  · have hoff : r.pos * 8 + r.bit < r.data.length * 8 := by omega
    simp [h, hb, hoff, hdiv, hmod]
  · have hoff : ¬ (r.pos * 8 + r.bit < r.data.length * 8) := by omega
    simp [h, hb, hoff]

theorem readBit_eq_state (r : BitR) (hb : r.bit < 8)
    (havail : bitOffset r < r.data.length * 8) :
    readBit r = some (dataBit r.data (bitOffset r),
      cursorAt r.data (bitOffset r + 1)) := by
  unfold readBit
  rw [bitAt_eq r hb]
  simp only [havail, ↓reduceIte]
  have hdiv0 : (r.pos * 8 + r.bit) / 8 = r.pos := by
    rw [Nat.mul_comm, Nat.mul_add_div (by decide), Nat.div_eq_of_lt hb, Nat.add_zero]
  have hmod0 : (r.pos * 8 + r.bit) % 8 = r.bit := by
    rw [Nat.mul_comm, Nat.mul_add_mod, Nat.mod_eq_of_lt hb]
  by_cases h7 : r.bit = 7
  · have hbit : (r.bit == 7) = true := by simp [h7]
    simp only [hbit, ↓reduceIte, bind, Option.bind]
    congr 2
    unfold cursorAt bitOffset
    rw [h7]
    have hp : (r.pos * 8 + 7 + 1) / 8 = r.pos + 1 := by omega
    have hm : (r.pos * 8 + 7 + 1) % 8 = 0 := by omega
    simp only [hp, hm]
  · have hbit : (r.bit == 7) = false := by simp [h7]
    have hlt : r.bit + 1 < 8 := by omega
    simp only [hbit, Bool.false_eq_true, ↓reduceIte, bind, Option.bind]
    congr 2
    unfold cursorAt bitOffset
    have hp : (r.pos * 8 + r.bit + 1) / 8 = r.pos := by
      have : r.pos * 8 + r.bit + 1 = 8 * r.pos + (r.bit + 1) := by omega
      rw [this, Nat.mul_add_div (by decide), Nat.div_eq_of_lt hlt, Nat.add_zero]
    have hm : (r.pos * 8 + r.bit + 1) % 8 = r.bit + 1 := by
      have : r.pos * 8 + r.bit + 1 = 8 * r.pos + (r.bit + 1) := by omega
      rw [this, Nat.mul_add_mod, Nat.mod_eq_of_lt hlt]
    simp only [hp, hm]

/-- Little-endian value of the next `n` bits starting at a flattened offset. -/
def readValueFrom (data : List UInt8) (off : Nat) : Nat → Nat
  | 0 => 0
  | n + 1 => dataBit data off + 2 * readValueFrom data (off + 1) n

theorem cursorAt_bit_lt (data : List UInt8) (off : Nat) :
    (cursorAt data off).bit < 8 := by
  simp [cursorAt]
  exact Nat.mod_lt off (by decide)

theorem bitOffset_cursorAt (data : List UInt8) (off : Nat) :
    bitOffset (cursorAt data off) = off := by
  unfold bitOffset cursorAt
  show (off / 8) * 8 + off % 8 = off
  rw [Nat.mul_comm (off / 8) 8, Nat.div_add_mod]

theorem cursorAt_offset_self (r : BitR) (hb : r.bit < 8) :
    cursorAt r.data (bitOffset r) = r := by
  rw [BitR.mk.injEq]
  constructor
  · rfl
  constructor
  · unfold cursorAt bitOffset
    rw [Nat.mul_comm, Nat.mul_add_div (by decide), Nat.div_eq_of_lt hb, Nat.add_zero]
  · unfold cursorAt bitOffset
    rw [Nat.mul_comm, Nat.mul_add_mod, Nat.mod_eq_of_lt hb]

theorem readBitsAux_spec (n val shift : Nat) (r : BitR)
    (hb : r.bit < 8) (havail : bitOffset r + n ≤ r.data.length * 8) :
    readBitsAux n val shift r =
      some (val + readValueFrom r.data (bitOffset r) n * 2^shift,
            cursorAt r.data (bitOffset r + n)) := by
  induction n generalizing val shift r with
  | zero =>
      simp only [readBitsAux, readValueFrom, Nat.add_zero]
      rw [cursorAt_offset_self r hb]
      simp
  | succ n ih =>
      have hlt : bitOffset r < r.data.length * 8 := by omega
      have hstep := readBit_eq_state r hb hlt
      unfold readBitsAux
      rw [hstep]
      simp only [bind, Option.bind]
      have hb' : (cursorAt r.data (bitOffset r + 1)).bit < 8 := cursorAt_bit_lt _ _
      have ho' : bitOffset (cursorAt r.data (bitOffset r + 1)) = bitOffset r + 1 :=
        bitOffset_cursorAt _ _
      have ha' : bitOffset (cursorAt r.data (bitOffset r + 1)) + n ≤
          (cursorAt r.data (bitOffset r + 1)).data.length * 8 := by
        rw [ho']; exact (by omega : bitOffset r + 1 + n ≤ r.data.length * 8)
      rw [ih (val + (dataBit r.data (bitOffset r) <<< shift)) (shift + 1)
        (cursorAt r.data (bitOffset r + 1)) hb' ha']
      have hdata : (cursorAt r.data (bitOffset r + 1)).data = r.data := rfl
      have hsum : bitOffset r + 1 + n = bitOffset r + (n + 1) := by omega
      rw [hdata, ho', hsum]
      simp only [Nat.shiftLeft_eq, readValueFrom]
      congr 1
      rw [Nat.pow_succ]
      ring_nf

theorem readValueFrom_lt (data : List UInt8) (off n : Nat) :
    readValueFrom data off n < 2^n := by
  induction n generalizing off with
  | zero => simp [readValueFrom]
  | succ n ih =>
      unfold readValueFrom
      have hb : dataBit data off < 2 := by
        unfold dataBit
        have := Nat.and_one_is_mod (((data.getD (off / 8) 0).toNat >>> (off % 8)))
        omega
      have hpow : 2^(n+1) = 2^n * 2 := Nat.pow_succ 2 n
      have hih := ih (off + 1)
      rw [hpow]
      omega

theorem readValueFrom_append (data : List UInt8) (off n m : Nat) :
    readValueFrom data off (n + m) =
      readValueFrom data off n + 2^n * readValueFrom data (off + n) m := by
  induction n generalizing off with
  | zero =>
      simp [readValueFrom]
  | succ n ih =>
      have hrearr : n + 1 + m = (n + m) + 1 := by omega
      rw [hrearr, readValueFrom, ih (off + 1)]
      have hbase : readValueFrom data off (n + 1) =
          dataBit data off + 2 * readValueFrom data (off + 1) n := rfl
      rw [hbase]
      have hidx : off + 1 + n = off + (n + 1) := by omega
      rw [hidx, Nat.pow_succ]
      ring_nf

/-- Read the next `n` bits as a little-endian value. -/
theorem readBitsLE_eq (r : BitR) (n : Nat)
    (hb : r.bit < 8) (havail : bitOffset r + n ≤ r.data.length * 8) :
    readBitsLE r n =
      some (readValueFrom r.data (bitOffset r) n,
            cursorAt r.data (bitOffset r + n)) := by
  unfold readBitsLE
  rw [readBitsAux_spec n 0 0 r hb havail]
  simp

theorem readValueFrom_one_lt_two (data : List UInt8) (off : Nat) :
    readValueFrom data off 1 = dataBit data off ∧ dataBit data off < 2 := by
  constructor
  · simp [readValueFrom]
  · unfold dataBit
    have := Nat.and_one_is_mod (((data.getD (off / 8) 0).toNat >>> (off % 8)))
    omega

/-- Bit-reversal of the low `n` bits: the low bit (first stream bit) becomes
    the most significant bit. -/
def revBits : Nat → Nat → Nat
  | 0, _ => 0
  | n + 1, x => revBits n x * 2 + (x / 2^n) % 2

theorem revBits_zero_right (n : Nat) : revBits n 0 = 0 := by
  induction n with
  | zero => rfl
  | succ n ih => simp [revBits, ih]

theorem revBits_mod_pow (n x : Nat) :
    revBits n (x % 2^n) = revBits n x := by
  induction n generalizing x with
  | zero => simp [revBits]
  | succ n ih =>
      unfold revBits
      rw [← ih (x % 2^(n+1))]
      have hmod1 : (x % 2^(n+1)) % 2^n = x % 2^n := by
        rw [Nat.pow_succ]
        exact Nat.mod_mul_right_mod x (2^n) 2
      rw [hmod1, ih x]
      congr 1
      rw [Nat.pow_succ, Nat.mod_mul_right_div_self, Nat.mod_mod]

theorem revBits_concat (k m v w : Nat) (hv : v < 2^k) :
    revBits (k + m) (v + 2^k * w) =
      revBits k v * 2^m + revBits m w := by
  induction m generalizing w with
  | zero =>
      have hmod : (v + 2^k * w) % 2^k = v := by
        rw [Nat.mul_comm (2^k) w]
        rw [Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt hv]
      rw [Nat.add_zero, ← revBits_mod_pow k (v + 2^k * w), hmod, Nat.pow_zero,
        Nat.mul_one]
      simp [revBits]
  | succ m ih =>
      have hstep : revBits (k + (m + 1)) (v + 2^k * w) =
          revBits (k + m) (v + 2^k * w) * 2 +
            ((v + 2^k * w) / 2^(k + m)) % 2 := by
        rw [show k + (m + 1) = (k + m) + 1 by omega]
        rfl
      rw [hstep, ih w]
      have hdiv : (v + 2^k * w) / 2^(k + m) = w / 2^m := by
        rw [Nat.pow_add]
        calc
          (v + 2^k * w) / (2^k * 2^m)
              = ((v + 2^k * w) / 2^k) / 2^m := by
                rw [Nat.div_div_eq_div_mul]
          _ = (v / 2^k + w) / 2^m := by
                rw [Nat.mul_comm (2^k) w]
                rw [Nat.add_mul_div_right v w (Nat.two_pow_pos k)]
          _ = w / 2^m := by
                rw [Nat.div_eq_of_lt hv, Nat.zero_add]
      rw [hdiv]
      have hsplit : revBits (m + 1) w = revBits m w * 2 + (w / 2^m) % 2 := rfl
      rw [hsplit, Nat.pow_succ]
      ring_nf

theorem readValueFrom_append_bit (data : List UInt8) (off n : Nat) :
    readValueFrom data off (n + 1) =
      readValueFrom data off n + 2^n * dataBit data (off + n) := by
  have h := readValueFrom_append data off n 1
  simpa [readValueFrom] using h

theorem dataBit_lt_two (data : List UInt8) (off : Nat) : dataBit data off < 2 := by
  unfold dataBit
  have := Nat.and_one_is_mod (((data.getD (off / 8) 0).toNat >>> (off % 8)))
  omega

theorem revBits_lt (n x : Nat) : revBits n x < 2^n := by
  induction n with
  | zero => simp [revBits]
  | succ n ih =>
      unfold revBits
      have hb : (x / 2^n) % 2 < 2 := Nat.mod_lt _ (by decide)
      rw [Nat.pow_succ]
      omega

theorem revBits_succ_read (data : List UInt8) (off n : Nat) :
    revBits (n + 1) (readValueFrom data off (n + 1)) =
      revBits n (readValueFrom data off n) * 2 + dataBit data (off + n) := by
  rw [readValueFrom_append_bit]
  rw [revBits_concat n 1 (readValueFrom data off n) (dataBit data (off + n))
    (readValueFrom_lt data off n)]
  have hb := dataBit_lt_two data (off + n)
  have hrev1 : revBits 1 (dataBit data (off + n)) = dataBit data (off + n) := by
    simp [revBits, Nat.mod_eq_of_lt hb]
  rw [hrev1]
  ring

theorem revBits_prefix_div (data : List UInt8) (off k l : Nat) (hkl : k ≤ l) :
    revBits l (readValueFrom data off l) / 2^(l - k) =
      revBits k (readValueFrom data off k) := by
  have hl : l = k + (l - k) := by omega
  conv_lhs => rw [hl]
  have hsub : k + (l - k) - k = l - k := by omega
  rw [hsub]
  rw [readValueFrom_append, revBits_concat k (l-k) (readValueFrom data off k)
    (readValueFrom data (off + k) (l - k)) (readValueFrom_lt data off k)]
  rw [Nat.add_comm (revBits k _ * 2^(l-k)) (revBits (l-k) _)]
  rw [Nat.add_mul_div_right _ _ (Nat.two_pow_pos (l-k))]
  rw [Nat.div_eq_of_lt (revBits_lt (l-k) _), Nat.zero_add]

theorem foldl_max_init_le (l : List Nat) (a : Nat) :
    a ≤ l.foldl Nat.max a := by
  induction l generalizing a with
  | nil => simp
  | cons x xs ih =>
      simp only [List.foldl_cons]
      exact le_trans (Nat.le_max_left a x) (ih (Nat.max a x))

theorem le_foldl_max_of_mem (x : Nat) (l : List Nat) (hx : x ∈ l) (a : Nat) :
    x ≤ l.foldl Nat.max a := by
  induction l generalizing a with
  | nil => cases hx
  | cons y ys ih =>
      rcases List.mem_cons.mp hx with rfl | hmem
      · simp only [List.foldl_cons]
        exact le_trans (Nat.le_max_right a x) (foldl_max_init_le ys (Nat.max a x))
      · simp only [List.foldl_cons]
        exact ih hmem (Nat.max a y)

theorem getD_le_maxCodeLen (lens : List Nat) (i : Nat) (hi : i < lens.length) :
    lens.getD i 0 ≤ maxCodeLen lens := by
  have hget : lens.getD i 0 = lens[i] := by
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hi]
    rfl
  rw [hget]
  exact le_foldl_max_of_mem lens[i] lens (List.getElem_mem hi) 0

/-- Prefix-free bounded canonical code lengths (the invariant checked by the C
    table builder). -/
structure ValidCodeLengths (lens : List Nat) : Prop where
  maxLe : ∀ i, i < lens.length → lens.getD i 0 ≤ 15
  fits : ∀ i, i < lens.length → 0 < lens.getD i 0 →
    huffCode lens i < 2^(lens.getD i 0)
  prefixFree : ∀ i j, i < lens.length → j < lens.length →
    0 < lens.getD i 0 → 0 < lens.getD j 0 → i ≠ j →
    ¬ (lens.getD i 0 ≤ lens.getD j 0 ∧
      huffCode lens j / 2^(lens.getD j 0 - lens.getD i 0) = huffCode lens i)

/-- Semantic fast lookup: find a canonical symbol whose code bits are the next
    bits of the cursor. Returns `(symbol, code length)`. -/
def fastSymbol (lens : List Nat) (r : BitR) : Option (Nat × Nat) :=
  (List.range lens.length).findSome? fun sym =>
    let l := lens.getD sym 0
    if 0 < l ∧ l ≤ 15 then
      match readBitsLE r l with
      | some (v, _) => if revBits l v == huffCode lens sym then some (sym, l) else none
      | none => none
    else none

private theorem bitAt_some_bounds {r : BitR} {b : Nat} (hb : bitAt r = some b) :
    r.pos < r.data.length ∧ r.bit < 8 := by
  unfold bitAt at hb
  split at hb
  · rename_i h; exact h
  · simp at hb

private theorem readBit_some_bounds {r r1 : BitR} {b : Nat}
    (hr : readBit r = some (b, r1)) : r.bit < 8 ∧ bitOffset r < r.data.length * 8 := by
  unfold readBit at hr
  cases hb : bitAt r with
  | none => simp [hb] at hr
  | some b0 =>
      have hc := bitAt_some_bounds hb
      have hlt : bitOffset r < r.data.length * 8 := by
        unfold bitOffset; have : r.pos + 1 ≤ r.data.length := by omega
        have hm := Nat.mul_le_mul_right 8 this
        omega
      exact ⟨hc.2, hlt⟩

theorem readBitsAux_bounds (n val shift : Nat) (cur : BitR) (out : Nat)
    (cur' : BitR)
    (h : readBitsAux n val shift cur = some (out, cur')) (hn : 0 < n) :
    cur.bit < 8 ∧ bitOffset cur + n ≤ cur.data.length * 8 := by
  induction n generalizing val shift cur with
  | zero => omega
  | succ n ih =>
      unfold readBitsAux at h
      cases hr : readBit cur with
      | none => simp [hr] at h
      | some br =>
          rcases br with ⟨b, cur1⟩
          rw [hr] at h
          simp only [bind, Option.bind] at h
          have hb := readBit_some_bounds hr
          have hstep : cur1 = cursorAt cur.data (bitOffset cur + 1) := by
            rw [readBit_eq_state cur hb.1 hb.2] at hr
            exact (congrArg Prod.snd (Option.some.inj hr)).symm
          by_cases hn0 : n = 0
          · subst n
            exact ⟨hb.1, by omega⟩
          · have hpos : 0 < n := by omega
            have hrest := ih (val + (b <<< shift)) (shift + 1) cur1 h hpos
            have ho : bitOffset cur1 = bitOffset cur + 1 := by
              rw [hstep, bitOffset_cursorAt]
            have hdata : cur1.data = cur.data := by rw [hstep]; rfl
            have hbound : bitOffset cur1 + n ≤ cur.data.length * 8 := by
              rw [hdata] at hrest
              exact hrest.2
            exact ⟨hb.1, by omega⟩

private theorem find?_eq_some_of_unique {α : Type} (p : α → Bool) (xs : List α)
    (s : α) (hmem : s ∈ xs) (hps : p s = true)
    (huniq : ∀ t ∈ xs, p t = true → t = s) : xs.find? p = some s := by
  induction xs with
  | nil => cases hmem
  | cons a as ih =>
      rcases List.mem_cons.mp hmem with rfl | hmem
      · rw [List.find?_cons_of_pos hps]
      · cases hpa : p a with
        | false =>
            rw [List.find?_cons_of_neg (by simp [hpa])]
            exact ih hmem (fun t ht hpt => huniq t (by simp [ht]) hpt)
        | true =>
            rw [List.find?_cons_of_pos hpa]
            have heq := huniq a (by simp) hpa
            rw [heq]

theorem fastSymbol_sound (lens : List Nat) (r : BitR) (sym l : Nat)
    (h : fastSymbol lens r = some (sym, l)) :
    sym < lens.length ∧ 0 < lens.getD sym 0 ∧ lens.getD sym 0 ≤ 15 ∧
    lens.getD sym 0 = l ∧
    ∃ v r', readBitsLE r l = some (v, r') ∧
      revBits l v = huffCode lens sym ∧
      r' = cursorAt r.data (bitOffset r + l) := by
  unfold fastSymbol at h
  rw [List.findSome?_eq_some_iff] at h
  obtain ⟨l1, a, l2, hlist, hfa, _⟩ := h
  have ha_mem : a ∈ List.range lens.length := by
    rw [hlist]; simp
  have ha_len : a < lens.length := List.mem_range.mp ha_mem
  dsimp only at hfa
  split at hfa
  · rename_i hcond
    split at hfa
    · rename_i v r1 hr
      split at hfa
      · rename_i hrev
        simp only [Option.some.injEq, Prod.mk.injEq] at hfa
        rcases hfa with ⟨rfl, rfl⟩
        have hbeq : revBits (lens.getD a 0) v = huffCode lens a := by
          simpa using hrev
        have hr' : readBitsAux (lens.getD a 0) 0 0 r = some (v, r1) := hr
        have hb := readBitsAux_bounds (lens.getD a 0) 0 0 r v r1 hr' hcond.1
        have hreq := readBitsLE_eq r (lens.getD a 0) hb.1 hb.2
        have hr_eq := hr
        rw [hreq] at hr_eq
        have hp := Prod.mk.inj (Option.some.inj hr_eq)
        have hv : v = readValueFrom r.data (bitOffset r) (lens.getD a 0) := hp.1.symm
        have hr1 : r1 = cursorAt r.data (bitOffset r + lens.getD a 0) := hp.2.symm
        exact ⟨ha_len, hcond.1, hcond.2, rfl, v, r1, hr, hbeq, hr1⟩
      · simp at hfa
    · simp at hfa
  · simp at hfa

private theorem find_none_before
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (data : List UInt8) (off0 sym l k : Nat)
    (hslen : sym < lens.length) (hlen_sym : lens.getD sym 0 = l)
    (hlpos : 0 < l)
    (hrev : revBits l (readValueFrom data off0 l) = huffCode lens sym)
    (hk1 : 1 ≤ k) (hkl : k < l) :
    List.find?
      (fun t => lens.getD t 0 == k &&
        huffCode lens t == revBits k (readValueFrom data off0 k))
      (List.range lens.length) = none := by
  rw [List.find?_eq_none]
  intro t ht
  have htlen : t < lens.length := List.mem_range.mp ht
  simp only [Bool.and_eq_true, beq_iff_eq, not_and]
  intro htl hcode
  have hpos_t : 0 < lens.getD t 0 := by omega
  have hne : t ≠ sym := by
    intro heq
    subst t
    rw [hlen_sym] at htl
    omega
  have hlpos' : 0 < lens.getD sym 0 := by omega
  have hpf := hv.prefixFree t sym htlen hslen hpos_t hlpos' hne
  apply hpf
  constructor
  · omega
  · rw [hlen_sym, htl]
    have hdiv := revBits_prefix_div data off0 k l (by omega)
    rw [← hrev, hdiv]
    exact hcode.symm

private theorem find_some_at
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (data : List UInt8) (off0 sym l : Nat)
    (hslen : sym < lens.length) (hlen_sym : lens.getD sym 0 = l)
    (hlpos : 0 < l)
    (hrev : revBits l (readValueFrom data off0 l) = huffCode lens sym) :
    List.find?
      (fun t => lens.getD t 0 == l &&
        huffCode lens t == revBits l (readValueFrom data off0 l))
      (List.range lens.length) = some sym := by
  apply find?_eq_some_of_unique
  · exact List.mem_range.mpr hslen
  · simp only [Bool.and_eq_true, beq_iff_eq]
    exact ⟨hlen_sym, hrev.symm⟩
  · intro t ht hp
    have htlen : t < lens.length := List.mem_range.mp ht
    simp only [Bool.and_eq_true, beq_iff_eq] at hp
    rcases hp with ⟨htl, htc⟩
    by_contra hne
    have hpos_t : 0 < lens.getD t 0 := by omega
    have hlpos' : 0 < lens.getD sym 0 := by omega
    have hpf := hv.prefixFree t sym htlen hslen hpos_t hlpos' hne
    apply hpf
    constructor
    · rw [htl, hlen_sym]
    · rw [htl, hlen_sym]
      simp only [Nat.sub_self, Nat.pow_zero, Nat.div_one]
      rw [htc, hrev]

theorem readBit_cursorAt (data : List UInt8) (off : Nat)
    (havail : off < data.length * 8) :
    readBit (cursorAt data off) = some (dataBit data off, cursorAt data (off + 1)) := by
  have hb : (cursorAt data off).bit < 8 := cursorAt_bit_lt data off
  have ho : bitOffset (cursorAt data off) = off := bitOffset_cursorAt data off
  have h := readBit_eq_state (cursorAt data off) hb (by rw [ho]; exact havail)
  rw [ho] at h
  exact h

theorem decodeSym_go_to_target
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (data : List UInt8) (off0 sym l : Nat)
    (hslen : sym < lens.length) (hlen_sym : lens.getD sym 0 = l)
    (hlpos : 0 < l)
    (havail : off0 + l ≤ data.length * 8)
    (hrev : revBits l (readValueFrom data off0 l) = huffCode lens sym) :
    ∀ d k, 1 ≤ k → k ≤ l → l - k = d →
      decodeSym.go lens (maxCodeLen lens) (List.range lens.length) k
        (revBits (k - 1) (readValueFrom data off0 (k - 1)))
        (cursorAt data (off0 + (k - 1))) =
      some (sym, cursorAt data (off0 + l)) := by
  intro d
  induction d with
  | zero =>
      intro k hk1 hkle hdk
      have hkl : k = l := by omega
      subst k
      have hmax := getD_le_maxCodeLen lens sym hslen
      have hnotgt : ¬ (l > maxCodeLen lens) := by omega
      have hoffavail : off0 + (l - 1) < data.length * 8 := by omega
      have hread := readBit_cursorAt data (off0 + (l - 1)) hoffavail
      rw [decodeSym.go.eq_1, ite_eq_right hnotgt, hread]
      simp only [bind, Option.bind]
      have hstepBits : revBits (l - 1) (readValueFrom data off0 (l - 1)) * 2 +
          dataBit data (off0 + (l - 1)) =
          revBits l (readValueFrom data off0 l) := by
        have h := revBits_succ_read data off0 (l - 1)
        have hl : l - 1 + 1 = l := by omega
        have hidx : off0 + (l - 1) = off0 + (l - 1) := rfl
        rw [hl] at h
        simpa [hidx, hl] using h.symm
      rw [hstepBits]
      have hfind := find_some_at lens hv data off0 sym l hslen hlen_sym hlpos hrev
      rw [hfind]
      dsimp only
      rw [show off0 + (l - 1) + 1 = off0 + l by omega]
  | succ d ih =>
      intro k hk1 hkle hdk
      have hkl : k < l := by omega
      have hmax := getD_le_maxCodeLen lens sym hslen
      have hkmax : ¬ (k > maxCodeLen lens) := by omega
      have hoffavail : off0 + (k - 1) < data.length * 8 := by omega
      have hread := readBit_cursorAt data (off0 + (k - 1)) hoffavail
      rw [decodeSym.go.eq_1, ite_eq_right hkmax, hread]
      simp only [bind, Option.bind]
      have hstepBits : revBits (k - 1) (readValueFrom data off0 (k - 1)) * 2 +
          dataBit data (off0 + (k - 1)) =
          revBits k (readValueFrom data off0 k) := by
        have h := revBits_succ_read data off0 (k - 1)
        have hk : k - 1 + 1 = k := by omega
        rw [hk] at h
        exact h.symm
      rw [hstepBits]
      have hfindNone := find_none_before lens hv data off0 sym l k hslen hlen_sym
        hlpos hrev hk1 hkl
      rw [hfindNone]
      dsimp only
      have hfun : decodeSym.go lens (maxCodeLen lens) (List.range lens.length)
          (k + 1) (revBits k (readValueFrom data off0 k))
          (cursorAt data (off0 + (k - 1) + 1)) =
          decodeSym.go lens (maxCodeLen lens) (List.range lens.length)
          (k + 1) (revBits ((k + 1) - 1) (readValueFrom data off0 ((k + 1) - 1)))
          (cursorAt data (off0 + ((k + 1) - 1))) := by
        have hk' : k + 1 - 1 = k := by omega
        rw [hk']
        rw [show off0 + (k - 1) + 1 = off0 + k by omega]
      rw [hfun]
      apply ih (k + 1)
      · omega
      · omega
      · omega

theorem fastSymbol_decodeSym (lens : List Nat) (hv : ValidCodeLengths lens)
    (r : BitR) (sym l : Nat) (hfs : fastSymbol lens r = some (sym, l)) :
    decodeSym lens r = some (sym, cursorAt r.data (bitOffset r + l)) := by
  obtain ⟨hslen, hlposD, hl15, hlen_sym, v, r', hread, hrev_l, hr'⟩ :=
    fastSymbol_sound lens r sym l hfs
  have hlpos : 0 < l := by omega
  have hreadAux : readBitsAux l 0 0 r = some (v, r') := hread
  have hbounds := readBitsAux_bounds l 0 0 r v r' hreadAux hlpos
  have hreq := readBitsLE_eq r l hbounds.1 hbounds.2
  have hr_eq := hread
  rw [hreq] at hr_eq
  have hp := Prod.mk.inj (Option.some.inj hr_eq)
  have hv_eq : v = readValueFrom r.data (bitOffset r) l := hp.1.symm
  have hr1 : r' = cursorAt r.data (bitOffset r + l) := hp.2.symm
  have hrev : revBits l (readValueFrom r.data (bitOffset r) l) = huffCode lens sym := by
    rw [← hv_eq]
    exact hrev_l
  have havail : bitOffset r + l ≤ r.data.length * 8 := hbounds.2
  rw [decodeSym.eq_1]
  have hgo := decodeSym_go_to_target lens hv r.data (bitOffset r) sym l hslen hlen_sym
    hlpos havail hrev (l - 1) 1 (by omega) (by omega) (by omega)
  simpa [revBits, cursorAt_offset_self r hbounds.1] using hgo

/-- Table alphabet kind, matching the C builder's three tables. -/
inductive TableKind where
  | precode
  | litlen
  | dist
  deriving Repr, DecidableEq

/-- Decoded table entry semantics. `invalid` slots consume no bits, matching
    the C `DE_INVALID` entry (zero in the low consume byte). -/
inductive Token where
  | literal (value : Nat)
  | eob
  | length (base extraBits : Nat)
  | distance (base extraBits : Nat)
  | precode (sym : Nat)
  | invalid
  deriving Repr, DecidableEq

def Token.extraBits : Token → Nat
  | .length _ extra => extra
  | .distance _ extra => extra
  | _ => 0

def tokenOf : TableKind → Nat → Token
  | .precode, sym => if sym < 19 then .precode sym else .invalid
  | .litlen, sym =>
      if sym < 256 then .literal sym
      else if sym == 256 then .eob
      else if sym ≤ 285 then
        .length (lenBase.getD (sym - 257) 0) (lenExtra.getD (sym - 257) 0)
      else .invalid
  | .dist, sym =>
      if sym < 30 then .distance (distBase.getD sym 0) (distExtra.getD sym 0)
      else .invalid

/-- One looked-up table entry plus the bits it would consume. -/
structure Peeked where
  token : Token
  codeLen : Nat
  totalBits : Nat
  extraVal : Nat
  after : BitR
  deriving Repr

def Peeked.invalid (r : BitR) : Peeked :=
  { token := .invalid, codeLen := 0, totalBits := 0, extraVal := 0, after := r }

def fastPeekEntry (r : BitR) (l : Nat) (tok : Token) : Option Peeked :=
  if tok = .invalid then some (Peeked.invalid r)
  else
    let extra := tok.extraBits
    let total := l + extra
    match readBitsLE r total with
    | none => none
    | some (v, after) =>
        some { token := tok, codeLen := l, totalBits := total,
               extraVal := v / 2^l, after := after }

/-- Semantic table lookup on the next bits of a cursor. A valid entry reads
    its code and extra bits together, as the fast loop's packed entry does. -/
def fastPeek (lens : List Nat) (kind : TableKind) (r : BitR) : Option Peeked :=
  match fastSymbol lens r with
  | none => some (Peeked.invalid r)
  | some (sym, l) => fastPeekEntry r l (tokenOf kind sym)


theorem fastPeekEntry_spec (r : BitR) (l : Nat) (tok : Token) (p : Peeked)
    (h : fastPeekEntry r l tok = some p) :
    (tok = .invalid ∧ p = Peeked.invalid r) ∨
    (tok ≠ .invalid ∧ ∃ v, readBitsLE r (l + tok.extraBits) = some (v, p.after) ∧
      p.token = tok ∧ p.codeLen = l ∧ p.totalBits = l + tok.extraBits ∧
      p.extraVal = v / 2^l) := by
  unfold fastPeekEntry at h
  by_cases hinv : tok = .invalid
  · simp only [hinv, ↓reduceIte, Option.some.injEq] at h
    subst p
    left
    exact ⟨hinv, rfl⟩
  · simp only [hinv, ↓reduceIte] at h
    cases hread : readBitsLE r (l + tok.extraBits) with
    | none => simp [hread] at h
    | some vr =>
        rcases vr with ⟨v, after⟩
        rw [hread] at h
        simp only [Option.some.injEq] at h
        subst p
        right
        refine ⟨hinv, v, ?_, rfl, rfl, rfl, rfl⟩
        simp

theorem fastPeek_spec (lens : List Nat) (kind : TableKind) (r : BitR) (p : Peeked)
    (h : fastPeek lens kind r = some p) :
    (p.token = .invalid ∧ p = Peeked.invalid r) ∨
    ∃ sym l v, fastSymbol lens r = some (sym, l) ∧
      tokenOf kind sym = p.token ∧
      readBitsLE r (l + p.token.extraBits) = some (v, p.after) ∧
      p.codeLen = l ∧ p.totalBits = l + p.token.extraBits ∧
      p.extraVal = v / 2^l := by
  unfold fastPeek at h
  cases hfs : fastSymbol lens r with
  | none =>
      simp only [hfs, Option.some.injEq] at h
      subst p
      left
      exact ⟨rfl, rfl⟩
  | some sl =>
      rcases sl with ⟨sym, l⟩
      rw [hfs] at h
      have he := fastPeekEntry_spec r l (tokenOf kind sym) p h
      rcases he with hinv | hval
      · rcases hinv with ⟨htokinv, hp⟩
        subst p
        left
        exact ⟨rfl, rfl⟩
      · right
        rcases hval with ⟨hnot, v, hread, htok, hcode, htotal, hextra⟩
        have hread' := hread
        rw [← htok] at hread'
        have htotal' := htotal
        rw [← htok] at htotal'
        exact ⟨sym, l, v, rfl, htok.symm, hread', hcode, htotal', hextra⟩

theorem readValueFrom_mod (data : List UInt8) (off n m : Nat) :
    readValueFrom data off (n + m) % 2^n = readValueFrom data off n := by
  rw [readValueFrom_append, Nat.mul_comm (2^n)]
  rw [Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt (readValueFrom_lt data off n)]

theorem readValueFrom_div (data : List UInt8) (off n m : Nat) :
    readValueFrom data off (n + m) / 2^n = readValueFrom data (off + n) m := by
  rw [readValueFrom_append, Nat.mul_comm (2^n)]
  rw [Nat.add_mul_div_right _ _ (Nat.two_pow_pos n)]
  rw [Nat.div_eq_of_lt (readValueFrom_lt data off n), Nat.zero_add]

theorem fastPeek_valid_spec (lens : List Nat) (hv : ValidCodeLengths lens)
    (r : BitR) (kind : TableKind) (p : Peeked) (sym l v : Nat)
    (hfs : fastSymbol lens r = some (sym, l))
    (htok : p.token = tokenOf kind sym) (hnot : p.token ≠ .invalid)
    (hread : readBitsLE r (l + p.token.extraBits) = some (v, p.after))
    (hcode : p.codeLen = l)
    (htotal : p.totalBits = l + p.token.extraBits)
    (hextra : p.extraVal = v / 2^l) :
    decodeSym lens r = some (sym, cursorAt r.data (bitOffset r + l)) ∧
    readBitsLE (cursorAt r.data (bitOffset r + l)) p.token.extraBits =
      some (p.extraVal, p.after) ∧
    p.after = cursorAt r.data (bitOffset r + p.totalBits) := by
  have hsound := fastSymbol_sound lens r sym l hfs
  rcases hsound with ⟨hslen, hlposD, hl15, hlen_sym, v0, r0, hread0, hrev0, hr'0⟩
  have hlpos : 0 < l := by omega
  have htotal_pos : 0 < l + p.token.extraBits := by omega
  have hreadAux : readBitsAux (l + p.token.extraBits) 0 0 r = some (v, p.after) := hread
  have hbounds := readBitsAux_bounds (l + p.token.extraBits) 0 0 r v p.after hreadAux htotal_pos
  have hreq := readBitsLE_eq r (l + p.token.extraBits) hbounds.1 hbounds.2
  have hr_eq := hread
  rw [hreq] at hr_eq
  have hp := Prod.mk.inj (Option.some.inj hr_eq)
  have hvread : v = readValueFrom r.data (bitOffset r) (l + p.token.extraBits) := hp.1.symm
  have hafter : p.after = cursorAt r.data (bitOffset r + (l + p.token.extraBits)) := hp.2.symm
  have hdecode := fastSymbol_decodeSym lens hv r sym l hfs
  refine ⟨hdecode, ?_, ?_⟩
  · have hb1 : (cursorAt r.data (bitOffset r + l)).bit < 8 :=
      cursorAt_bit_lt _ _
    have ho1 := bitOffset_cursorAt r.data (bitOffset r + l)
    have havail1 : bitOffset (cursorAt r.data (bitOffset r + l)) + p.token.extraBits ≤
        (cursorAt r.data (bitOffset r + l)).data.length * 8 := by
      rw [ho1]
      exact (by omega : bitOffset r + l + p.token.extraBits ≤ r.data.length * 8)
    have heq := readBitsLE_eq (cursorAt r.data (bitOffset r + l))
      p.token.extraBits hb1 havail1
    have heq' : readBitsLE (cursorAt r.data (bitOffset r + l)) p.token.extraBits =
        some (readValueFrom r.data (bitOffset r + l) p.token.extraBits,
              cursorAt r.data (bitOffset r + l + p.token.extraBits)) := by
      have h := heq
      rw [ho1] at h
      exact h
    rw [heq']
    have hdiv := readValueFrom_div r.data (bitOffset r) l p.token.extraBits
    have hvalEq : readValueFrom r.data (bitOffset r + l) p.token.extraBits = p.extraVal := by
      rw [← hdiv, ← hvread, hextra]
    have hafter' : p.after = cursorAt r.data (bitOffset r + l + p.token.extraBits) := by
      rw [hafter, show bitOffset r + (l + p.token.extraBits) =
        bitOffset r + l + p.token.extraBits by omega]
    rw [hvalEq, hafter']
  · rw [hafter, htotal]

theorem fastPeek_valid_decoded (lens : List Nat) (hv : ValidCodeLengths lens)
    (kind : TableKind) (r : BitR) (p : Peeked)
    (h : fastPeek lens kind r = some p) (hnot : p.token ≠ .invalid) :
    ∃ sym l v,
      fastSymbol lens r = some (sym, l) ∧
      p.codeLen = l ∧
      tokenOf kind sym = p.token ∧
      decodeSym lens r = some (sym, cursorAt r.data (bitOffset r + l)) ∧
      readBitsLE r (l + p.token.extraBits) = some (v, p.after) ∧
      p.totalBits = l + p.token.extraBits ∧
      p.extraVal = v / 2^l ∧
      readBitsLE (cursorAt r.data (bitOffset r + l)) p.token.extraBits =
        some (p.extraVal, p.after) ∧
      p.after = cursorAt r.data (bitOffset r + l + p.token.extraBits) := by
  have hs := fastPeek_spec lens kind r p h
  rcases hs with hinv | hval
  · exact False.elim (hnot hinv.1)
  · rcases hval with ⟨sym, l, v, hfs, htok, hread, hcode, htotal, hextra⟩
    have hvsp := fastPeek_valid_spec lens hv r kind p sym l v hfs htok.symm hnot
      hread hcode htotal hextra
    have hafterL := hvsp.2.2
    rw [htotal] at hafterL
    rw [show bitOffset r + (l + p.token.extraBits) =
      bitOffset r + l + p.token.extraBits by omega] at hafterL
    exact ⟨sym, l, v, hfs, hcode, htok, hvsp.1, hread, htotal, hextra,
      hvsp.2.1, hafterL⟩

theorem tokenOf_litlen_literal {sym b : Nat}
    (h : tokenOf .litlen sym = .literal b) : sym < 256 ∧ b = sym := by
  simp only [tokenOf] at h
  by_cases h1 : sym < 256
  · rw [ite_eq_left h1] at h
    simp at h
    exact ⟨h1, by omega⟩
  · rw [ite_eq_right h1] at h
    by_cases h2 : (sym == 256) = true
    · rw [ite_eq_left h2] at h; simp at h
    · rw [ite_eq_right h2] at h
      by_cases h3 : sym ≤ 285
      · rw [ite_eq_left h3] at h; simp at h
      · rw [ite_eq_right h3] at h; simp at h

theorem tokenOf_litlen_eob {sym : Nat} (h : tokenOf .litlen sym = .eob) : sym = 256 := by
  simp only [tokenOf] at h
  by_cases h1 : sym < 256
  · rw [ite_eq_left h1] at h; simp at h
  · rw [ite_eq_right h1] at h
    by_cases h2 : (sym == 256) = true
    · rw [ite_eq_left h2] at h
      exact beq_iff_eq.mp h2
    · rw [ite_eq_right h2] at h
      by_cases h3 : sym ≤ 285
      · rw [ite_eq_left h3] at h; simp at h
      · rw [ite_eq_right h3] at h; simp at h

theorem tokenOf_litlen_length {sym base extra : Nat}
    (h : tokenOf .litlen sym = .length base extra) :
    257 ≤ sym ∧ sym ≤ 285 ∧ base = lenBase.getD (sym - 257) 0 ∧
      extra = lenExtra.getD (sym - 257) 0 := by
  simp only [tokenOf] at h
  by_cases h1 : sym < 256
  · rw [ite_eq_left h1] at h; simp at h
  · rw [ite_eq_right h1] at h
    by_cases h2 : (sym == 256) = true
    · rw [ite_eq_left h2] at h; simp at h
    · rw [ite_eq_right h2] at h
      by_cases h3 : sym ≤ 285
      · rw [ite_eq_left h3] at h
        simp only [Token.length.injEq] at h
        have hne : sym ≠ 256 := by
          intro he
          subst sym
          simp at h2
        exact ⟨by omega, h3, h.1.symm, h.2.symm⟩
      · rw [ite_eq_right h3] at h; simp at h

theorem tokenOf_dist_distance {sym base extra : Nat}
    (h : tokenOf .dist sym = .distance base extra) :
    sym < 30 ∧ base = distBase.getD sym 0 ∧ extra = distExtra.getD sym 0 := by
  simp only [tokenOf] at h
  by_cases h1 : sym < 30
  · rw [ite_eq_left h1] at h
    simp only [Token.distance.injEq] at h
    exact ⟨h1, h.1.symm, h.2.symm⟩
  · rw [ite_eq_right h1] at h; simp at h

theorem tokenOf_invalid_litlen {sym : Nat}
    (h : tokenOf .litlen sym = .invalid) : 286 ≤ sym := by
  simp only [tokenOf] at h
  by_cases h1 : sym < 256
  · rw [ite_eq_left h1] at h; simp at h
  · rw [ite_eq_right h1] at h
    by_cases h2 : (sym == 256) = true
    · rw [ite_eq_left h2] at h; simp at h
    · rw [ite_eq_right h2] at h
      by_cases h3 : sym ≤ 285
      · rw [ite_eq_left h3] at h; simp at h
      · rw [ite_eq_right h3] at h; simp at h; omega

inductive StepResult where
  | done (out : List UInt8) (r : BitR) (steps : Nat)
  | cont (out : List UInt8) (r : BitR) (steps : Nat)
  deriving Repr

def StepResult.addSteps : StepResult → Nat → StepResult
  | .done o r s, n => .done o r (n + s)
  | .cont o r s, n => .cont o r (n + s)

def fastNonLiteral (litLens distLens : List Nat) (o : List UInt8) (p : Peeked) :
    Option StepResult :=
  match p.token with
  | .eob => some (.done o p.after 1)
  | .length base _extra =>
      match fastPeek distLens .dist p.after with
      | none => none
      | some pD =>
          match pD.token with
          | .distance baseD _extraD =>
              let L := base + p.extraVal
              let D := baseD + pD.extraVal
              match lzCopy o D L with
              | none => none
              | some more => some (.cont (o ++ more) pD.after 1)
          | _ => none
  | _ => none

def fastStep (litLens distLens : List Nat) (r : BitR) (o : List UInt8) :
    Option StepResult :=
  match fastPeek litLens .litlen r with
  | none => none
  | some p1 =>
      match p1.token with
      | .literal b1 =>
          let o1 := o ++ [UInt8.ofNat b1]
          match fastPeek litLens .litlen p1.after with
          | none => none
          | some p2 =>
              match p2.token with
              | .literal b2 =>
                  let o2 := o1 ++ [UInt8.ofNat b2]
                  match fastPeek litLens .litlen p2.after with
                  | none => none
                  | some p3 =>
                      match p3.token with
                      | .literal b3 =>
                          some (.cont (o2 ++ [UInt8.ofNat b3]) p3.after 3)
                      | _ =>
                          (fastNonLiteral litLens distLens o2 p3).map
                            (fun res => res.addSteps 2)
              | _ =>
                  (fastNonLiteral litLens distLens o1 p2).map
                    (fun res => res.addSteps 1)
      | _ => fastNonLiteral litLens distLens o p1

inductive RunResult where
  | done (out : List UInt8) (r : BitR)
  | handoff (out : List UInt8) (r : BitR)
  | failed
  deriving Repr

def fastRun (litLens distLens : List Nat) : Nat → BitR → List UInt8 → RunResult
  | 0, r, o => .handoff o r
  | fuel + 1, r, o =>
      match fastStep litLens distLens r o with
      | none => .failed
      | some (.done o' r' _) => .done o' r'
      | some (.cont o' r' _) => fastRun litLens distLens fuel r' o'

theorem fastPeek_literal_step (litLens distLens : List Nat)
    (hv : ValidCodeLengths litLens) (r : BitR) (o : List UInt8) (p : Peeked)
    (b n : Nat) (hpeek : fastPeek litLens .litlen r = some p)
    (htok : p.token = .literal b) :
    decodeSyms litLens distLens (n + 1) r o =
      decodeSyms litLens distLens n p.after (o ++ [UInt8.ofNat b]) := by
  have hnot : p.token ≠ .invalid := by simp [htok]
  obtain ⟨sym, l, v, hfs, hcode, htokOf, hdec, hread, htotal, hextra, hreadExtra, hafter⟩ :=
    fastPeek_valid_decoded litLens hv .litlen r p hpeek hnot
  have hlit := tokenOf_litlen_literal (sym := sym) (b := b) (by rw [htokOf, htok])
  have hsymlt : sym < 256 := hlit.1
  have hbsym : b = sym := hlit.2
  have hafterP : p.after = cursorAt r.data (bitOffset r + l) := by
    have h := hafter
    have hextra0 : p.token.extraBits = 0 := by rw [htok]; rfl
    rw [hextra0, Nat.add_zero] at h
    exact h
  rw [decodeSyms.eq_2]
  simp only [bind, Option.bind, hdec, hsymlt, ↓reduceIte, hbsym, hafterP]

theorem fastNonLiteral_spec (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens)
    (r : BitR) (o : List UInt8) (p : Peeked) (res : StepResult)
    (hpeek : fastPeek litLens .litlen r = some p)
    (hstep : fastNonLiteral litLens distLens o p = some res) :
    match res with
    | .done o' r' steps => decodeSyms litLens distLens steps r o = some (o', r')
    | .cont o' r' steps => ∀ n,
        decodeSyms litLens distLens (steps + n) r o =
          decodeSyms litLens distLens n r' o' := by
  unfold fastNonLiteral at hstep
  cases htokp : p.token with
  | literal b =>
      rw [htokp] at hstep
      simp at hstep
  | precode sym =>
      rw [htokp] at hstep
      simp at hstep
  | distance base extra =>
      rw [htokp] at hstep
      simp at hstep
  | invalid =>
      rw [htokp] at hstep
      simp at hstep
  | eob =>
      rw [htokp] at hstep
      simp only [Option.some.injEq] at hstep
      subst res
      have hnot : p.token ≠ .invalid := by simp [htokp]
      obtain ⟨sym, l, v, hfs, hcode, htokOf, hdec, hread, htotal, hextra,
        hreadExtra, hafter⟩ := fastPeek_valid_decoded litLens hvl .litlen r p hpeek hnot
      have hsym : sym = 256 := tokenOf_litlen_eob (by rw [htokOf, htokp])
      have hafterP : p.after = cursorAt r.data (bitOffset r + l) := by
        have h := hafter
        have hextra0 : p.token.extraBits = 0 := by rw [htokp]; rfl
        rw [hextra0, Nat.add_zero] at h
        exact h
      rw [hsym] at hdec
      change decodeSyms litLens distLens 1 r o = some (o, p.after)
      rw [decodeSyms.eq_2]
      simp only [bind, Option.bind, hdec, show ¬ (256 < 256) by omega, ↓reduceIte,
        beq_self_eq_true, hafterP]
  | length base extra =>
      rw [htokp] at hstep
      simp only at hstep
      cases hDpeek : fastPeek distLens .dist p.after with
      | none => simp [hDpeek] at hstep
      | some pD =>
          rw [hDpeek] at hstep
          simp only at hstep
          cases htokD : pD.token with
          | distance baseD extraD =>
              rw [htokD] at hstep
              simp only at hstep
              cases hcopy : lzCopy o (baseD + pD.extraVal) (base + p.extraVal) with
              | none => simp [hcopy] at hstep
              | some more =>
                  rw [hcopy] at hstep
                  simp only [Option.some.injEq] at hstep
                  subst res
                  have hnot : p.token ≠ .invalid := by simp [htokp]
                  obtain ⟨sym, l, v, hfs, hcode, htokOf, hdec, hread, htotal, hextra,
                    hreadExtra, hafter⟩ := fastPeek_valid_decoded litLens hvl .litlen r p hpeek hnot
                  have hlen := tokenOf_litlen_length (by rw [htokOf, htokp])
                  rcases hlen with ⟨hsym257, hsym285, hbase, hextraLen⟩
                  have hreadExtra' : readBitsLE (cursorAt r.data (bitOffset r + l)) (p.token.extraBits) =
                      some (p.extraVal, p.after) := hreadExtra
                  rw [htokp] at hreadExtra'
                  have hnotD : pD.token ≠ .invalid := by simp [htokD]
                  obtain ⟨symD, lD, vD, hfsD, hcodeD, htokOfD, hdecD, hreadD,
                    htotalD, hextraD, hreadExtraD, hafterD⟩ :=
                    fastPeek_valid_decoded distLens hvd .dist p.after pD hDpeek hnotD
                  have hdist := tokenOf_dist_distance (by rw [htokOfD, htokD])
                  rcases hdist with ⟨hsymDlt, hbaseD, hextraDist⟩
                  intro n
                  have hfuel : 1 + n = n + 1 := by omega
                  rw [hfuel, decodeSyms.eq_2]
                  simp only [bind, Option.bind, hdec]
                  have hsym_not_lt : ¬ (sym < 256) := by omega
                  rw [ite_eq_right hsym_not_lt]
                  have hsym_ne : (sym == 256) = false := by
                    simp only [beq_eq_false_iff_ne]
                    omega
                  rw [hsym_ne]
                  simp only [Bool.false_eq_true, ↓reduceIte]
                  have hsym_le : sym ≤ 285 := hsym285
                  rw [ite_eq_left hsym_le]
                  have hlenBaseLen : lenBase.length = 29 := by decide
                  have hli_not_ge : ¬ (sym - 257 ≥ lenBase.length) := by omega
                  rw [ite_eq_right hli_not_ge]
                  have hreadExtra'' : readBitsLE (cursorAt r.data (bitOffset r + l)) extra =
                      some (p.extraVal, p.after) := by
                    simpa [Token.extraBits] using hreadExtra'
                  rw [hextraLen.symm, hreadExtra'', hbase.symm]
                  dsimp only
                  have hreadExtraD'' : readBitsLE
                      (cursorAt p.after.data (bitOffset p.after + lD)) extraD =
                      some (pD.extraVal, pD.after) := by
                    simpa [htokD, Token.extraBits] using hreadExtraD
                  rw [hdecD]
                  dsimp only
                  have hdistLen : distBase.length = 30 := by decide
                  have hsymD_not_ge : ¬ (symD ≥ distBase.length) := by omega
                  rw [ite_eq_right hsymD_not_ge]
                  rw [hextraDist.symm, hreadExtraD'', hbaseD.symm]
                  dsimp only
                  rw [hcopy]
          | _ =>
              rw [htokD] at hstep
              simp at hstep

theorem fastStep_spec (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens)
    (r : BitR) (o : List UInt8) (res : StepResult)
    (hstep : fastStep litLens distLens r o = some res) :
    match res with
    | .done o' r' steps => decodeSyms litLens distLens steps r o = some (o', r')
    | .cont o' r' steps => ∀ n,
        decodeSyms litLens distLens (steps + n) r o =
          decodeSyms litLens distLens n r' o' := by
  unfold fastStep at hstep
  cases hpeek1 : fastPeek litLens .litlen r with
  | none => simp [hpeek1] at hstep
  | some p1 =>
      rw [hpeek1] at hstep
      dsimp only at hstep
      cases htok1 : p1.token with
      | literal b1 =>
          rw [htok1] at hstep
          dsimp only at hstep
          cases hpeek2 : fastPeek litLens .litlen p1.after with
          | none => simp [hpeek2] at hstep
          | some p2 =>
              rw [hpeek2] at hstep
              dsimp only at hstep
              cases htok2 : p2.token with
              | literal b2 =>
                  rw [htok2] at hstep
                  dsimp only at hstep
                  cases hpeek3 : fastPeek litLens .litlen p2.after with
                  | none => simp [hpeek3] at hstep
                  | some p3 =>
                      rw [hpeek3] at hstep
                      dsimp only at hstep
                      cases htok3 : p3.token with
                      | literal b3 =>
                          rw [htok3] at hstep
                          dsimp only at hstep
                          simp only [Option.some.injEq] at hstep
                          subst res
                          let o1 := o ++ [UInt8.ofNat b1]
                          let o2 := o1 ++ [UInt8.ofNat b2]
                          intro n
                          have h1 := fastPeek_literal_step litLens distLens hvl r o p1 b1
                            hpeek1 htok1 (n := n + 2)
                          have h2 := fastPeek_literal_step litLens distLens hvl p1.after o1 p2 b2
                            hpeek2 htok2 (n := n + 1)
                          have h3 := fastPeek_literal_step litLens distLens hvl p2.after o2 p3 b3
                            hpeek3 htok3 (n := n)
                          rw [show 3 + n = (n + 2) + 1 by omega, h1, h2, h3]
                      | _ =>
                          rw [htok3] at hstep
                          dsimp only at hstep
                          cases hNL : fastNonLiteral litLens distLens
                              (o ++ [UInt8.ofNat b1] ++ [UInt8.ofNat b2]) p3 with
                          | none => rw [hNL] at hstep; simp at hstep
                          | some res0 =>
                              rw [hNL] at hstep
                              simp only [Option.map_some, Option.some.injEq] at hstep
                              subst res
                              let o1 := o ++ [UInt8.ofNat b1]
                              let o2 := o1 ++ [UInt8.ofNat b2]
                              have hspec := fastNonLiteral_spec litLens distLens hvl hvd
                                p2.after o2 p3 res0 hpeek3 hNL
                              cases res0 with
                              | done o' r' s =>
                                  have hdone := hspec
                                  dsimp only [StepResult.addSteps] at *
                                  rw [show 2 + s = (s + 1) + 1 by omega]
                                  have h1 := fastPeek_literal_step litLens distLens hvl r o p1 b1
                                    hpeek1 htok1 (n := s + 1)
                                  have h2 := fastPeek_literal_step litLens distLens hvl p1.after o1 p2 b2
                                    hpeek2 htok2 (n := s)
                                  rw [h1, h2]
                                  simpa [o1, o2, List.append_assoc] using hdone
                              | cont o' r' s =>
                                  intro n
                                  rw [show 2 + s + n = (s + n + 1) + 1 by omega]
                                  have h1 := fastPeek_literal_step litLens distLens hvl r o p1 b1
                                    hpeek1 htok1 (n := s + n + 1)
                                  have h2 := fastPeek_literal_step litLens distLens hvl p1.after o1 p2 b2
                                    hpeek2 htok2 (n := s + n)
                                  rw [h1]
                                  rw [show s + n + 1 = (s + n) + 1 by omega, h2]
                                  have hcont := hspec n
                                  rw [hcont]
              | _ =>
                  rw [htok2] at hstep
                  dsimp only at hstep
                  cases hNL : fastNonLiteral litLens distLens
                      (o ++ [UInt8.ofNat b1]) p2 with
                  | none => rw [hNL] at hstep; simp at hstep
                  | some res0 =>
                      rw [hNL] at hstep
                      simp only [Option.map_some, Option.some.injEq] at hstep
                      subst res
                      let o1 := o ++ [UInt8.ofNat b1]
                      have hspec := fastNonLiteral_spec litLens distLens hvl hvd
                        p1.after o1 p2 res0 hpeek2 hNL
                      cases res0 with
                      | done o' r' s =>
                          have hdone := hspec
                          dsimp only [StepResult.addSteps] at *
                          rw [show 1 + s = s + 1 by omega]
                          have h1 := fastPeek_literal_step litLens distLens hvl r o p1 b1
                            hpeek1 htok1 (n := s)
                          rw [h1]
                          simpa [o1, List.append_assoc] using hdone
                      | cont o' r' s =>
                          intro n
                          rw [show 1 + s + n = (s + n) + 1 by omega]
                          have h1 := fastPeek_literal_step litLens distLens hvl r o p1 b1
                            hpeek1 htok1 (n := s + n)
                          rw [h1]
                          have hcont := hspec n
                          rw [hcont]
      | _ =>
          rw [htok1] at hstep
          dsimp only at hstep
          cases res with
          | done o' r' s =>
              exact fastNonLiteral_spec litLens distLens hvl hvd r o p1
                (.done o' r' s) hpeek1 hstep
          | cont o' r' s =>
              intro n
              exact fastNonLiteral_spec litLens distLens hvl hvd r o p1
                (.cont o' r' s) hpeek1 hstep n

theorem fastRun_sound_done (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens) :
    ∀ (fuel : Nat) (r : BitR) (o : List UInt8) (out : List UInt8) (r' : BitR),
      fastRun litLens distLens fuel r o = .done out r' →
      ∃ k, decodeSyms litLens distLens k r o = some (out, r') := by
  intro fuel
  induction fuel with
  | zero =>
      intro r o out r' h
      simp [fastRun] at h
  | succ f ih =>
      intro r o out r' h
      unfold fastRun at h
      cases hstep : fastStep litLens distLens r o with
      | none => simp [hstep] at h
      | some res =>
          rw [hstep] at h
          cases res with
          | done o1 r1 s =>
              simp only [RunResult.done.injEq] at h
              rcases h with ⟨rfl, rfl⟩
              have hs := fastStep_spec litLens distLens hvl hvd r o
                (.done o1 r1 s) hstep
              exact ⟨s, hs⟩
          | cont o1 r1 s =>
              have htail : fastRun litLens distLens f r1 o1 = .done out r' := h
              obtain ⟨k2, hk2⟩ := ih r1 o1 out r' htail
              have hcont := fastStep_spec litLens distLens hvl hvd r o
                (.cont o1 r1 s) hstep
              refine ⟨s + k2, ?_⟩
              rw [hcont k2, hk2]

theorem fastRun_sound_handoff (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens) :
    ∀ (fuel : Nat) (r : BitR) (o : List UInt8) (out : List UInt8) (r' : BitR),
      fastRun litLens distLens fuel r o = .handoff out r' →
      ∃ k, ∀ n,
        decodeSyms litLens distLens (k + n) r o =
          decodeSyms litLens distLens n r' out := by
  intro fuel
  induction fuel with
  | zero =>
      intro r o out r' h
      simp only [fastRun, RunResult.handoff.injEq] at h
      rcases h with ⟨rfl, rfl⟩
      refine ⟨0, fun n => ?_⟩
      rw [Nat.zero_add]
  | succ f ih =>
      intro r o out r' h
      unfold fastRun at h
      cases hstep : fastStep litLens distLens r o with
      | none => simp [hstep] at h
      | some res =>
          rw [hstep] at h
          cases res with
          | done o1 r1 s => simp at h
          | cont o1 r1 s =>
              have htail : fastRun litLens distLens f r1 o1 = .handoff out r' := h
              obtain ⟨k2, hk2⟩ := ih r1 o1 out r' htail
              have hcont := fastStep_spec litLens distLens hvl hvd r o
                (.cont o1 r1 s) hstep
              refine ⟨s + k2, fun n => ?_⟩
              rw [show s + k2 + n = s + (k2 + n) by omega, hcont (k2 + n), hk2 n]

private theorem decodeSym_go_success_aux
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (r0 : BitR) (hb0 : r0.bit < 8) :
    ∀ (fuel k code : Nat) (r : BitR),
      maxCodeLen lens + 1 - k = fuel →
      code = revBits k (readValueFrom r0.data (bitOffset r0) k) →
      r = cursorAt r0.data (bitOffset r0 + k) →
      ∀ (sym : Nat) (r' : BitR),
        decodeSym.go lens (maxCodeLen lens) (List.range lens.length)
          (k + 1) code r = some (sym, r') →
        ∃ l v rl, sym < lens.length ∧ 1 ≤ l ∧ l ≤ 15 ∧
          lens.getD sym 0 = l ∧
          readBitsLE r0 l = some (v, rl) ∧
          revBits l v = huffCode lens sym := by
  intro fuel
  induction fuel with
  | zero =>
      intro k code r hfuel hcode hstate sym r' hgo
      rw [decodeSym.go.eq_1] at hgo
      have hgt : k + 1 > maxCodeLen lens := by omega
      rw [ite_eq_left hgt] at hgo
      simp at hgo
  | succ f ih =>
      intro k code r hfuel hcode hstate sym r' hgo
      rw [decodeSym.go.eq_1] at hgo
      by_cases hgt : k + 1 > maxCodeLen lens
      · rw [ite_eq_left hgt] at hgo
        simp at hgo
      · rw [ite_eq_right hgt] at hgo
        cases hread : readBit r with
        | none => simp [hread] at hgo
        | some br =>
            rcases br with ⟨b, r1⟩
            rw [hread] at hgo
            simp only [bind, Option.bind] at hgo
            have hbnd := readBit_some_bounds hread
            have hroff : bitOffset r = bitOffset r0 + k := by
              rw [hstate, bitOffset_cursorAt]
            have havail : bitOffset r0 + k < r0.data.length * 8 := by
              rw [← hroff]
              have hdata : r.data = r0.data := by rw [hstate]; rfl
              rw [hdata] at hbnd
              exact hbnd.2
            have hstep := readBit_cursorAt r0.data (bitOffset r0 + k) havail
            rw [← hstate] at hstep
            rw [hread] at hstep
            have hp := Prod.mk.inj (Option.some.inj hstep)
            have hb_eq : b = dataBit r0.data (bitOffset r0 + k) := hp.1
            have hr1_eq : r1 = cursorAt r0.data (bitOffset r0 + k + 1) := hp.2
            have hcode' : code * 2 + b =
                revBits (k + 1) (readValueFrom r0.data (bitOffset r0) (k + 1)) := by
              rw [hcode, hb_eq]
              exact (revBits_succ_read r0.data (bitOffset r0) k).symm
            rw [hcode'] at hgo
            cases hfind : List.find?
                (fun s => lens.getD s 0 == k + 1 &&
                  huffCode lens s == revBits (k + 1)
                    (readValueFrom r0.data (bitOffset r0) (k + 1)))
                (List.range lens.length) with
            | none =>
                simp only [hfind] at hgo
                rw [← hcode'] at hgo
                have hfuel' : maxCodeLen lens + 1 - (k + 1) = f := by omega
                have hstate' : r1 = cursorAt r0.data (bitOffset r0 + (k + 1)) := by
                  rw [hr1_eq]
                  rw [show bitOffset r0 + k + 1 = bitOffset r0 + (k + 1) by omega]
                exact ih (k + 1) (code * 2 + b) r1 hfuel' hcode' hstate' sym r' hgo
            | some s =>
                simp only [hfind, Option.some.injEq, Prod.mk.injEq] at hgo
                rcases hgo with ⟨rfl, rfl⟩
                have hpred := List.find?_some hfind
                simp only [Bool.and_eq_true, beq_iff_eq] at hpred
                rcases hpred with ⟨hlenSym, hhuff⟩
                have hmem := List.mem_of_find?_eq_some hfind
                have hslen : s < lens.length := List.mem_range.mp hmem
                have hle15 : k + 1 ≤ 15 := by
                  have hmax := hv.maxLe s hslen
                  omega
                have havail1 : bitOffset r0 + (k + 1) ≤ r0.data.length * 8 := by
                  omega
                have hreadLE := readBitsLE_eq r0 (k + 1) hb0 havail1
                refine ⟨k + 1, readValueFrom r0.data (bitOffset r0) (k + 1),
                  cursorAt r0.data (bitOffset r0 + (k + 1)), hslen, by omega,
                  hle15, hlenSym, hreadLE, hhuff.symm⟩

private theorem decodeSym_some_fastSymbol_ne_none
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (r : BitR) (sym : Nat) (r' : BitR)
    (h : decodeSym lens r = some (sym, r')) :
    fastSymbol lens r ≠ none := by
  have hgo : decodeSym.go lens (maxCodeLen lens) (List.range lens.length)
      1 0 r = some (sym, r') := by
    simpa [decodeSym.eq_1] using h
  have hb0 : r.bit < 8 := by
    have hh := hgo
    rw [decodeSym.go.eq_1] at hh
    by_cases hgt : 1 > maxCodeLen lens
    · rw [ite_eq_left hgt] at hh
      simp at hh
    · rw [ite_eq_right hgt] at hh
      cases hr : readBit r with
      | none => simp [hr] at hh
      | some br =>
          rcases br with ⟨b, r1⟩
          exact (readBit_some_bounds hr).1
  have hstate : r = cursorAt r.data (bitOffset r) :=
    (cursorAt_offset_self r hb0).symm
  have hfuel : maxCodeLen lens + 1 - 0 = maxCodeLen lens + 1 := by omega
  have hcode : 0 = revBits 0 (readValueFrom r.data (bitOffset r) 0) := by
    simp [revBits]
  have hsuccess := decodeSym_go_success_aux lens hv r hb0
    (maxCodeLen lens + 1) 0 0 r hfuel hcode hstate sym r' hgo
  rcases hsuccess with ⟨l, v, rl, hslen, hlpos, hl15, hlenSym, hreadLE, hhuff⟩
  intro hnone
  have hall := (List.findSome?_eq_none_iff.mp hnone) sym
    (List.mem_range.mpr hslen)
  have hf : (have ll := lens.getD sym 0
      if 0 < ll ∧ ll ≤ 15 then
        match readBitsLE r ll with
        | some (val, _) => if revBits ll val == huffCode lens sym then some (sym, ll) else none
        | none => none
      else none) = some (sym, l) := by
    dsimp only
    have hcond : 0 < lens.getD sym 0 ∧ lens.getD sym 0 ≤ 15 := by omega
    rw [ite_eq_left hcond]
    rw [hlenSym, hreadLE]
    simp [hhuff]
  rw [hf] at hall
  simp at hall

theorem fastSymbol_none_decodeSym_none (lens : List Nat) (hv : ValidCodeLengths lens)
    (r : BitR) (hfs : fastSymbol lens r = none) :
    decodeSym lens r = none := by
  cases hd : decodeSym lens r with
  | none => rfl
  | some sr =>
      rcases sr with ⟨sym, r'⟩
      exact absurd (decodeSym_some_fastSymbol_ne_none lens hv r sym r' hd)
        (by simp [hfs])

theorem readBitsLE_combine_exists (r : BitR) (n m v1 v2 : Nat) (r1 r2 : BitR)
    (hn : 0 < n)
    (h1 : readBitsLE r n = some (v1, r1))
    (h2 : readBitsLE r1 m = some (v2, r2)) :
    ∃ v r', readBitsLE r (n + m) = some (v, r') := by
  cases m with
  | zero =>
      refine ⟨v1, r1, ?_⟩
      simpa using h1
  | succ m0 =>
      have h1Aux : readBitsAux n 0 0 r = some (v1, r1) := h1
      have hb1 := readBitsAux_bounds n 0 0 r v1 r1 h1Aux hn
      have heq1 := readBitsLE_eq r n hb1.1 hb1.2
      have hr1 : r1 = cursorAt r.data (bitOffset r + n) := by
        rw [heq1] at h1
        exact (Prod.mk.inj (Option.some.inj h1)).2.symm
      have h2Aux : readBitsAux (m0 + 1) 0 0 r1 = some (v2, r2) := h2
      have hb2 := readBitsAux_bounds (m0 + 1) 0 0 r1 v2 r2 h2Aux (by omega)
      have hdata : r1.data = r.data := by rw [hr1]; rfl
      have hoff : bitOffset r1 = bitOffset r + n := by
        rw [hr1, bitOffset_cursorAt]
      have havail : bitOffset r + (n + (m0 + 1)) ≤ r.data.length * 8 := by
        have hb2' : bitOffset r1 + (m0 + 1) ≤ r.data.length * 8 := by
          rw [hdata] at hb2
          exact hb2.2
        omega
      have heq := readBitsLE_eq r (n + (m0 + 1)) hb1.1 havail
      exact ⟨readValueFrom r.data (bitOffset r) (n + (m0 + 1)),
        cursorAt r.data (bitOffset r + (n + (m0 + 1))), heq⟩

theorem fastPeek_none_spec (lens : List Nat) (kind : TableKind) (r : BitR)
    (h : fastPeek lens kind r = none) :
    ∃ sym l, fastSymbol lens r = some (sym, l) ∧
      tokenOf kind sym ≠ .invalid ∧
      readBitsLE r (l + (tokenOf kind sym).extraBits) = none := by
  unfold fastPeek at h
  cases hfs : fastSymbol lens r with
  | none => simp [hfs] at h
  | some sl =>
      rcases sl with ⟨sym, l⟩
      rw [hfs] at h
      unfold fastPeekEntry at h
      by_cases hinv : tokenOf kind sym = .invalid
      · simp [hinv] at h
      · simp only [hinv, ↓reduceIte] at h
        cases hread : readBitsLE r (l + (tokenOf kind sym).extraBits) with
        | none => exact ⟨sym, l, rfl, hinv, hread⟩
        | some vr => simp [hread] at h

theorem fastPeek_invalid_cases (lens : List Nat) (kind : TableKind) (r : BitR)
    (p : Peeked) (hpeek : fastPeek lens kind r = some p)
    (htok : p.token = .invalid) :
    fastSymbol lens r = none ∨
    ∃ sym l, fastSymbol lens r = some (sym, l) ∧
      tokenOf kind sym = .invalid := by
  unfold fastPeek at hpeek
  cases hfs : fastSymbol lens r with
  | none => exact Or.inl rfl
  | some sl =>
      rcases sl with ⟨sym, l⟩
      right
      refine ⟨sym, l, rfl, ?_⟩
      rw [hfs] at hpeek
      unfold fastPeekEntry at hpeek
      by_cases hinv : tokenOf kind sym = .invalid
      · exact hinv
      · simp only [hinv, ↓reduceIte] at hpeek
        cases hread : readBitsLE r (l + (tokenOf kind sym).extraBits) with
        | none => simp [hread] at hpeek
        | some vr =>
            rcases vr with ⟨v, after⟩
            rw [hread] at hpeek
            simp only [Option.some.injEq] at hpeek
            -- p = record with token = tokenOf kind sym
            have hptok : p.token = tokenOf kind sym := by
              rw [← hpeek]
            rw [htok] at hptok
            exact False.elim (hinv hptok.symm)

theorem fastPeek_litlen_token_shape (lens : List Nat) (r : BitR) (p : Peeked)
    (hpeek : fastPeek lens .litlen r = some p) :
    (∃ b, p.token = .literal b) ∨ p.token = .eob ∨
    (∃ base ex, p.token = .length base ex) ∨ p.token = .invalid := by
  have hs := fastPeek_spec lens .litlen r p hpeek
  rcases hs with hinv | hval
  · exact Or.inr (Or.inr (Or.inr hinv.1))
  · rcases hval with ⟨sym, l, v, hfs, htok, hread, hcode, htotal, hextra⟩
    have htok' : tokenOf .litlen sym = p.token := htok
    simp only [tokenOf] at htok'
    by_cases h1 : sym < 256
    · left
      rw [ite_eq_left h1] at htok'
      exact ⟨sym, htok'.symm⟩
    · rw [ite_eq_right h1] at htok'
      by_cases h2 : (sym == 256) = true
      · rw [ite_eq_left h2] at htok'
        right; left
        exact htok'.symm
      · rw [ite_eq_right h2] at htok'
        by_cases h3 : sym ≤ 285
        · rw [ite_eq_left h3] at htok'
          right; right; left
          exact ⟨_, _, htok'.symm⟩
        · rw [ite_eq_right h3] at htok'
          right; right; right
          exact htok'.symm

theorem fastPeek_dist_token_shape (lens : List Nat) (r : BitR) (p : Peeked)
    (hpeek : fastPeek lens .dist r = some p) :
    (∃ base ex, p.token = .distance base ex) ∨ p.token = .invalid := by
  have hs := fastPeek_spec lens .dist r p hpeek
  rcases hs with hinv | hval
  · exact Or.inr hinv.1
  · rcases hval with ⟨sym, l, v, hfs, htok, hread, hcode, htotal, hextra⟩
    have htok' : tokenOf .dist sym = p.token := htok
    simp only [tokenOf] at htok'
    by_cases h : sym < 30
    · rw [ite_eq_left h] at htok'
      left
      exact ⟨_, _, htok'.symm⟩
    · rw [ite_eq_right h] at htok'
      right
      exact htok'.symm

theorem tokenOf_litlen_token_shape (sym : Nat) :
    (∃ b, tokenOf .litlen sym = .literal b) ∨ tokenOf .litlen sym = .eob ∨
    (∃ base ex, tokenOf .litlen sym = .length base ex) ∨
    tokenOf .litlen sym = .invalid := by
  simp only [tokenOf]
  by_cases h1 : sym < 256
  · left
    rw [ite_eq_left h1]
    exact ⟨sym, rfl⟩
  · rw [ite_eq_right h1]
    by_cases h2 : (sym == 256) = true
    · right; left
      rw [ite_eq_left h2]
    · rw [ite_eq_right h2]
      by_cases h3 : sym ≤ 285
      · right; right; left
        rw [ite_eq_left h3]
        exact ⟨_, _, rfl⟩
      · right; right; right
        rw [ite_eq_right h3]

theorem readBitsLE_zero (r : BitR) : readBitsLE r 0 = some (0, r) := by
  rfl

private theorem fastPeek_none_after_decodeSym_extra
    (lens : List Nat) (hv : ValidCodeLengths lens) (kind : TableKind)
    (r : BitR) (hpeek : fastPeek lens kind r = none)
    (symD : Nat) (r_code : BitR)
    (hdec : decodeSym lens r = some (symD, r_code)) :
    readBitsLE r_code ((tokenOf kind symD).extraBits) = none := by
  obtain ⟨sym, l, hfs, hnotinv, hreadnone⟩ := fastPeek_none_spec lens kind r hpeek
  obtain ⟨hslen, hlposD, hl15, hlenSym, v0, r0, hread0, hrev0, hr0⟩ :=
    fastSymbol_sound lens r sym l hfs
  have hlpos : 0 < l := by omega
  have hdecSym := fastSymbol_decodeSym lens hv r sym l hfs
  have hsame := Option.some.inj (hdec.symm.trans hdecSym)
  have hpair := Prod.mk.inj hsame
  have hs : symD = sym := hpair.1
  have hr : r_code = cursorAt r.data (bitOffset r + l) := hpair.2
  subst symD
  subst r_code
  have hread0' : readBitsLE r l = some (v0, cursorAt r.data (bitOffset r + l)) := by
    rw [hr0] at hread0
    exact hread0
  have hnoneExtra : readBitsLE (cursorAt r.data (bitOffset r + l))
      ((tokenOf kind sym).extraBits) = none := by
    cases hx : readBitsLE (cursorAt r.data (bitOffset r + l))
        ((tokenOf kind sym).extraBits) with
    | none => rfl
    | some vr =>
        rcases vr with ⟨v, r'⟩
        obtain ⟨vv, rr, hcomb⟩ := readBitsLE_combine_exists r l
          ((tokenOf kind sym).extraBits) v0 v
          (cursorAt r.data (bitOffset r + l)) r' hlpos hread0' hx
        rw [hreadnone] at hcomb
        simp at hcomb
  exact hnoneExtra

theorem fastPeek_none_litlen_after_decodeSym
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (r : BitR) (hpeek : fastPeek lens .litlen r = none)
    (symD : Nat) (r_code : BitR)
    (hdec : decodeSym lens r = some (symD, r_code)) :
    257 ≤ symD ∧ symD ≤ 285 ∧
    readBitsLE r_code (lenExtra.getD (symD - 257) 0) = none := by
  have hextraNone := fastPeek_none_after_decodeSym_extra lens hv .litlen r hpeek symD r_code hdec
  obtain ⟨sym, l, hfs, hnotinv, hreadnone⟩ := fastPeek_none_spec lens .litlen r hpeek
  have hsame := Option.some.inj (hdec.symm.trans (fastSymbol_decodeSym lens hv r sym l hfs))
  have hpair := Prod.mk.inj hsame
  have hs : symD = sym := hpair.1
  have hr : r_code = cursorAt r.data (bitOffset r + l) := hpair.2
  subst symD
  subst r_code
  have hshape := tokenOf_litlen_token_shape sym
  rcases hshape with hlit | heob | hlen | hinv
  · rcases hlit with ⟨b, hbtok⟩
    rw [hbtok] at hextraNone
    simp [Token.extraBits, readBitsLE_zero] at hextraNone
  · rw [heob] at hextraNone
    simp [Token.extraBits, readBitsLE_zero] at hextraNone
  · rcases hlen with ⟨base, ex, hlenTok⟩
    have hlinfo := tokenOf_litlen_length hlenTok
    rcases hlinfo with ⟨hge, hle, hbase, hex⟩
    refine ⟨hge, hle, ?_⟩
    rw [← hex]
    simpa [hlenTok, Token.extraBits] using hextraNone
  · exact False.elim (hnotinv hinv)

theorem fastPeek_none_dist_after_decodeSym
    (lens : List Nat) (hv : ValidCodeLengths lens)
    (r : BitR) (hpeek : fastPeek lens .dist r = none)
    (symD : Nat) (r_code : BitR)
    (hdec : decodeSym lens r = some (symD, r_code)) :
    symD < 30 ∧ readBitsLE r_code (distExtra.getD symD 0) = none := by
  have hextraNone := fastPeek_none_after_decodeSym_extra lens hv .dist r hpeek symD r_code hdec
  obtain ⟨sym, l, hfs, hnotinv, hreadnone⟩ := fastPeek_none_spec lens .dist r hpeek
  have hsame := Option.some.inj (hdec.symm.trans (fastSymbol_decodeSym lens hv r sym l hfs))
  have hpair := Prod.mk.inj hsame
  have hs : symD = sym := hpair.1
  have hr : r_code = cursorAt r.data (bitOffset r + l) := hpair.2
  subst symD
  subst r_code
  have hdistTok : ∃ base ex, tokenOf .dist sym = .distance base ex := by
    by_cases h : sym < 30
    · refine ⟨distBase.getD sym 0, distExtra.getD sym 0, ?_⟩
      simp only [tokenOf]
      rw [ite_eq_left h]
    · exfalso
      simp only [tokenOf] at hnotinv
      rw [ite_eq_right h] at hnotinv
      exact hnotinv rfl
  rcases hdistTok with ⟨base, ex, htok⟩
  have hinfo := tokenOf_dist_distance htok
  rcases hinfo with ⟨hlt, hbase, hex⟩
  refine ⟨hlt, ?_⟩
  rw [← hex]
  simpa [htok, Token.extraBits] using hextraNone

theorem fastPeek_none_litlen_decodeSyms_none
    (litLens distLens : List Nat) (hvl : ValidCodeLengths litLens)
    (r : BitR) (o : List UInt8)
    (hpeek : fastPeek litLens .litlen r = none) :
    ∀ n, decodeSyms litLens distLens (n + 1) r o = none := by
  intro n
  rw [decodeSyms.eq_2]
  simp only [bind, Option.bind]
  cases hdec : decodeSym litLens r with
  | none => simp
  | some sr =>
      rcases sr with ⟨sym, r_code⟩
      have hinfo := fastPeek_none_litlen_after_decodeSym litLens hvl r hpeek sym r_code hdec
      rcases hinfo with ⟨hge, hle, hreadnone⟩
      have hnotlt : ¬ sym < 256 := by omega
      have hnotne : (sym == 256) = false := by
        simp only [beq_eq_false_iff_ne]
        omega
      have hlenBaseLen : lenBase.length = 29 := by decide
      have hli_not_ge : ¬ (sym - 257 ≥ lenBase.length) := by omega
      simp only [hnotlt, hnotne, Bool.false_eq_true, ↓reduceIte,
        hle, hreadnone, hli_not_ge]

theorem fastPeek_invalid_litlen_decodeSyms_none
    (litLens distLens : List Nat) (hvl : ValidCodeLengths litLens)
    (r : BitR) (o : List UInt8) (p : Peeked)
    (hpeek : fastPeek litLens .litlen r = some p) (htok : p.token = .invalid) :
    ∀ n, decodeSyms litLens distLens (n + 1) r o = none := by
  intro n
  rw [decodeSyms.eq_2]
  simp only [bind, Option.bind]
  have hcases := fastPeek_invalid_cases litLens .litlen r p hpeek htok
  rcases hcases with hnone | hinv
  · have hdec : decodeSym litLens r = none :=
      fastSymbol_none_decodeSym_none litLens hvl r hnone
    simp [hdec]
  · rcases hinv with ⟨sym, l, hfs, htokOf⟩
    have hbad := tokenOf_invalid_litlen htokOf
    have hdec := fastSymbol_decodeSym litLens hvl r sym l hfs
    have hnotlt : ¬ sym < 256 := by omega
    have hnotne : (sym == 256) = false := by
      simp only [beq_eq_false_iff_ne]
      omega
    have hnotle : ¬ sym ≤ 285 := by omega
    simp only [hdec, hnotlt, hnotne, Bool.false_eq_true, ↓reduceIte, hnotle]

theorem fastPeek_invalid_dist_branch
    (distLens : List Nat) (hvd : ValidCodeLengths distLens)
    (r : BitR) (p : Peeked)
    (hpeek : fastPeek distLens .dist r = some p) (htok : p.token = .invalid) :
    decodeSym distLens r = none ∨
    ∃ ds r3, decodeSym distLens r = some (ds, r3) ∧ ds ≥ distBase.length := by
  have hcases := fastPeek_invalid_cases distLens .dist r p hpeek htok
  rcases hcases with hnone | hinv
  · left
    exact fastSymbol_none_decodeSym_none distLens hvd r hnone
  · rcases hinv with ⟨sym, l, hfs, htokOf⟩
    right
    refine ⟨sym, cursorAt r.data (bitOffset r + l), fastSymbol_decodeSym distLens hvd r sym l hfs, ?_⟩
    have hdistLen : distBase.length = 30 := by decide
    simp only [tokenOf] at htokOf
    by_cases h : sym < 30
    · rw [ite_eq_left h] at htokOf
      simp at htokOf
    · rw [ite_eq_right h] at htokOf
      omega

theorem fastPeek_none_dist_do_none {α : Type}
    (distLens : List Nat) (hvd : ValidCodeLengths distLens)
    (rD : BitR) (hpeek : fastPeek distLens .dist rD = none)
    (cont : Nat → Nat → BitR → Option α) :
    (do
      let (ds, r3) ← decodeSym distLens rD
      if ds ≥ distBase.length then none else do
        let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
        cont ds dex r4) = none := by
  cases hdec : decodeSym distLens rD with
  | none =>
      change (do
        let (ds, r3) ← none
        if ds ≥ distBase.length then none else do
          let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
          cont ds dex r4) = none
      rfl
  | some sr =>
      rcases sr with ⟨ds, r3⟩
      have hinfo := fastPeek_none_dist_after_decodeSym distLens hvd rD hpeek ds r3 hdec
      rcases hinfo with ⟨hlt, hreadnone⟩
      have hdistLen : distBase.length = 30 := by decide
      have hnotge : ¬ (ds ≥ distBase.length) := by omega
      dsimp only [bind, Option.bind]
      rw [ite_eq_right hnotge]
      rw [hreadnone]

theorem fastPeek_invalid_dist_do_none {α : Type}
    (distLens : List Nat) (hvd : ValidCodeLengths distLens)
    (rD : BitR) (p : Peeked)
    (hpeek : fastPeek distLens .dist rD = some p) (htok : p.token = .invalid)
    (cont : Nat → Nat → BitR → Option α) :
    (do
      let (ds, r3) ← decodeSym distLens rD
      if ds ≥ distBase.length then none else do
        let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
        cont ds dex r4) = none := by
  have hb := fastPeek_invalid_dist_branch distLens hvd rD p hpeek htok
  rcases hb with hnone | hbad
  · rw [hnone]
    change (do
      let (ds, r3) ← none
      if ds ≥ distBase.length then none else do
        let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
        cont ds dex r4) = none
    rfl
  · rcases hbad with ⟨ds, r3, hdec, hge⟩
    rw [hdec]
    dsimp only [bind, Option.bind]
    rw [ite_eq_left hge]

theorem fastPeek_length_decodeSyms_reduce
    (litLens distLens : List Nat) (hvl : ValidCodeLengths litLens)
    (r : BitR) (o : List UInt8) (p : Peeked)
    (base extra n : Nat)
    (hpeek : fastPeek litLens .litlen r = some p)
    (hLenTok : p.token = .length base extra) :
    decodeSyms litLens distLens (n + 1) r o =
      (do
        let (ds, r3) ← decodeSym distLens p.after
        if ds ≥ distBase.length then none else do
          let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
          let D := distBase.getD ds 0 + dex
          let L := base + p.extraVal
          let more ← lzCopy o D L
          decodeSyms litLens distLens n r4 (o ++ more)) := by
  have hnotInvalid : p.token ≠ .invalid := by simp [hLenTok]
  obtain ⟨sym, l, v, hfs, hcode, htokOf, hdec, hread, htotal, hextra,
    hreadExtra, hafter⟩ := fastPeek_valid_decoded litLens hvl .litlen r p hpeek hnotInvalid
  have hlenInfo := tokenOf_litlen_length (by rw [htokOf, hLenTok])
  rcases hlenInfo with ⟨hge, hle, hbase, hextraLen⟩
  have htokenExtra : p.token.extraBits = extra := by
    rw [hLenTok]
    rfl
  have hreadExtraL : readBitsLE (cursorAt r.data (bitOffset r + l)) extra =
      some (p.extraVal, p.after) := by
    have h := hreadExtra
    rw [htokenExtra] at h
    exact h
  rw [decodeSyms.eq_2]
  simp only [bind, Option.bind]
  rw [hdec]
  dsimp only
  have hsym_not_lt : ¬ sym < 256 := by omega
  rw [ite_eq_right hsym_not_lt]
  have hsym_ne : (sym == 256) = false := by
    simp only [beq_eq_false_iff_ne]
    omega
  rw [hsym_ne]
  simp only [Bool.false_eq_true, ↓reduceIte]
  rw [ite_eq_left hle]
  have hlenBaseLen : lenBase.length = 29 := by decide
  have hli_not_ge : ¬ (sym - 257 ≥ lenBase.length) := by omega
  rw [ite_eq_right hli_not_ge]
  rw [hextraLen.symm, hreadExtraL]
  dsimp only
  rw [hbase.symm]

theorem fastPeek_none_dist_exact_none
    (litLens distLens : List Nat) (hvd : ValidCodeLengths distLens)
    (rD : BitR) (hpeek : fastPeek distLens .dist rD = none)
    (o : List UInt8) (Lval n : Nat) :
    (do
      let (ds, r3) ← decodeSym distLens rD
      if ds ≥ distBase.length then none else do
        let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
        let D := distBase.getD ds 0 + dex
        let more ← lzCopy o D Lval
        decodeSyms litLens distLens n r4 (o ++ more)) = none := by
  cases hdec : decodeSym distLens rD with
  | none =>
      change (do
        let (ds, r3) ← none
        if ds ≥ distBase.length then none else do
          let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
          let D := distBase.getD ds 0 + dex
          let more ← lzCopy o D Lval
          decodeSyms litLens distLens n r4 (o ++ more)) = none
      rfl
  | some sr =>
      rcases sr with ⟨ds, r3⟩
      have hinfo := fastPeek_none_dist_after_decodeSym distLens hvd rD hpeek ds r3 hdec
      rcases hinfo with ⟨hlt, hreadnone⟩
      have hdistLen : distBase.length = 30 := by decide
      have hnotge : ¬ (ds ≥ distBase.length) := by omega
      change (if ds ≥ distBase.length then none else do
          let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
          let D := distBase.getD ds 0 + dex
          let more ← lzCopy o D Lval
          decodeSyms litLens distLens n r4 (o ++ more)) = none
      rw [ite_eq_right hnotge]
      rw [hreadnone]
      change (do
        let (dex, r4) ← none
        let D := distBase.getD ds 0 + dex
        let more ← lzCopy o D Lval
        decodeSyms litLens distLens n r4 (o ++ more)) = none
      rfl

theorem fastPeek_invalid_dist_exact_none
    (litLens distLens : List Nat) (hvd : ValidCodeLengths distLens)
    (rD : BitR) (p : Peeked)
    (hpeek : fastPeek distLens .dist rD = some p) (htok : p.token = .invalid)
    (o : List UInt8) (Lval n : Nat) :
    (do
      let (ds, r3) ← decodeSym distLens rD
      if ds ≥ distBase.length then none else do
        let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
        let D := distBase.getD ds 0 + dex
        let more ← lzCopy o D Lval
        decodeSyms litLens distLens n r4 (o ++ more)) = none := by
  have hb := fastPeek_invalid_dist_branch distLens hvd rD p hpeek htok
  rcases hb with hnone | hbad
  · rw [hnone]
    change (do
      let (ds, r3) ← none
      if ds ≥ distBase.length then none else do
        let (dex, r4) ← readBitsLE r3 (distExtra.getD ds 0)
        let D := distBase.getD ds 0 + dex
        let more ← lzCopy o D Lval
        decodeSyms litLens distLens n r4 (o ++ more)) = none
    rfl
  · rcases hbad with ⟨ds, r3, hdec, hge⟩
    rw [hdec]
    dsimp only [bind, Option.bind]
    rw [ite_eq_left hge]

theorem fastNonLiteral_fail_decodeSyms_none
    (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens)
    (r : BitR) (o : List UInt8) (p : Peeked)
    (hpeek : fastPeek litLens .litlen r = some p)
    (hstep : fastNonLiteral litLens distLens o p = none)
    (hnotlit : ∀ b, p.token ≠ .literal b) :
    ∀ n, decodeSyms litLens distLens (n + 1) r o = none := by
  intro n
  have hshape := fastPeek_litlen_token_shape litLens r p hpeek
  rcases hshape with hlit | heob | hlen | hinv
  · rcases hlit with ⟨b, hbtok⟩
    exact False.elim (hnotlit b hbtok)
  · unfold fastNonLiteral at hstep
    rw [heob] at hstep
    simp at hstep
  · rcases hlen with ⟨base, extra, hLenTok⟩
    rw [fastPeek_length_decodeSyms_reduce litLens distLens hvl r o p base extra n
      hpeek hLenTok]
    unfold fastNonLiteral at hstep
    rw [hLenTok] at hstep
    dsimp only at hstep
    cases hDpeek : fastPeek distLens .dist p.after with
    | none =>
        exact fastPeek_none_dist_exact_none litLens distLens hvd p.after hDpeek o (base + p.extraVal) n
    | some pD =>
        rw [hDpeek] at hstep
        dsimp only at hstep
        have hshapeD := fastPeek_dist_token_shape distLens p.after pD hDpeek
        rcases hshapeD with hdist | hinvD
        · rcases hdist with ⟨baseD, extraD, htokD⟩
          rw [htokD] at hstep
          dsimp only at hstep
          cases hcopy : lzCopy o (baseD + pD.extraVal) (base + p.extraVal) with
          | none =>
              have hnotInvalidD : pD.token ≠ .invalid := by simp [htokD]
              obtain ⟨symD, lD, vD, hfsD, hcodeD, htokOfD, hdecD, hreadD,
                htotalD, hextraD, hreadExtraD, hafterD⟩ :=
                fastPeek_valid_decoded distLens hvd .dist p.after pD hDpeek hnotInvalidD
              have hdistInfo := tokenOf_dist_distance (by rw [htokOfD, htokD])
              rcases hdistInfo with ⟨hsymDlt, hbaseD, hextraDist⟩
              have htokenExtraD : pD.token.extraBits = extraD := by
                rw [htokD]
                rfl
              have hreadExtraD' : readBitsLE
                  (cursorAt p.after.data (bitOffset p.after + lD)) extraD =
                  some (pD.extraVal, pD.after) := by
                have h := hreadExtraD
                rw [htokenExtraD] at h
                exact h
              rw [hdecD]
              simp only [bind, Option.bind]
              have hdistLen : distBase.length = 30 := by decide
              have hnotgeD : ¬ (symD ≥ distBase.length) := by omega
              rw [ite_eq_right hnotgeD]
              rw [hextraDist.symm]
              rw [hreadExtraD']
              dsimp only
              rw [hbaseD.symm]
              rw [hcopy]
          | some more =>
              simp [hcopy] at hstep
        · exact fastPeek_invalid_dist_exact_none litLens distLens hvd p.after pD hDpeek hinvD o (base + p.extraVal) n
  · exact fastPeek_invalid_litlen_decodeSyms_none litLens distLens hvl r o p hpeek hinv n

theorem fastPeek_literal_then_fail
    (litLens distLens : List Nat) (hvl : ValidCodeLengths litLens)
    (r : BitR) (o : List UInt8) (p : Peeked) (b : Nat)
    (hpeek : fastPeek litLens .litlen r = some p)
    (htok : p.token = .literal b)
    (hnext : ∀ m,
      decodeSyms litLens distLens (m + 1) p.after (o ++ [UInt8.ofNat b]) = none) :
    ∀ n, decodeSyms litLens distLens (n + 1) r o = none := by
  intro n
  rw [fastPeek_literal_step litLens distLens hvl r o p b hpeek htok (n := n)]
  cases n with
  | zero => rfl
  | succ m => exact hnext m

theorem fastStep_fail_decodeSyms_none
    (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens)
    (r : BitR) (o : List UInt8)
    (hfail : fastStep litLens distLens r o = none) :
    ∀ n, decodeSyms litLens distLens (n + 1) r o = none := by
  unfold fastStep at hfail
  cases hpeek1 : fastPeek litLens .litlen r with
  | none =>
      exact fastPeek_none_litlen_decodeSyms_none litLens distLens hvl r o hpeek1
  | some p1 =>
      rw [hpeek1] at hfail
      dsimp only at hfail
      cases htok1 : p1.token with
      | literal b1 =>
          rw [htok1] at hfail
          dsimp only at hfail
          cases hpeek2 : fastPeek litLens .litlen p1.after with
          | none =>
              apply fastPeek_literal_then_fail litLens distLens hvl r o p1 b1
                hpeek1 htok1
              exact fastPeek_none_litlen_decodeSyms_none litLens distLens hvl
                p1.after (o ++ [UInt8.ofNat b1]) hpeek2
          | some p2 =>
              rw [hpeek2] at hfail
              dsimp only at hfail
              cases htok2 : p2.token with
              | literal b2 =>
                  rw [htok2] at hfail
                  dsimp only at hfail
                  cases hpeek3 : fastPeek litLens .litlen p2.after with
                  | none =>
                      apply fastPeek_literal_then_fail litLens distLens hvl r o p1 b1
                        hpeek1 htok1
                      apply fastPeek_literal_then_fail litLens distLens hvl
                        p1.after (o ++ [UInt8.ofNat b1]) p2 b2 hpeek2 htok2
                      exact fastPeek_none_litlen_decodeSyms_none litLens distLens hvl
                        p2.after (o ++ [UInt8.ofNat b1] ++ [UInt8.ofNat b2]) hpeek3
                  | some p3 =>
                      rw [hpeek3] at hfail
                      dsimp only at hfail
                      cases htok3 : p3.token with
                      | literal b3 =>
                          rw [htok3] at hfail
                          simp at hfail
                      | _ =>
                          rw [htok3] at hfail
                          dsimp only at hfail
                          have hNL : fastNonLiteral litLens distLens
                              (o ++ [UInt8.ofNat b1] ++ [UInt8.ofNat b2]) p3 = none := by
                            cases hv : fastNonLiteral litLens distLens
                                (o ++ [UInt8.ofNat b1] ++ [UInt8.ofNat b2]) p3 with
                            | none => rfl
                            | some res =>
                                rw [hv] at hfail
                                simp at hfail
                          have hnotlit3 : ∀ b, p3.token ≠ .literal b := by
                            intro b hb
                            rw [htok3] at hb
                            cases hb
                          apply fastPeek_literal_then_fail litLens distLens hvl r o p1 b1
                            hpeek1 htok1
                          apply fastPeek_literal_then_fail litLens distLens hvl
                            p1.after (o ++ [UInt8.ofNat b1]) p2 b2 hpeek2 htok2
                          exact fastNonLiteral_fail_decodeSyms_none litLens distLens
                            hvl hvd p2.after
                            (o ++ [UInt8.ofNat b1] ++ [UInt8.ofNat b2])
                            p3 hpeek3 hNL hnotlit3
              | _ =>
                  rw [htok2] at hfail
                  dsimp only at hfail
                  have hNL : fastNonLiteral litLens distLens
                      (o ++ [UInt8.ofNat b1]) p2 = none := by
                    cases hv : fastNonLiteral litLens distLens
                        (o ++ [UInt8.ofNat b1]) p2 with
                    | none => rfl
                    | some res =>
                        rw [hv] at hfail
                        simp at hfail
                  have hnotlit2 : ∀ b, p2.token ≠ .literal b := by
                    intro b hb
                    rw [htok2] at hb
                    cases hb
                  apply fastPeek_literal_then_fail litLens distLens hvl r o p1 b1
                    hpeek1 htok1
                  exact fastNonLiteral_fail_decodeSyms_none litLens distLens hvl hvd
                    p1.after (o ++ [UInt8.ofNat b1]) p2 hpeek2 hNL hnotlit2
      | _ =>
          rw [htok1] at hfail
          dsimp only at hfail
          have hnotlit1 : ∀ b, p1.token ≠ .literal b := by
            intro b hb
            rw [htok1] at hb
            cases hb
          exact fastNonLiteral_fail_decodeSyms_none litLens distLens hvl hvd r o p1
            hpeek1 hfail hnotlit1

def StepResult.steps : StepResult → Nat
  | .done _ _ s => s
  | .cont _ _ s => s

theorem addSteps_steps (res : StepResult) (n : Nat) :
    (res.addSteps n).steps = n + res.steps := by
  cases res <;> rfl

theorem fastNonLiteral_steps_le_one (litLens distLens : List Nat)
    (o : List UInt8) (p : Peeked) (res : StepResult)
    (h : fastNonLiteral litLens distLens o p = some res) :
    res.steps ≤ 1 := by
  unfold fastNonLiteral at h
  cases htok : p.token with
  | eob =>
      rw [htok] at h
      simp only [Option.some.injEq] at h
      subst res
      simp [StepResult.steps]
  | length base ex =>
      rw [htok] at h
      dsimp only at h
      cases hD : fastPeek distLens .dist p.after with
      | none => simp [hD] at h
      | some pD =>
          rw [hD] at h
          dsimp only at h
          cases htokD : pD.token with
          | distance baseD extraD =>
              rw [htokD] at h
              dsimp only at h
              cases hcopy : lzCopy o (baseD + pD.extraVal) (base + p.extraVal) with
              | none => simp [hcopy] at h
              | some more =>
                  rw [hcopy] at h
                  simp only [Option.some.injEq] at h
                  subst res
                  simp [StepResult.steps]
          | _ =>
              rw [htokD] at h
              simp at h
  | _ =>
      rw [htok] at h
      simp at h

theorem fastStep_steps_le_three (litLens distLens : List Nat)
    (r : BitR) (o : List UInt8) (res : StepResult)
    (h : fastStep litLens distLens r o = some res) :
    res.steps ≤ 3 := by
  unfold fastStep at h
  cases hpeek1 : fastPeek litLens .litlen r with
  | none => simp [hpeek1] at h
  | some p1 =>
      rw [hpeek1] at h
      dsimp only at h
      cases htok1 : p1.token with
      | literal b1 =>
          rw [htok1] at h
          dsimp only at h
          cases hpeek2 : fastPeek litLens .litlen p1.after with
          | none => simp [hpeek2] at h
          | some p2 =>
              rw [hpeek2] at h
              dsimp only at h
              cases htok2 : p2.token with
              | literal b2 =>
                  rw [htok2] at h
                  dsimp only at h
                  cases hpeek3 : fastPeek litLens .litlen p2.after with
                  | none => simp [hpeek3] at h
                  | some p3 =>
                      rw [hpeek3] at h
                      dsimp only at h
                      cases htok3 : p3.token with
                      | literal b3 =>
                          rw [htok3] at h
                          simp only [Option.some.injEq] at h
                          subst res
                          simp [StepResult.steps]
                      | _ =>
                          rw [htok3] at h
                          dsimp only at h
                          cases hNL : fastNonLiteral litLens distLens
                              ((o ++ [UInt8.ofNat b1]) ++ [UInt8.ofNat b2]) p3 with
                          | none => rw [hNL] at h
                                    simp at h
                          | some res0 =>
                              rw [hNL, Option.map_some] at h
                              simp only [Option.some.injEq] at h
                              subst res
                              have hle := fastNonLiteral_steps_le_one litLens distLens
                                ((o ++ [UInt8.ofNat b1]) ++ [UInt8.ofNat b2]) p3 res0 hNL
                              rw [addSteps_steps]
                              omega
              | _ =>
                  rw [htok2] at h
                  dsimp only at h
                  cases hNL : fastNonLiteral litLens distLens
                      (o ++ [UInt8.ofNat b1]) p2 with
                  | none => simp [hNL] at h
                  | some res0 =>
                      rw [hNL, Option.map_some] at h
                      simp only [Option.some.injEq] at h
                      subst res
                      have hle := fastNonLiteral_steps_le_one litLens distLens
                        (o ++ [UInt8.ofNat b1]) p2 res0 hNL
                      rw [addSteps_steps]
                      omega
      | _ =>
          rw [htok1] at h
          dsimp only at h
          have hle := fastNonLiteral_steps_le_one litLens distLens o p1 res h
          exact hle.trans (by decide)

theorem fastStep_cont_gt_one_first_literal
    (litLens distLens : List Nat) (r : BitR) (o : List UInt8)
    (o1 : List UInt8) (r1 : BitR) (s : Nat)
    (hstep : fastStep litLens distLens r o = some (.cont o1 r1 s))
    (hs : 1 < s) :
    ∃ p1 b1, fastPeek litLens .litlen r = some p1 ∧ p1.token = .literal b1 := by
  unfold fastStep at hstep
  cases hpeek1 : fastPeek litLens .litlen r with
  | none => simp [hpeek1] at hstep
  | some p1 =>
      rw [hpeek1] at hstep
      dsimp only at hstep
      cases htok1 : p1.token with
      | literal b1 => exact ⟨p1, b1, rfl, htok1⟩
      | _ =>
          rw [htok1] at hstep
          dsimp only at hstep
          cases hNL : fastNonLiteral litLens distLens o p1 with
          | none => simp [hNL] at hstep
          | some res0 =>
              rw [hNL] at hstep
              simp only [Option.some.injEq] at hstep
              have hle := fastNonLiteral_steps_le_one litLens distLens o p1 res0 hNL
              have hsEq : res0.steps = s := by
                rw [hstep]
                rfl
              omega

theorem fastStep_cont_gt_two_first_two_literals
    (litLens distLens : List Nat) (r : BitR) (o : List UInt8)
    (o1 : List UInt8) (r1 : BitR) (s : Nat)
    (hstep : fastStep litLens distLens r o = some (.cont o1 r1 s))
    (hs : 2 < s) :
    ∃ p1 b1 p2 b2,
      fastPeek litLens .litlen r = some p1 ∧ p1.token = .literal b1 ∧
      fastPeek litLens .litlen p1.after = some p2 ∧ p2.token = .literal b2 := by
  unfold fastStep at hstep
  cases hpeek1 : fastPeek litLens .litlen r with
  | none => simp [hpeek1] at hstep
  | some p1 =>
      rw [hpeek1] at hstep
      dsimp only at hstep
      cases htok1 : p1.token with
      | literal b1 =>
          rw [htok1] at hstep
          dsimp only at hstep
          cases hpeek2 : fastPeek litLens .litlen p1.after with
          | none => simp [hpeek2] at hstep
          | some p2 =>
              rw [hpeek2] at hstep
              dsimp only at hstep
              cases htok2 : p2.token with
              | literal b2 => exact ⟨p1, b1, p2, b2, rfl, htok1, hpeek2, htok2⟩
              | _ =>
                  rw [htok2] at hstep
                  dsimp only at hstep
                  cases hNL : fastNonLiteral litLens distLens
                      (o ++ [UInt8.ofNat b1]) p2 with
                  | none => simp [hNL] at hstep
                  | some res0 =>
                      rw [hNL, Option.map_some] at hstep
                      simp only [Option.some.injEq] at hstep
                      have hle := fastNonLiteral_steps_le_one litLens distLens
                        (o ++ [UInt8.ofNat b1]) p2 res0 hNL
                      have hsEq := congrArg StepResult.steps hstep
                      rw [addSteps_steps] at hsEq
                      change 1 + res0.steps = s at hsEq
                      omega
      | _ =>
          rw [htok1] at hstep
          dsimp only at hstep
          cases hNL : fastNonLiteral litLens distLens o p1 with
          | none => simp [hNL] at hstep
          | some res0 =>
              rw [hNL] at hstep
              simp only [Option.some.injEq] at hstep
              have hle := fastNonLiteral_steps_le_one litLens distLens o p1 res0 hNL
              have hsEq : res0.steps = s := by
                rw [hstep]
                rfl
              omega

theorem fastRun_sound_failed (litLens distLens : List Nat)
    (hvl : ValidCodeLengths litLens) (hvd : ValidCodeLengths distLens) :
    ∀ (fuel : Nat) (r : BitR) (o : List UInt8),
      fastRun litLens distLens fuel r o = .failed →
      ∀ f, 1 ≤ f → decodeSyms litLens distLens f r o = none := by
  intro fuel
  induction fuel with
  | zero =>
      intro r o h
      simp [fastRun] at h
  | succ fr ih =>
      intro r o h
      unfold fastRun at h
      cases hstep : fastStep litLens distLens r o with
      | none =>
          intro f hf
          have hf' := fastStep_fail_decodeSyms_none litLens distLens hvl hvd r o hstep (f - 1)
          have hfeq : f - 1 + 1 = f := by omega
          rwa [hfeq] at hf'
      | some res =>
          rw [hstep] at h
          cases res with
          | done o1 r1 s => simp at h
          | cont o1 r1 s =>
              have htail : fastRun litLens distLens fr r1 o1 = .failed := h
              have hnext := ih r1 o1 htail
              have hsle : s ≤ 3 := by
                have h := fastStep_steps_le_three litLens distLens r o
                  (.cont o1 r1 s) hstep
                simpa [StepResult.steps] using h
              have hspec := fastStep_spec litLens distLens hvl hvd r o
                (.cont o1 r1 s) hstep
              intro f hf
              by_cases hle : s ≤ f
              · let m := f - s
                have hmEq : f = s + m := by omega
                rw [hmEq, hspec m]
                cases m with
                | zero => rfl
                | succ m0 =>
                    exact hnext (m0 + 1) (by omega)
              · have hsgt1 : 1 < s := by omega
                have hone := fastStep_cont_gt_one_first_literal litLens distLens r o
                  o1 r1 s hstep hsgt1
                rcases hone with ⟨p1, b1, hp1, hb1⟩
                by_cases hsgt2 : 2 < s
                · have htwo := fastStep_cont_gt_two_first_two_literals litLens distLens
                    r o o1 r1 s hstep hsgt2
                  rcases htwo with ⟨p1', b1', p2, b2, hp1', hb1', hp2, hb2⟩
                  have hf_cases : f = 1 ∨ f = 2 := by omega
                  rcases hf_cases with hf1 | hf2
                  · subst f
                    rw [fastPeek_literal_step litLens distLens hvl r o p1' b1' hp1' hb1' (n := 0)]
                    rfl
                  · subst f
                    rw [fastPeek_literal_step litLens distLens hvl r o p1' b1' hp1' hb1' (n := 1)]
                    rw [fastPeek_literal_step litLens distLens hvl p1'.after
                      (o ++ [UInt8.ofNat b1']) p2 b2 hp2 hb2 (n := 0)]
                    rfl
                · have hs2 : s = 2 := by omega
                  have hf1 : f = 1 := by omega
                  subst f
                  rw [fastPeek_literal_step litLens distLens hvl r o p1 b1 hp1 hb1 (n := 0)]
                  rfl

end Exr.DeflateFast
