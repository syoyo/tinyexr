/-
  TinyEXR - physical bit-buffer model for the DEFLATE fast decode loop.

  Models the in-tree fast loop's 64-bit bit buffer, byte position and modulo-64
  bit count (`DFL_REFILL`, `DFL_CONSUME`). Proves that refill and consume
  preserve a stream-window invariant and that the bit buffer's low bits are
  always the next stream bits of the exact `BitR` cursor at the logical bit
  offset, including the little-endian 8-byte prefetch and packed consume
  arithmetic.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.DeflateFast
import Mathlib.Tactic

namespace Exr.DeflateFast

set_option linter.unusedVariables false

/-- Physical fast-loop bit buffer: low 64 bits, modulo-64 valid count and next
    unread byte position (`pos` is byte-aligned; `off + cnt = pos * 8`). -/
structure FastBuf where
  bits : Nat
  cnt : Nat
  pos : Nat
  deriving Repr

/-- Little-endian 64-bit load at a byte position (the fast loop's
    `dfl_load64`, as the exact bit reader's next 64 bits). -/
def load64 (data : List UInt8) (pos : Nat) : Nat :=
  readValueFrom data (pos * 8) 64

/-- The fast-loop refill macro: load eight bytes at `pos`, shift into the low
    buffer by `cnt & 63`, advance `pos` by `7 - ((cnt >> 3) & 7)` and set the
    low six-bit count via `cnt |= 56`. -/
def bufRefill (data : List UInt8) (buf : FastBuf) : FastBuf :=
  { bits := (buf.bits ||| (load64 data buf.pos <<< (buf.cnt &&& 63))) % 2^64,
    cnt := buf.cnt ||| 56,
    pos := buf.pos + (7 - ((buf.cnt >>> 3) &&& 7)) }

/-- The fast-loop consume macro: shift right by `x & 63`, subtract the entry
    modulo the low six count bits, and keep `pos`. -/
def bufConsume (buf : FastBuf) (x : Nat) : FastBuf :=
  { bits := (buf.bits >>> (x &&& 63)) % 2^64,
    cnt := (buf.cnt + 64 - (x &&& 63)) % 64,
    pos := buf.pos }

/-- Logical stream-window invariant at absolute bit offset `off`: `cnt` valid
    low bits ending at byte `pos`, and the whole `bits` value is some prefix
    window of the stream at `off` (width `w ≤ 64`). -/
def BufInv (data : List UInt8) (buf : FastBuf) (off : Nat) : Prop :=
  off + buf.cnt = buf.pos * 8 ∧
  buf.cnt < 64 ∧
  ∃ w, w ≤ 64 ∧ buf.cnt ≤ w ∧ buf.bits = readValueFrom data off w

/-- `readValueFrom` observes the stream bit at absolute offset `off + i`. -/
theorem readValueFrom_bit (data : List UInt8) (off n i : Nat) (hi : i < n) :
    (readValueFrom data off n / 2^i) % 2 = dataBit data (off + i) := by
  have hlen : n = i + (n - i) := by omega
  rw [hlen, readValueFrom_div]
  have hpos : 0 < n - i := by omega
  cases hsub : n - i with
  | zero => omega
  | succ m =>
      unfold readValueFrom
      rw [Nat.mul_comm 2 (readValueFrom data (off + i + 1) m)]
      rw [Nat.add_mul_mod_self_right]
      rw [Nat.mod_eq_of_lt (dataBit_lt_two data (off + i))]

theorem readValueFrom_testBit (data : List UInt8) (off n i : Nat) (hi : i < n) :
    (readValueFrom data off n).testBit i = (dataBit data (off + i) == 1) := by
  rw [Nat.testBit_eq_decide_div_mod_eq, readValueFrom_bit data off n i hi]
  by_cases h : dataBit data (off + i) = 1
  · simp [h]
  · have h0 : dataBit data (off + i) = 0 := by
      have hb := dataBit_lt_two data (off + i)
      omega
    simp [h0]

private theorem testBit_lt_of_lt_two_pow {x n i : Nat}
    (hx : x < 2^n) (hi : n ≤ i) : x.testBit i = false := by
  apply Nat.testBit_lt_two_pow
  exact lt_of_lt_of_le hx (Nat.pow_le_pow_right (by decide) hi)

private theorem and63_of_lt64 (x : Nat) (hx : x < 64) : x &&& 63 = x := by
  rw [show (63 : Nat) = 2^6 - 1 by decide]
  rw [Nat.and_two_pow_sub_one_eq_mod, Nat.mod_eq_of_lt (by omega)]

private theorem or56_of_lt64 (x : Nat) (hx : x < 64) :
    x ||| 56 = 56 + x % 8 := by
  interval_cases x <;> decide

private theorem shift3_and7_of_lt64 (x : Nat) (hx : x < 64) :
    (x >>> 3) &&& 7 = x / 8 := by
  interval_cases x <;> decide

private theorem readValueFrom_or_shift_eq (data : List UInt8) (off w cnt pos : Nat)
    (hw : w ≤ 64) (hcnt : cnt < 64) (hcw : cnt ≤ w)
    (hpos : off + cnt = pos * 8) :
    ((readValueFrom data off w |||
      (readValueFrom data (pos * 8) 64 <<< cnt)) % 2^64) =
    readValueFrom data off 64 := by
  apply Nat.eq_of_testBit_eq
  intro i
  by_cases hi64 : i < 64
  · have hmod : (((readValueFrom data off w |||
        (readValueFrom data (pos * 8) 64 <<< cnt)) % 2^64).testBit i) =
        ((readValueFrom data off w |||
          (readValueFrom data (pos * 8) 64 <<< cnt)).testBit i) := by
      rw [Nat.testBit_mod_two_pow]
      simp [hi64]
    rw [hmod, Nat.testBit_or]
    by_cases hlt : i < cnt
    · have hshift : (readValueFrom data (pos * 8) 64 <<< cnt).testBit i = false := by
        rw [Nat.testBit_shiftLeft]
        simp [show ¬ i ≥ cnt by omega]
      rw [hshift, Bool.or_false]
      rw [readValueFrom_testBit data off w i (by omega)]
      rw [readValueFrom_testBit data off 64 i hi64]
    · have hshift : (readValueFrom data (pos * 8) 64 <<< cnt).testBit i =
          (readValueFrom data (pos * 8) 64).testBit (i - cnt) := by
        rw [Nat.testBit_shiftLeft]
        simp [show i ≥ cnt by omega]
      rw [hshift]
      have hposbit : pos * 8 + (i - cnt) = off + i := by omega
      have hBbit : (readValueFrom data (pos * 8) 64).testBit (i - cnt) =
          (dataBit data (off + i) == 1) := by
        rw [readValueFrom_testBit data (pos * 8) 64 (i - cnt) (by omega)]
        rw [hposbit]
      rw [hBbit]
      by_cases hiw : i < w
      · have hAbit : (readValueFrom data off w).testBit i =
            (dataBit data (off + i) == 1) :=
          readValueFrom_testBit data off w i hiw
        rw [hAbit, readValueFrom_testBit data off 64 i hi64]
        cases (dataBit data (off + i) == 1) <;> simp
      · have hAbit : (readValueFrom data off w).testBit i = false :=
          testBit_lt_of_lt_two_pow (readValueFrom_lt data off w) (by omega)
        rw [hAbit, readValueFrom_testBit data off 64 i hi64]
        simp
  · have hleft : (((readValueFrom data off w |||
        (readValueFrom data (pos * 8) 64 <<< cnt)) % 2^64).testBit i) = false :=
      testBit_lt_of_lt_two_pow (Nat.mod_lt _ (Nat.two_pow_pos 64)) (by omega)
    have hright : (readValueFrom data off 64).testBit i = false :=
      testBit_lt_of_lt_two_pow (readValueFrom_lt data off 64) (by omega)
    rw [hleft, hright]

theorem bufInv_refill (data : List UInt8) (buf : FastBuf) (off : Nat)
    (h : BufInv data buf off) (hpos : buf.pos + 8 ≤ data.length) :
    BufInv data (bufRefill data buf) off ∧
    (bufRefill data buf).bits = readValueFrom data off 64 := by
  rcases h with ⟨hoff, hcnt, w, hw, hcw, hbits⟩
  have hbitsEq := readValueFrom_or_shift_eq data off w buf.cnt buf.pos
    hw hcnt hcw hoff
  have hnewbits : (bufRefill data buf).bits = readValueFrom data off 64 := by
    unfold bufRefill
    dsimp only
    rw [hbits, and63_of_lt64 buf.cnt hcnt]
    simpa [load64] using hbitsEq
  have hor := or56_of_lt64 buf.cnt hcnt
  have hq := shift3_and7_of_lt64 buf.cnt hcnt
  have hcntlt : buf.cnt ||| 56 < 64 := by
    rw [hor]
    have hm := Nat.mod_lt buf.cnt (by decide : 0 < 8)
    omega
  have hoff' : off + (buf.cnt ||| 56) =
      (buf.pos + (7 - ((buf.cnt >>> 3) &&& 7))) * 8 := by
    rw [hor, hq]
    have hdecomp := Nat.div_add_mod buf.cnt 8
    rw [Nat.mul_comm 8 (buf.cnt / 8)] at hdecomp
    have hm := Nat.mod_lt buf.cnt (by decide : 0 < 8)
    have hqle : buf.cnt / 8 ≤ 7 := by omega
    omega
  have hcntle64 : (bufRefill data buf).cnt ≤ 64 := by
    change (buf.cnt ||| 56) ≤ 64
    omega
  refine ⟨⟨hoff', hcntlt, 64, by decide, hcntle64, hnewbits⟩, hnewbits⟩


private theorem sub_mod64_of_le (c k : Nat) (hc : c < 64) (hk : k ≤ c) :
    (c + 64 - k) % 64 = c - k := by
  have hlt : c - k < 64 := by omega
  have heq : c + 64 - k = (c - k) + 64 := by omega
  rw [heq]
  calc
    ((c - k) + 64) % 64 = ((c - k) + 1 * 64) % 64 := by rw [Nat.one_mul]
    _ = (c - k) % 64 := Nat.add_mul_mod_self_right (c - k) 1 64
    _ = c - k := Nat.mod_eq_of_lt hlt

/-- Fast-loop consume preserves the stream-window invariant and yields the
    exact stream window starting `x & 63` bits later. -/
theorem bufInv_consume (data : List UInt8) (buf : FastBuf) (off x : Nat)
    (h : BufInv data buf off) (hk : x &&& 63 ≤ buf.cnt) :
    BufInv data (bufConsume buf x) (off + (x &&& 63)) ∧
    ∃ w' ≤ 64, (bufConsume buf x).bits = readValueFrom data (off + (x &&& 63)) w' := by
  rcases h with ⟨hoff, hcnt, w, hw, hcw, hbits⟩
  let k := x &&& 63
  have hk_le_w : k ≤ w := le_trans hk hcw
  have hk_lt64 : k < 64 := by
    have hand : x &&& 63 = x % 64 := by
      rw [show (63 : Nat) = 2^6 - 1 by decide]
      exact Nat.and_two_pow_sub_one_eq_mod x 6
    rw [show k = x &&& 63 from rfl, hand]
    exact Nat.mod_lt x (by decide : 0 < 64)
  have hshift_eq : buf.bits >>> k = readValueFrom data (off + k) (w - k) := by
    rw [Nat.shiftRight_eq_div_pow, hbits]
    have hwdecomp : w = k + (w - k) := by omega
    conv_lhs => rw [hwdecomp, readValueFrom_div]
  have hlt64 : readValueFrom data (off + k) (w - k) < 2^64 := by
    exact lt_of_lt_of_le (readValueFrom_lt data (off + k) (w - k))
      (Nat.pow_le_pow_right (by decide) (by omega))
  have hbitsNew : (bufConsume buf x).bits = readValueFrom data (off + k) (w - k) := by
    unfold bufConsume
    dsimp only
    rw [show x &&& 63 = k from rfl, hshift_eq, Nat.mod_eq_of_lt hlt64]
  have hcntNew : (bufConsume buf x).cnt = buf.cnt - k := by
    unfold bufConsume
    dsimp only
    rw [show x &&& 63 = k from rfl]
    exact sub_mod64_of_le buf.cnt k hcnt hk
  have hcntNewLt : (bufConsume buf x).cnt < 64 := by
    rw [hcntNew]; omega
  have hoffNew : off + k + (bufConsume buf x).cnt =
      (bufConsume buf x).pos * 8 := by
    rw [hcntNew]
    unfold bufConsume
    dsimp only
    omega
  have hcntLeW : (bufConsume buf x).cnt ≤ w - k := by
    rw [hcntNew]; omega
  have hbitsInv : (bufConsume buf x).bits = readValueFrom data (off + k) (w - k) := hbitsNew
  refine ⟨⟨hoffNew, hcntNewLt, w - k, by omega, hcntLeW, hbitsInv⟩,
    ⟨w - k, by omega, hbitsInv⟩⟩

/-- The low `n` bits of the physical buffer equal the next `n` stream bits. -/
theorem buf_low_bits_eq (data : List UInt8) (buf : FastBuf) (off n : Nat)
    (h : BufInv data buf off) (hn : n ≤ buf.cnt) :
    buf.bits % 2^n = readValueFrom data off n := by
  rcases h with ⟨_, _, w, hw, hcw, hbits⟩
  have hnw : n ≤ w := le_trans hn hcw
  have hwEq : w = n + (w - n) := by omega
  rw [hbits, hwEq, readValueFrom_mod]

/-- The masked table index (`bits & (2^n - 1)`) is the exact next `n` bits. -/
theorem buf_index_eq (data : List UInt8) (buf : FastBuf) (off n : Nat)
    (h : BufInv data buf off) (hn : n ≤ buf.cnt) :
    buf.bits &&& (2^n - 1) = readValueFrom data off n := by
  rw [Nat.and_two_pow_sub_one_eq_mod]
  exact buf_low_bits_eq data buf off n h hn

/-- Reading `n` buffered bits from the corresponding exact `BitR` cursor
    yields the same low-bit value and cursor. -/
theorem buf_readBits_eq (data : List UInt8) (buf : FastBuf) (off n : Nat)
    (h : BufInv data buf off) (hn : n ≤ buf.cnt)
    (hbound : off + n ≤ data.length * 8) :
    readBitsLE (cursorAt data off) n =
      some (buf.bits % 2^n, cursorAt data (off + n)) := by
  have hb : (cursorAt data off).bit < 8 := cursorAt_bit_lt data off
  have ho : bitOffset (cursorAt data off) = off := bitOffset_cursorAt data off
  have hread := readBitsLE_eq (cursorAt data off) n hb (by rw [ho]; exact hbound)
  rw [ho] at hread
  have hcdata : (cursorAt data off).data = data := rfl
  rw [hcdata] at hread
  rw [hread, buf_low_bits_eq data buf off n h hn]

/-- The physical packed-entry extra extraction (mask total bits then shift by
    the code length) equals the exact stream's extra-bit value. -/
theorem buf_extra_eq (data : List UInt8) (buf : FastBuf) (off codeLen extra : Nat)
    (h : BufInv data buf off)
    (htotal : codeLen + extra ≤ buf.cnt) :
    ((buf.bits &&& (2^(codeLen + extra) - 1)) >>> codeLen) =
      readValueFrom data (off + codeLen) extra := by
  have htotal_le : codeLen + extra ≤ buf.cnt := htotal
  rw [show (2^(codeLen + extra) - 1 : Nat) = 2^(codeLen + extra) - 1 from rfl]
  rw [Nat.and_two_pow_sub_one_eq_mod]
  rw [buf_low_bits_eq data buf off (codeLen + extra) h htotal_le]
  rw [Nat.shiftRight_eq_div_pow, readValueFrom_div]


/-- Bitwise OR of a low `cnt`-bit value and a value shifted left by `cnt` is
    disjoint addition (no overlapping 1 bits). -/
private theorem or_shift_eq_add (x b cnt : Nat) (hx : x < 2^cnt) :
    x ||| (b <<< cnt) = x + (b <<< cnt) := by
  apply Nat.eq_of_testBit_eq
  intro i
  rw [Nat.testBit_or]
  by_cases hi : i < cnt
  · have hshift : (b <<< cnt).testBit i = false := by
      rw [Nat.testBit_shiftLeft]
      simp [show ¬ i ≥ cnt by omega]
    rw [hshift, Bool.or_false]
    have hR : (x + (b <<< cnt)).testBit i = x.testBit i := by
      rw [Nat.testBit_eq_decide_div_mod_eq, Nat.testBit_eq_decide_div_mod_eq,
        Nat.shiftLeft_eq]
      have hpow : 2^cnt = 2^i * 2^(cnt - i) := by
        rw [← Nat.pow_add]
        congr 1
        omega
      have hdiv : (x + b * 2^cnt) / 2^i =
          x / 2^i + b * 2^(cnt - i) := by
        have hmul : b * 2^cnt = (b * 2^(cnt - i)) * 2^i := by
          rw [hpow]
          ring
        rw [hmul]
        exact Nat.add_mul_div_right x (b * 2^(cnt - i)) (Nat.two_pow_pos i)
      rw [hdiv]
      have hci : 1 ≤ cnt - i := by omega
      have hpow2 : 2^(cnt - i) = 2 * 2^(cnt - i - 1) := by
        have hm : cnt - i = (cnt - i - 1) + 1 := by omega
        calc
          2^(cnt - i) = 2^((cnt - i - 1) + 1) := congrArg (fun k => 2^k) hm
          _ = 2^(cnt - i - 1) * 2 := Nat.pow_succ 2 (cnt - i - 1)
          _ = 2 * 2^(cnt - i - 1) := Nat.mul_comm _ _
      have hterm : b * 2^(cnt - i) = (b * 2^(cnt - i - 1)) * 2 := by
        rw [hpow2]
        ring
      rw [hterm, Nat.add_mul_mod_self_right]
    exact hR.symm
  · have hx0 : x.testBit i = false :=
      testBit_lt_of_lt_two_pow hx (by omega)
    have hshift : (b <<< cnt).testBit i = b.testBit (i - cnt) := by
      rw [Nat.testBit_shiftLeft]
      simp [show i ≥ cnt by omega]
    rw [hx0, hshift, Bool.false_or]
    have hR : (x + (b <<< cnt)).testBit i = b.testBit (i - cnt) := by
      rw [Nat.testBit_eq_decide_div_mod_eq, Nat.testBit_eq_decide_div_mod_eq,
        Nat.shiftLeft_eq]
      have hden : 2^i = 2^cnt * 2^(i - cnt) := by
        rw [← Nat.pow_add]
        congr 1
        omega
      rw [hden]
      have hdiv_div : (x + b * 2^cnt) / (2^cnt * 2^(i - cnt)) =
          ((x + b * 2^cnt) / 2^cnt) / 2^(i - cnt) := by
        rw [Nat.div_div_eq_div_mul]
      rw [hdiv_div]
      have hdivcnt : (x + b * 2^cnt) / 2^cnt = b := by
        rw [Nat.add_mul_div_right x b (Nat.two_pow_pos cnt),
          Nat.div_eq_of_lt hx, Nat.zero_add]
      rw [hdivcnt]
    exact hR.symm

/-- Exact-decoder `br_fill` state: valid prefix up to `cnt ≤ 64` bits ending
    at byte position `pos`. Unlike `BufInv`, `br_fill` may leave `cnt = 64`. -/
def BrFillInv (data : List UInt8) (bits cnt pos off : Nat) : Prop :=
  cnt ≤ 64 ∧ off + cnt = pos * 8 ∧ bits = readValueFrom data off cnt

theorem brFillInv_init (data : List UInt8) : BrFillInv data 0 0 0 0 := by
  unfold BrFillInv readValueFrom
  decide

private theorem brFillInv_loadByte (data : List UInt8) (bits cnt pos off : Nat)
    (h : BrFillInv data bits cnt pos off) (hcnt : cnt ≤ 56)
    (hpos : pos < data.length) :
    BrFillInv data
      (bits ||| (readValueFrom data (pos * 8) 8 <<< cnt))
      (cnt + 8) (pos + 1) off := by
  rcases h with ⟨hcnt64, hoff, hbits⟩
  have hbyte : readValueFrom data (pos * 8) 8 =
      readValueFrom data (off + cnt) 8 := by rw [hoff]
  have hdisj : bits ||| (readValueFrom data (pos * 8) 8 <<< cnt) =
      bits + (readValueFrom data (pos * 8) 8 <<< cnt) := by
    apply or_shift_eq_add
    rw [hbits]
    exact readValueFrom_lt data off cnt
  have hconcat : readValueFrom data off (cnt + 8) =
      readValueFrom data off cnt + 2^cnt * readValueFrom data (off + cnt) 8 :=
    readValueFrom_append data off cnt 8
  refine ⟨by omega, by omega, ?_⟩
  rw [hdisj, hbits, hbyte, hconcat]
  simp [Nat.shiftLeft_eq, Nat.mul_comm]

/-- Model of `br_fill` with a bounded step budget. -/
def brFillAux (data : List UInt8) : Nat → Nat → Nat → Nat →
    Option (Nat × Nat × Nat)
  | 0, bits, cnt, pos =>
      if cnt > 56 then some (bits, cnt, pos) else none
  | fuel + 1, bits, cnt, pos =>
      if cnt > 56 then some (bits, cnt, pos)
      else if pos < data.length then
        brFillAux data fuel
          (bits ||| (readValueFrom data (pos * 8) 8 <<< cnt))
          (cnt + 8) (pos + 1)
      else none

/-- Nine steps suffice for any starting `cnt ≤ 64` (`8` bytes to reach >56). -/
def brFill (data : List UInt8) (bits cnt pos : Nat) :
    Option (Nat × Nat × Nat) :=
  brFillAux data 9 bits cnt pos

private theorem brFillAux_preserves (data : List UInt8) :
    ∀ (fuel bits cnt pos off : Nat),
      BrFillInv data bits cnt pos off →
      ∀ b c p,
        brFillAux data fuel bits cnt pos = some (b, c, p) →
          BrFillInv data b c p off := by
  intro fuel
  induction fuel with
  | zero =>
      intro bits cnt pos off h b c p hrun
      unfold brFillAux at hrun
      split at hrun
      · simp only [Option.some.injEq, Prod.mk.injEq] at hrun
        rcases hrun with ⟨rfl, rfl, rfl⟩
        exact h
      · simp at hrun
  | succ fuel ih =>
      intro bits cnt pos off h b c p hrun
      unfold brFillAux at hrun
      split at hrun
      · simp only [Option.some.injEq, Prod.mk.injEq] at hrun
        rcases hrun with ⟨rfl, rfl, rfl⟩
        exact h
      · rename_i hcnt
        split at hrun
        · rename_i hpos
          exact ih _ _ _ _ (brFillInv_loadByte data bits cnt pos off h
            (by omega) hpos) b c p hrun
        · simp at hrun

private theorem brFillAux_complete (data : List UInt8) :
    ∀ (fuel bits cnt pos off : Nat),
      BrFillInv data bits cnt pos off →
      (64 - cnt) / 8 ≤ fuel →
      pos + (64 - cnt) / 8 ≤ data.length →
      ∃ b c p, brFillAux data fuel bits cnt pos = some (b, c, p) ∧
        BrFillInv data b c p off ∧ 56 < c ∧ c ≤ 64 := by
  intro fuel
  induction fuel with
  | zero =>
      intro bits cnt pos off h hfuel hdata
      unfold brFillAux
      have hc64 := h.1
      have hgt : cnt > 56 := by
        have hr := hfuel
        have hm := Nat.div_eq_of_lt (show 64 - cnt < 8 by omega)
        omega
      rw [ite_eq_left hgt]
      exact ⟨bits, cnt, pos, rfl, h, hgt, hc64⟩
  | succ fuel ih =>
      intro bits cnt pos off h hfuel hdata
      unfold brFillAux
      by_cases hgt : cnt > 56
      · rw [ite_eq_left hgt]
        exact ⟨bits, cnt, pos, rfl, h, hgt, h.1⟩
      · rw [ite_eq_right hgt]
        have hcntle : cnt ≤ 56 := by omega
        have hk : (64 - cnt) / 8 = (64 - (cnt + 8)) / 8 + 1 := by omega
        have hpos : pos < data.length := by
          have hkpos : 1 ≤ (64 - cnt) / 8 := by omega
          omega
        rw [ite_eq_left hpos]
        have hnew := brFillInv_loadByte data bits cnt pos off h hcntle hpos
        have hfuel' : (64 - (cnt + 8)) / 8 ≤ fuel := by omega
        have hdata' : pos + 1 + (64 - (cnt + 8)) / 8 ≤ data.length := by omega
        exact ih _ _ _ _ hnew hfuel' hdata'

/-- `brFill` from any valid fill state with eight available input bytes
    succeeds, ends with `57..64` valid bits, and preserves the stream window. -/
theorem brFill_spec (data : List UInt8) (bits cnt pos off : Nat)
    (h : BrFillInv data bits cnt pos off)
    (hdata : pos + 8 ≤ data.length) :
    ∃ b c p, brFill data bits cnt pos = some (b, c, p) ∧
      BrFillInv data b c p off ∧ 56 < c ∧ c ≤ 64 := by
  have hfuel : (64 - cnt) / 8 ≤ 9 := by
    have hc := h.1
    omega
  have hneed : pos + (64 - cnt) / 8 ≤ data.length := by
    have hc := h.1
    omega
  exact brFillAux_complete data 9 bits cnt pos off h hfuel hneed

/-- After `br_fill` and consuming the 3-bit block header, the exact decoder's
    bit state satisfies the fast-loop `BufInv` window invariant. -/
theorem brFill_takeThree_bufInv (data : List UInt8) (bits cnt pos off : Nat)
    (h : BrFillInv data bits cnt pos off)
    (hdata : pos + 8 ≤ data.length) :
    ∃ b c p, brFill data bits cnt pos = some (b, c, p) ∧
      BufInv data { bits := b >>> 3, cnt := c - 3, pos := p } (off + 3) := by
  obtain ⟨b, c, p, hrun, hinv, hcgt, hcle⟩ := brFill_spec data bits cnt pos off h hdata
  rcases hinv with ⟨_, hoff, hbits⟩
  have hcge3 : 3 ≤ c := by omega
  have hbitsShift : b >>> 3 = readValueFrom data (off + 3) (c - 3) := by
    rw [Nat.shiftRight_eq_div_pow, hbits]
    have hceq : c = 3 + (c - 3) := by omega
    have hd := readValueFrom_div data off 3 (c - 3)
    conv_lhs => rw [hceq]
    exact hd
  have hoff' : off + 3 + (c - 3) = p * 8 := by omega
  refine ⟨b, c, p, hrun, ?_⟩
  refine ⟨hoff', ?_, c - 3, ?_, ?_, hbitsShift⟩
  · show c - 3 < 64
    omega
  · show c - 3 ≤ 64
    omega
  · exact Nat.le_refl _

end Exr.DeflateFast
