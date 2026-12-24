/-
  TinyEXR - what the grading curves of `Tocio/Grading.lean` are, over the reals.

  The definitions here restate the formulas of `cv_ramp`, `cv_solve`, `fit`,
  `tone_bend`, `tone_mids` and `tone_end` (`sandbox/tocio/src/toc_grading.c`) in
  exact arithmetic. They say nothing about Float32 rounding: the Float32 model is
  compared with OpenColorIO by `make tocio-builtin-lean-check` and with the C
  code, bit for bit, by `make tocio-proc-diff`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.BuiltinProofs

namespace Tocio.GradingProofs

/-- A segment's value and slope at distance `t` from its start. -/
def quad (a b c t : ℝ) : ℝ := (a * t + b) * t + c
def slope (a b t : ℝ) : ℝ := 2 * a * t + b

/-- `cv_ramp`'s leading coefficient, for a stretch of length `h`. -/
noncomputable def rampA (m0 m1 h : ℝ) : ℝ := 1 / 2 * (m1 - m0) / h

/-- A ramp rises by its mean slope times its length and ends with the slope asked for. -/
theorem ramp_end (y0 m0 m1 h : ℝ) (hh : h ≠ 0) :
    quad (rampA m0 m1 h) m0 y0 h = y0 + (m0 + m1) * h * (1 / 2) ∧
      slope (rampA m0 m1 h) m0 h = m1 := by
  unfold quad slope rampA
  constructor <;> field_simp <;> ring

/-- `cv_solve` finds the point it is asked for, also with `k * x` added to the
segment, as the inverse of the hue shift needs. -/
theorem solve_roundtrip (a b c x0 k t : ℝ) (he : 0 ≤ slope a (b + k) t)
    (hpos : 0 < a * t + (b + k)) :
    let y := quad a b c t + k * (x0 + t)
    let c' := c + k * x0 - y
    x0 - 2 * c' / (√((b + k) * (b + k) - 4 * a * c') + (b + k)) = x0 + t := by
  intro y c'
  have hc : c' = -((a * t + (b + k)) * t) := by simp only [c', y, quad]; ring
  have h := BuiltinProofs.segment_roundtrip a (b + k) t he hpos
  rw [hc, add_comm (√_) (b + k)]
  have e : ∀ u v : ℝ, x0 - 2 * u / v = x0 + -(2 * u) / v := by intro u v; ring
  rw [e, h]

/-- The slope `fit` gives the knot `k` makes the two pieces meet the next point. -/
theorem fit_meets (x0 x1 y0 y1 s0 s1 k : ℝ) (hx : x0 < x1) :
    let m := (2 * ((y1 - y0) / (x1 - x0)) - s1) + (s1 - s0) * (k - x0) / (x1 - x0)
    y0 + (s0 + m) * (k - x0) * (1 / 2) + (m + s1) * (x1 - k) * (1 / 2) = y1 := by
  intro m
  have : x1 - x0 ≠ 0 := by linarith
  simp only [m]
  field_simp
  ring

/-- `tone_bend` keeps both ends, and its two pieces meet with the same slope. -/
theorem bend_ok (lo hi m0 m2 : ℝ) (h : lo < hi) :
    let w := (hi - lo) / 2
    let y1 := 1 / 2 / (hi - lo) * ((2 * lo + m0 * w) * w + (2 * hi - m2 * w) * w)
    let a0 := (y1 - lo - m0 * w) / (w * w)
    let a1 := (y1 - hi + m2 * w) / (w * w)
    let b1 := (2 * hi - 2 * y1 - m2 * w) / w
    quad a0 m0 lo 0 = lo ∧ quad a0 m0 lo w = y1 ∧ slope a0 m0 w = b1 ∧
      quad a1 b1 y1 w = hi ∧ slope a1 b1 w = m2 := by
  intro w y1 a0 a1 b1
  have hd : hi - lo ≠ 0 := by linarith
  simp only [quad, slope, w, y1, a0, a1, b1]
  refine ⟨by ring, ?_, ?_, ?_, ?_⟩ <;> field_simp <;> ring

/-- `tone_mids` ends where it began: the rise of its five ramps, with the slope
`m4` it chooses when the center is in the lower half, is `top - bottom`. -/
theorem mids_lower (bottom top x1 x2 x3 x4 c m1 m2 m3 : ℝ) (h : x3 < top)
    (hc : c - x2 = x3 - c) (hm : m2 - 1 = 1 - m3) :
    let area := (x1 - bottom) * (m1 - 1) * (1 / 2) +
      (x2 - x1) * ((m1 - 1) + (m2 - m1) * (1 / 2)) + (c - x2) * (m2 - 1) * (1 / 2)
    let m4 := (-(1 / 2) * (top - x4) + (x4 - x3) * (1 / 2 * m3 - 1) +
      (x3 - c) * (m3 - 1) * (1 / 2) + area) / (-(1 / 2) * (top - x3))
    bottom + (1 + m1) * (x1 - bottom) * (1 / 2) + (m1 + m2) * (x2 - x1) * (1 / 2) +
      (m2 + m3) * (x3 - x2) * (1 / 2) + (m3 + m4) * (x4 - x3) * (1 / 2) +
      (m4 + 1) * (top - x4) * (1 / 2) = top := by
  intro area m4
  have hd : top - x3 ≠ 0 := by linarith
  have h4 : m4 * (-(1 / 2) * (top - x3)) = -(1 / 2) * (top - x4) +
      (x4 - x3) * (1 / 2 * m3 - 1) + (x3 - c) * (m3 - 1) * (1 / 2) + area :=
    div_mul_cancel₀ _ (by simpa using hd)
  have h3 : m3 = 2 - m2 := by linarith
  have hx : c = (x2 + x3) / 2 := by linarith
  subst h3 hx
  simp only [area] at h4
  linear_combination -h4

/-- `tone_end`: the slope of the whites' curve falls from one to `m`. -/
theorem whites_end (m w : ℝ) (hw : w ≠ 0) :
    slope (1 / 2 / w * (m - 1)) 1 0 = 1 ∧ slope (1 / 2 / w * (m - 1)) 1 w = m := by
  unfold slope
  constructor
  · ring
  · field_simp; ring

/-- For steeper whites the curve is that one inverted, over a range shortened by
`(1 + m) / 2`: its far end comes back to `width`. -/
theorem whites_gain (m width : ℝ) (hm : 0 < 1 + m) :
    let gain := (1 + m) * (1 / 2)
    quad (1 / 2 * gain / width * (m - 1)) 1 0 (width / gain) = width ∨ width = 0 := by
  intro gain
  rcases eq_or_ne width 0 with h | h
  · exact .inr h
  · left
    have : 1 + m ≠ 0 := hm.ne'
    simp only [quad, gain]
    field_simp
    ring

end Tocio.GradingProofs
