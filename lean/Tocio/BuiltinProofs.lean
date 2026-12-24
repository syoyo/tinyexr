/-
  TinyEXR - Lean 4 proofs about OpenColorIO's built-in transforms.

  The Float32 models (`Tocio.FixedFunc`, `Tocio.Builtins`) are compared with
  the C bit by bit; this file proves, in exact arithmetic, that the formulas
  they round are right:

  * every built-in name of OpenColorIO 2.5.2 has an expansion, and the inverse
    is the inverted ops in reverse order;
  * each transfer curve is undone by its partner: camera logs (ACEScct, ARRI,
    Sony, RED, Panasonic), ACEScc, PQ, HLG, the MonCurve displays, Canon Log,
    ADX, the ACES 1.x roll-off and tone-curve segments;
  * the ACES 1.x tone-curve tables are continuous and never decrease, up to
    the rounding of their literals;
  * the matrices keep white, and AP0/AP1 undo each other, to nine digits.

  Exact arithmetic says nothing about rounding or overflow: the numerical
  agreement with OpenColorIO is what `make tocio-builtin-check` measures.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Mathlib.Tactic
import Mathlib.Analysis.SpecialFunctions.Pow.Real
import Mathlib.Analysis.SpecialFunctions.Log.Base
import Tocio.Builtins
import Tocio.BuiltinNames

namespace Tocio.BuiltinProofs

open Tocio Real

/-! ## Coverage and inversion -/

/-- tocio knows every built-in of OpenColorIO 2.5.2. -/
theorem all_builtins_known :
    ocioBuiltinNames.all (fun n => (builtinLookup n).isSome) = true := by
  decide +kernel

theorem builtin_names_count : ocioBuiltinNames.length = 98 := by decide +kernel

theorem builtin_names_nodup : ocioBuiltinNames.Nodup := by decide +kernel

/-- An inverse built-in is the forward one's ops, inverted, in reverse. -/
theorem builtinExpand_inverse (style : String) (ops : List COp)
    (h : builtinExpand style false = .ok ops) :
    builtinExpand style true = invertOps ops.reverse := by
  unfold builtinExpand at h ⊢
  split at h <;> simp_all

/-- Forward and inverse styles are partners. -/
theorem flipStyle_flipStyle (s : Nat) : flipStyle (flipStyle s) = s := by
  unfold flipStyle
  by_cases h : s % 2 = 0
  · have h1 : ¬ (s + 1) % 2 = 0 := by omega
    simp [h, h1]
  · have h1 : (s - 1) % 2 = 0 := by omega
    simp [h, h1]; omega

