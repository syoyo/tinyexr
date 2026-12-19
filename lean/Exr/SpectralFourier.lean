/-
  TinyEXR - spectral Fourier coefficient layout (exr_spectral_fourier.c):
  parameter validation, wavelength-domain checks, the 512-band basis cap, and
  the loader's output/scratch byte budget.

  The numerical moments/basis transform itself is not modelled here; this file
  captures the admission and resource-guard surface that gates it.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Tactic

namespace Exr.SpectralFourier

structure Params where
  dcPixelType : Nat -- EXR_PIXEL_UINT=0, HALF=1, FLOAT=2
  acBits : Nat
  acBitsLast : Nat
  acSubsample : Nat
  deriving Repr, DecidableEq

def mkParams (dc ac last sub : Nat) : Params :=
  { dcPixelType := dc, acBits := ac, acBitsLast := last, acSubsample := sub }

def maxBands : Nat := 4096
def maxFourierBands : Nat := 512
def maxWavelengthNm : Int := 10000000

def dcValid (dc : Nat) : Bool := dc == 1 || dc == 2

def paramsValid (p : Params) : Bool :=
  dcValid p.dcPixelType &&
  p.acBits ≤ 14 &&
  (p.acSubsample == 1 || p.acSubsample == 2) &&
  (p.acBits == 0 || (1 ≤ p.acBitsLast && p.acBitsLast ≤ 14))

def typeValid (t : Nat) : Bool := t == 1 || t == 2 || t == 3

/-- C's `sf_wavelengths_ok` on integer-nm inputs: every value in
    `[0, 1e7]` and strictly increasing. -/
def wavelengthsValid : List Int → Bool
  | [] => true
  | x :: rest =>
      decide (0 ≤ x) && decide (x ≤ maxWavelengthNm) &&
      match rest with
      | [] => true
      | y :: _ => decide (x < y) && wavelengthsValid rest

/-- Mirrors `exr_spectral_fourier_setup`'s admission order. -/
def validate (dc ac last sub type : Nat) (wl : List Int) : String :=
  if !paramsValid (mkParams dc ac last sub) then "invalid"
  else if !typeValid type then "invalid"
  else if wl.length < 2 ∨ wl.length > maxBands then "invalid"
  else if wl.length > maxFourierBands then "limit"
  else if !wavelengthsValid wl then "invalid"
  else "ok"

theorem validate_ok_bounds (dc ac last sub type : Nat) (wl : List Int)
    (h : validate dc ac last sub type wl = "ok") :
    2 ≤ wl.length ∧ wl.length ≤ maxFourierBands ∧
    wavelengthsValid wl = true := by
  unfold validate at h
  by_cases hp : paramsValid (mkParams dc ac last sub) = true
  · simp [hp] at h
    by_cases ht : typeValid type = true
    · simp [ht] at h
      by_cases hr : wl.length ≤ 1 ∨ maxBands < wl.length
      · simp [hr] at h
      · simp [hr] at h
        have hlen : 2 ≤ wl.length ∧ wl.length ≤ maxBands := by omega
        by_cases hcap : maxFourierBands < wl.length
        · simp [hcap] at h
        · simp [hcap] at h
          by_cases hw : wavelengthsValid wl = true
          · exact ⟨hlen.1, by omega, hw⟩
          · have hw' : wavelengthsValid wl = false := by
              cases hval : wavelengthsValid wl <;> simp_all
            simp [hw'] at h
    · simp [ht] at h
  · simp [hp] at h

/-- Bytes allocated for the output cube (all Stokes components). -/
def cubeBytes (n npix nstokes : Nat) : Nat := npix * n * nstokes * 4

/-- Scratch accounted by the loader before `sf_alloc_out`: basis + pivot
    scratch, accumulators, per-pixel scratch, and the AC planes. -/
def scratchBytes (n npix : Nat) : Nat :=
  n * n * 16 + npix * n * 4 + npix * 16 + n * 24

def loaderBudgetOk (n npix nstokes limit : Nat) : Bool :=
  decide (cubeBytes n npix nstokes + scratchBytes n npix ≤ limit)

theorem loaderBudgetOk_basis_le {n npix nstokes limit : Nat}
    (h : loaderBudgetOk n npix nstokes limit = true) :
    n * n * 16 ≤ limit := by
  unfold loaderBudgetOk cubeBytes scratchBytes at h
  simp only [decide_eq_true_eq] at h
  have hb : n * n * 16 ≤
      npix * n * nstokes * 4 + (n * n * 16 + npix * n * 4 + npix * 16 + n * 24) := by
    omega
  exact Nat.le_trans hb h

end Exr.SpectralFourier