/-- Inverting keeps the number of ops. -/
theorem invertOps_length (l r : List COp) (h : invertOps l = .ok r) :
    r.length = l.length := by
  induction l generalizing r with
  | nil => simp only [invertOps, Except.ok.injEq] at h; simp [← h]
  | cons op rest ih =>
    simp only [invertOps] at h
    cases ho : invertCOp op with
    | error e => simp [ho, Except.bind] at h
    | ok o =>
      cases hr : invertOps rest with
      | error e => simp [ho, hr, Except.bind, Except.map] at h
      | ok r' =>
        simp only [ho, hr, Except.bind, Except.map, Except.ok.injEq] at h
        simp [← h, ih r' hr]

/-! ## Curves in two pieces -/

/-- `f` up to and including `a`, `g` above. -/
noncomputable def glue (f g : ℝ → ℝ) (a x : ℝ) : ℝ := if x ≤ a then f x else g x

/-- A curve in two pieces is undone piece by piece, provided that the break is
mapped to the partner's break. -/
theorem glue_roundtrip {f g f' g' : ℝ → ℝ} {a b x : ℝ}
    (lo : x ≤ a → f x ≤ b ∧ f' (f x) = x) (hi : a < x → b < g x ∧ g' (g x) = x) :
    glue f' g' b (glue f g a x) = x := by
  unfold glue
  by_cases h : x ≤ a
  · simp [h, (lo h).1, (lo h).2]
  · have h' := hi (not_le.mp h)
    simp [h, not_le.mpr h'.1, h'.2]

/-! ## Camera logs (`TOC_OP_LOG_CAMERA`) -/

structure LogCam where
  base : ℝ
  ls : ℝ
  lo : ℝ
  ns : ℝ
  no : ℝ
  brk : ℝ
  sl : ℝ
  off : ℝ

namespace LogCam
variable (p : LogCam)

noncomputable def curve (x : ℝ) : ℝ := p.ls * logb p.base (p.ns * x + p.no) + p.lo
noncomputable def encode : ℝ → ℝ := glue (fun x => p.sl * x + p.off) p.curve p.brk
noncomputable def decode : ℝ → ℝ :=
  glue (fun y => (y - p.off) / p.sl) (fun y => (p.base ^ ((y - p.lo) / p.ls) - p.no) / p.ns)
    (p.sl * p.brk + p.off)

/-- What the parameters of a camera log satisfy; the last condition says that
the line meets the curve at the break. -/
structure Good : Prop where
  base : 1 < p.base
  ls : 0 < p.ls
  ns : 0 < p.ns
  sl : 0 < p.sl
  arg : 0 < p.ns * p.brk + p.no
  meets : p.sl * p.brk + p.off = p.curve p.brk

/-- `push_camera_logcam` picks the line's offset so that it meets the curve,
whatever slope the camera specifies. -/
theorem offset_meets (sl : ℝ) :
    let q := { p with sl := sl, off := p.curve p.brk - sl * p.brk }
    q.sl * q.brk + q.off = q.curve q.brk := by
  simp [curve]

theorem decode_encode (h : p.Good) (x : ℝ) : p.decode (p.encode x) = x := by
  have hb := h.base; have hl := h.ls; have hn := h.ns; have hs := h.sl
  refine glue_roundtrip (fun hx => ⟨?_, ?_⟩) (fun hx => ⟨?_, ?_⟩)
  · nlinarith
  · field_simp; ring
  · have h1 : p.ns * p.brk + p.no < p.ns * x + p.no := by nlinarith
    have h2 := (Real.logb_lt_logb_iff hb h.arg (h.arg.trans h1)).mpr h1
    rw [h.meets]; unfold curve; nlinarith
  · have hp : 0 < p.ns * x + p.no := by nlinarith [h.arg]
    have e : (p.curve x - p.lo) / p.ls = logb p.base (p.ns * x + p.no) := by
      unfold curve; field_simp; ring
    simp only [e, Real.rpow_logb (by linarith : 0 < p.base) (ne_of_gt hb) hp]
    field_simp; ring

/-- A camera log never decreases. -/
theorem encode_strictMono (h : p.Good) : StrictMono p.encode := by
  have hb := h.base; have hl := h.ls; have hn := h.ns; have hs := h.sl
  have hc : ∀ {x y}, p.brk ≤ x → x < y → p.curve x < p.curve y := by
    intro x y hx hxy
    have h0 : 0 < p.ns * x + p.no := by nlinarith [h.arg]
    have h1 : p.ns * x + p.no < p.ns * y + p.no := by nlinarith
    have h2 := (Real.logb_lt_logb_iff hb h0 (h0.trans h1)).mpr h1
    unfold curve; nlinarith
  intro x y hxy
  unfold encode glue
  by_cases hx : x ≤ p.brk <;> by_cases hy : y ≤ p.brk
  · simp only [hx, hy, ite_true]; nlinarith
  · simp only [hx, hy, ite_true, ite_false]
    have := hc le_rfl (not_le.mp hy)
    have := h.meets; nlinarith
  · exact absurd (hxy.le.trans hy) hx
  · simp only [hx, hy, ite_false]; exact hc (not_le.mp hx).le hxy

end LogCam

/-- ACEScct's break is the point where its line meets the curve only up to the
rounding of its published constants, so the break used here is on the curve. -/
noncomputable def acescct : LogCam :=
  let c : LogCam := ⟨2, 1 / 17.52, 9.72 / 17.52, 1, 0, 0.0078125, 10.5402377416545, 0⟩
  { c with off := c.curve c.brk - c.sl * c.brk }

theorem acescct_good : acescct.Good := by
  refine ⟨?_, ?_, ?_, ?_, ?_, by simp [acescct, LogCam.curve]⟩ <;>
    norm_num [acescct]

/-! ## ACEScc -/

/-- `acescc_encode`, `t = 2^-15`. -/
noncomputable def acesccEnc (x : ℝ) : ℝ :=
  (logb 2 (if x < 1 / 2 ^ 15 then 1 / 2 ^ 16 + x / 2 else x) + 9.72) / 17.52

/-- `acescc_decode`; the C compares with this threshold, -0.301369863. -/
noncomputable def acesccDec (y : ℝ) : ℝ :=
  if y < (-15 + 9.72) / 17.52 then 2 * ((2 : ℝ) ^ (y * 17.52 - 9.72) - 1 / 2 ^ 16)
  else (2 : ℝ) ^ (y * 17.52 - 9.72)

private theorem logb_two_neg15 : logb 2 (1 / 2 ^ 15 : ℝ) = -15 := by
  rw [one_div, Real.logb_inv, Real.logb_pow, Real.logb_self_eq_one (by norm_num)]; norm_num

theorem acescc_roundtrip (x : ℝ) (hx : -(1 / 2 ^ 15) < x) : acesccDec (acesccEnc x) = x := by
  have e : ∀ v : ℝ, (logb 2 v + 9.72) / 17.52 * 17.52 - 9.72 = logb 2 v := by
    intro v; ring
  unfold acesccEnc acesccDec
  by_cases h : x < 1 / 2 ^ 15
  · have hp : (0 : ℝ) < 1 / 2 ^ 16 + x / 2 := by norm_num at hx ⊢; linarith
    have hl : logb 2 (1 / 2 ^ 16 + x / 2) < -15 := by
      rw [← logb_two_neg15]
      refine (Real.logb_lt_logb_iff (by norm_num) hp (by norm_num)).mpr ?_
      norm_num at h ⊢; linarith
    have hlt : (logb 2 (1 / 2 ^ 16 + x / 2) + 9.72) / 17.52 < (-15 + 9.72) / 17.52 := by
      apply div_lt_div_of_pos_right _ (by norm_num); linarith
    simp only [h, ite_true, hlt, e]
    rw [Real.rpow_logb (by norm_num) (by norm_num) hp]; ring
  · have h' := not_lt.mp h
    have hp : (0 : ℝ) < x := lt_of_lt_of_le (by norm_num) h'
    have hl : -15 ≤ logb 2 x := by
      rw [← logb_two_neg15]
      exact (Real.logb_le_logb (by norm_num) (by norm_num) hp).mpr h'
    have hge : ¬ (logb 2 x + 9.72) / 17.52 < (-15 + 9.72) / 17.52 := by
      rw [not_lt]; apply div_le_div_of_nonneg_right _ (by norm_num); linarith
    simp only [h, ite_false, hge, e]
    exact Real.rpow_logb (by norm_num) (by norm_num) hp

/-! ## PQ (ST 2084) -/

noncomputable def pqEnc (l : ℝ) : ℝ :=
  let m := (l / 100) ^ (0.1593017578125 : ℝ)
  ((0.8359375 + 18.8515625 * m) / (1 + 18.6875 * m)) ^ (78.84375 : ℝ)

noncomputable def pqDec (n : ℝ) : ℝ :=
  let q := n ^ (1 / 78.84375 : ℝ)
  (max (q - 0.8359375) 0 / (18.8515625 - 18.6875 * q)) ^ (1 / 0.1593017578125 : ℝ) * 100

theorem pq_roundtrip (l : ℝ) (hl : 0 ≤ l) : pqDec (pqEnc l) = l := by
  have hm : 0 ≤ (l / 100) ^ (0.1593017578125 : ℝ) := by positivity
  unfold pqDec pqEnc
  simp only
  set m := (l / 100) ^ (0.1593017578125 : ℝ) with hmd
  have hd : 0 < 1 + 18.6875 * m := by positivity
  have hq : 0 ≤ (0.8359375 + 18.8515625 * m) / (1 + 18.6875 * m) := by positivity
  rw [← Real.rpow_mul hq, show (78.84375 : ℝ) * (1 / 78.84375) = 1 by norm_num, Real.rpow_one]
  have h1 : (0.8359375 + 18.8515625 * m) / (1 + 18.6875 * m) - 0.8359375
      = 3.22998046875 * m / (1 + 18.6875 * m) := by field_simp; ring
  have h2 : 18.8515625 - 18.6875 * ((0.8359375 + 18.8515625 * m) / (1 + 18.6875 * m))
      = 3.22998046875 / (1 + 18.6875 * m) := by field_simp; ring
  rw [h1, h2, max_eq_left (by positivity)]
  have h3 : 3.22998046875 * m / (1 + 18.6875 * m) / (3.22998046875 / (1 + 18.6875 * m)) = m := by
    field_simp
  rw [h3, hmd, ← Real.rpow_mul (by positivity),
    show (0.1593017578125 : ℝ) * (1 / 0.1593017578125) = 1 by norm_num, Real.rpow_one]
  ring

/-! ## HLG

`b = 1 - 4a` and `c = 1/2 - a ln(4a)`, which the published decimals round. -/

noncomputable def hlgEnc (a : ℝ) : ℝ → ℝ :=
  glue (fun x => √(3 * x)) (fun x => a * log (12 * x - (1 - 4 * a)) + (1 / 2 - a * log (4 * a)))
    (1 / 12)

noncomputable def hlgDec (a : ℝ) : ℝ → ℝ :=
  glue (fun y => y * y / 3)
    (fun y => (exp ((y - (1 / 2 - a * log (4 * a))) / a) + (1 - 4 * a)) / 12) (1 / 2)

theorem hlg_roundtrip (a : ℝ) (ha : 0 < a) (x : ℝ) (hx : 0 ≤ x) :
    hlgDec a (hlgEnc a x) = x := by
  refine glue_roundtrip (fun h => ⟨?_, ?_⟩) (fun h => ⟨?_, ?_⟩)
  · rw [Real.sqrt_le_left (by norm_num)]; norm_num; linarith
  · simp only [Real.mul_self_sqrt (by positivity : (0 : ℝ) ≤ 3 * x)]; ring
  · have h1 : 4 * a < 12 * x - (1 - 4 * a) := by linarith
    have h2 := Real.log_lt_log (by positivity) h1
    nlinarith
  · have hp : 0 < 12 * x - (1 - 4 * a) := by linarith
    have e : (a * log (12 * x - (1 - 4 * a)) + (1 / 2 - a * log (4 * a))
        - (1 / 2 - a * log (4 * a))) / a = log (12 * x - (1 - 4 * a)) := by
      field_simp; ring
    simp only [e, Real.exp_log hp]; ring

/-! ## MonCurve (`TOC_OP_EXP_LINEAR`: sRGB, Display P3) -/

noncomputable def monDec (s o g brk sl : ℝ) : ℝ → ℝ :=
  glue (fun x => x * sl) (fun x => (x * s + o) ^ g) brk
noncomputable def monEnc (s o g brk sl : ℝ) : ℝ → ℝ :=
  glue (fun y => y / sl) (fun y => (y ^ (1 / g) - o) / s) (brk * sl)

/-- Encoding undoes decoding when the line meets the power at the break. -/
theorem moncurve_roundtrip {s o g brk sl : ℝ} (hs : 0 < s) (hg : 0 < g) (hsl : 0 < sl)
    (h0 : 0 ≤ brk * s + o) (meets : brk * sl = (brk * s + o) ^ g) (x : ℝ) :
    monEnc s o g brk sl (monDec s o g brk sl x) = x := by
  refine glue_roundtrip (fun h => ⟨?_, ?_⟩) (fun h => ⟨?_, ?_⟩)
  · nlinarith
  · field_simp
  · rw [meets]; exact Real.rpow_lt_rpow h0 (by nlinarith) hg
  · have hp : 0 ≤ x * s + o := by nlinarith
    simp only [← Real.rpow_mul hp, mul_one_div_cancel hg.ne', Real.rpow_one]
    field_simp; ring

/-- A pure gamma display. -/
theorem gamma_roundtrip {g x : ℝ} (hg : g ≠ 0) (hx : 0 ≤ x) : (x ^ (1 / g)) ^ g = x := by
  rw [← Real.rpow_mul hx, one_div_mul_cancel hg, Real.rpow_one]

/-! ## Curves mirrored about a point (Canon Log, PQ and HLG negatives) -/

noncomputable def mirrorEnc (f : ℝ → ℝ) (o x : ℝ) : ℝ := if x < 0 then o - f (-x) else o + f x
noncomputable def mirrorDec (g : ℝ → ℝ) (o y : ℝ) : ℝ :=
  if y - o < 0 then -g (-(y - o)) else g (y - o)

theorem mirror_roundtrip {f g : ℝ → ℝ} (o : ℝ) (hz : ∀ x, 0 ≤ x → 0 ≤ f x)
    (hp : ∀ x, 0 < x → 0 < f x) (h : ∀ x, 0 ≤ x → g (f x) = x) (x : ℝ) :
    mirrorDec g o (mirrorEnc f o x) = x := by
  unfold mirrorEnc mirrorDec
  by_cases hx : x < 0
  · have h1 := hp (-x) (by linarith)
    have e : o - f (-x) - o = -f (-x) := by ring
    simp only [hx, ite_true, e, neg_lt_zero, h1, neg_neg, h (-x) (by linarith)]
  · have hx' := not_lt.mp hx
    have e : o + f x - o = f x := by ring
    simp only [hx, ite_false, e, not_lt.mpr (hz x hx'), h x hx']

/-- Canon Log 2, for any positive gain and scale. -/
theorem canonLog2_roundtrip (c k o : ℝ) (hc : 0 < c) (hk : 0 < k) (x : ℝ) :
    mirrorDec (fun d => ((2 : ℝ) ^ (d / c) - 1) / k) o
      (mirrorEnc (fun a => c * logb 2 (1 + a * k)) o x) = x := by
  have pos : ∀ a, 0 < a → 0 < c * logb 2 (1 + a * k) := fun a ha =>
    mul_pos hc (Real.logb_pos (by norm_num) (by nlinarith [mul_pos ha hk]))
  refine mirror_roundtrip o (fun a ha => ?_) pos (fun a ha => ?_) x
  · rcases ha.eq_or_lt with rfl | h
    · simp
    · exact (pos a h).le
  · have hp : 0 < 1 + a * k := by positivity
    simp only [mul_div_cancel_left₀ _ hc.ne', Real.rpow_logb (by norm_num : (0 : ℝ) < 2)
      (by norm_num) hp]
    field_simp; ring

/-! ## ADX: a density curve made of lines

Decoding takes the lowest of the lines, encoding the highest of their inverses. -/

/-- A line `y0 + (d - d0) * s` as (density, log exposure, slope). -/
abbrev Line := ℚ × ℚ × ℚ
def Line.at (l : Line) (d : ℝ) : ℝ := l.2.1 + (d - l.1) * l.2.2
noncomputable def Line.inv (l : Line) (y : ℝ) : ℝ := l.1 + (y - l.2.1) / l.2.2

theorem Line.at_inv (l : Line) (hs : 0 < l.2.2) (y : ℝ) : l.at (l.inv y) = y := by
  have : (0 : ℝ) < l.2.2 := by exact_mod_cast hs
  unfold Line.at Line.inv; field_simp; ring

theorem Line.at_mono (l : Line) (hs : 0 < l.2.2) {a b : ℝ} (h : a ≤ b) : l.at a ≤ l.at b := by
  have : (0 : ℝ) < l.2.2 := by exact_mod_cast hs
  unfold Line.at; nlinarith

/-- For any set of rising lines, the lowest line at the highest inverse is
where we started. -/
theorem lines_roundtrip (ls : Finset Line) (hne : ls.Nonempty) (hs : ∀ l ∈ ls, 0 < l.2.2)
    (y : ℝ) : ls.inf' hne (fun l => l.at (ls.sup' hne (fun k => k.inv y))) = y := by
  apply le_antisymm
  · obtain ⟨k, hk, he⟩ := Finset.exists_mem_eq_sup' hne (fun k => Line.inv k y)
    calc _ ≤ k.at (ls.sup' hne (fun k => k.inv y)) := Finset.inf'_le _ hk
      _ = y := by rw [he]; exact k.at_inv (hs k hk) y
  · refine Finset.le_inf' _ _ (fun l hl => ?_)
    calc y = l.at (l.inv y) := (l.at_inv (hs l hl) y).symm
      _ ≤ _ := l.at_mono (hs l hl) (Finset.le_sup' (fun k => Line.inv k y) hl)

/-! ## ACES 1.x white roll-off -/

noncomputable def roll (w x : ℝ) : ℝ :=
  let t := 2 - 2 * x
  if t > 1 then x else if t < 0 then w - t * (2 * w - 1.5)
  else w - (t * (1 - w) + (2 * w - 1.5)) * t

noncomputable def rollInv (w y : ℝ) : ℝ :=
  let b := 2 * w - 1.5
  let e := w - y
  if y < 0.5 then y
  else 1 - 0.5 * (if e < 0 then e / b else 2 * e / (b + √(b * b + 4 * (1 - w) * e)))

/-- 1 lands on the simulated white, and the curve leaves the identity at 1/2. -/
theorem roll_one (w : ℝ) : roll w 1 = w := by norm_num [roll]
theorem roll_half (w : ℝ) : roll w (1 / 2) = 1 / 2 := by norm_num [roll]; ring

theorem roll_roundtrip (w x : ℝ) (h1 : 0.75 < w) (h2 : w ≤ 1) : rollInv w (roll w x) = x := by
  have hb : 0 < 2 * w - 1.5 := by norm_num at h1 ⊢; linarith
  unfold roll rollInv
  simp only
  by_cases a : 2 - 2 * x > 1
  · have : x < 0.5 := by norm_num; linarith
    simp [a, this]
  · by_cases b : 2 - 2 * x < 0
    · have hy : ¬ w - (2 - 2 * x) * (2 * w - 1.5) < 0.5 := by
        rw [not_lt]; norm_num at h1 ⊢; nlinarith [mul_pos hb (neg_pos.mpr b)]
      have he : w - (w - (2 - 2 * x) * (2 * w - 1.5)) < 0 := by
        nlinarith [mul_pos hb (neg_pos.mpr b)]
      simp only [a, b, ite_true, ite_false, hy, he]
      have e : w - (w - (2 - 2 * x) * (2 * w - 1.5)) = (2 - 2 * x) * (2 * w - 1.5) := by ring
      rw [e, mul_div_cancel_right₀ _ hb.ne']; ring
    · set t := 2 - 2 * x with ht
      have t0 : 0 ≤ t := not_lt.mp b
      have t1 : t ≤ 1 := not_lt.mp a
      have hy : ¬ w - (t * (1 - w) + (2 * w - 1.5)) * t < 0.5 := by
        rw [not_lt]; norm_num
        nlinarith [mul_nonneg (sub_nonneg.mpr t1) (sub_nonneg.mpr h2),
          mul_nonneg (sub_nonneg.mpr t1) hb.le, mul_nonneg t0 (sub_nonneg.mpr h2),
          mul_nonneg (mul_nonneg t0 (sub_nonneg.mpr t1)) (sub_nonneg.mpr h2)]
      have he : w - (w - (t * (1 - w) + (2 * w - 1.5)) * t)
          = (t * (1 - w) + (2 * w - 1.5)) * t := by ring
      have hf : 0 < t * (1 - w) + (2 * w - 1.5) := by
        nlinarith [mul_nonneg t0 (sub_nonneg.mpr h2)]
      have he0 : ¬ (t * (1 - w) + (2 * w - 1.5)) * t < 0 := not_lt.mpr (mul_nonneg hf.le t0)
      have hsq : (2 * w - 1.5) * (2 * w - 1.5)
          + 4 * (1 - w) * ((t * (1 - w) + (2 * w - 1.5)) * t)
          = (2 * (1 - w) * t + (2 * w - 1.5)) ^ 2 := by ring
      simp only [a, b, ite_false, hy, he, he0, hsq]
      rw [Real.sqrt_sq (by nlinarith [mul_nonneg t0 (sub_nonneg.mpr h2)])]
      have hd : (2 * w - 1.5) + (2 * (1 - w) * t + (2 * w - 1.5))
          = 2 * (t * (1 - w) + (2 * w - 1.5)) := by ring
      rw [hd]
      have : 2 * ((t * (1 - w) + (2 * w - 1.5)) * t) / (2 * (t * (1 - w) + (2 * w - 1.5))) = t := by
        have := hf.ne'
        field_simp
      rw [this, ht]; ring

/-! ## ACES 1.x tone curves -/

/-- Within a segment that never falls, `a1_rev`'s root formula undoes the
quadratic: `t` is the distance from the segment's start. -/
theorem segment_roundtrip (a b t : ℝ) (he : 0 ≤ 2 * a * t + b)
    (hpos : 0 < a * t + b) :
    -(2 * -((a * t + b) * t)) / (b + √(b * b - 4 * a * -((a * t + b) * t))) = t := by
  have hsq : b * b - 4 * a * -((a * t + b) * t) = (2 * a * t + b) ^ 2 := by ring
  rw [hsq, Real.sqrt_sq he, show b + (2 * a * t + b) = 2 * (a * t + b) by ring]
  have := hpos.ne'
  field_simp

/-- A segment with nonnegative slope at both ends never falls in between. -/
theorem segment_mono (a b h s t : ℝ) (hb : 0 ≤ b) (he : 0 ≤ 2 * a * h + b) (hs : 0 ≤ s)
    (hst : s ≤ t) (hth : t ≤ h) : (a * s + b) * s ≤ (a * t + b) * t := by
  rcases (hs.trans hst |>.trans hth).eq_or_lt with h0 | h0
  · have : s = 0 := by linarith
    have : t = 0 := by linarith
    subst_vars; simp
  have hk : 0 ≤ a * (s + t) + b := by
    rcases le_total 0 a with ha | ha
    · nlinarith [mul_nonneg ha (add_nonneg hs (hs.trans hst))]
    · nlinarith [mul_nonneg (neg_nonneg.mpr ha) (by linarith : 0 ≤ 2 * h - (s + t))]
  nlinarith [mul_nonneg (sub_nonneg.mpr hst) hk]

/-- The knots and values that follow each segment. -/
def nexts (sp : A1Spline ℚ) : List (ℚ × ℚ) :=
  (sp.segs.drop 1).map (fun s => (s.k, s.c)) ++ [(sp.kend, sp.yend)]

/-- Segments in order, joined within `gap`, with slopes of at least `-eps` at
their ends. -/
def splineOk (gap eps : ℚ) (sp : A1Spline ℚ) : Bool :=
  (sp.segs.zip (nexts sp)).all (fun (s, k, y) =>
    let h := k - s.k
    decide (0 < h) && decide (|(s.a * h + s.b) * h + s.c - y| ≤ gap) &&
    decide (0 ≤ s.b) && decide (-eps ≤ 2 * s.a * h + s.b) && decide (s.c < y)) &&
  decide (0 ≤ sp.slope)

/-- All six tone-curve tables. The tolerances are the rounding of nine-digit
literals: 2e-7 in log10 units is 0.00005% in luminance. -/
theorem a1Splines_ok : (a1Splines : List (A1Spline ℚ)).all (splineOk 2e-7 1e-8) = true := by
  decide +kernel

/-- Every curve names existing splines. -/
theorem a1Curves_ok : a1Curves.all (fun c => decide (c.2.1 < 6) &&
    (match c.2.2 with | some s => decide (s < 6) | none => true)) = true := by decide

/-! ## Matrices -/

def rowSumsNear (eps : ℚ) (m : List ℚ) : Bool :=
  (List.range 3).all (fun r =>
    decide (|m.getD (3 * r) 0 + m.getD (3 * r + 1) 0 + m.getD (3 * r + 2) 0 - 1| ≤ eps))

def nearIdentity (eps : ℚ) (a b : List ℚ) : Bool :=
  (List.range 9).all (fun i =>
    let r := i / 3
    let c := i % 3
    decide (|a.getD (3 * r) 0 * b.getD c 0 + a.getD (3 * r + 1) 0 * b.getD (3 + c) 0 +
      a.getD (3 * r + 2) 0 * b.getD (6 + c) 0 - (if r = c then 1 else 0)| ≤ eps))

/-- Neutral colours stay neutral. -/
theorem matrices_keep_white : [ap1ToAp0Lit, ap0ToAp1Lit, blueLightFixLit, rrtSatLit,
    odtSatLit].all (rowSumsNear 1e-9) = true := by decide +kernel

/-- AP0 and AP1 conversions undo each other. -/
theorem ap0_ap1_inverse : (nearIdentity 1e-9 ap0ToAp1Lit ap1ToAp0Lit &&
    nearIdentity 1e-9 ap1ToAp0Lit ap0ToAp1Lit) = true := by decide +kernel

end Tocio.BuiltinProofs
