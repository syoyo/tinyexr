/-
  TinyEXR - BC7 endpoint/selector swap equivalence.

  `tc_pack_candidate` normalises each subset by swapping lo/hi endpoints,
  complementing selectors and (for separate-alpha modes) alpha selectors, and
  swapping p-bits unless they are shared. This module isolates that swap as
  `bc7SwapSubset` and proves it preserves reconstructed colours: the
  interpolation weight reverses with the complemented selector, while the
  endpoint and p-bit roles exchange.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Texcomp.Bc7EncodeProps
import Mathlib.Tactic

namespace Texcomp


set_option linter.unusedVariables false
set_option maxRecDepth 10000
set_option maxHeartbeats 2000000
set_option linter.unusedSimpArgs false

theorem bc7WeightsForBits_le (bits s : Nat) (hb0 : 2 ≤ bits) (hb1 : bits ≤ 4)
    (hs : s < 2 ^ bits) :
    (bc7WeightsForBits bits).getD s 0 ≤ 64 := by
  interval_cases bits <;> interval_cases s <;> decide +revert

def bc7SwapSubset (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat) : Bc7Candidate :=
  let part := bc7PartitionFor c.mode c.partition
  let c1 : Bc7Candidate :=
    { c with
      selectors := (List.range 16).map (fun i =>
        if part.getD i 0 == subset then (ncolor - 1) - c.selectors.getD i 0
        else c.selectors.getD i 0)
      lo := (List.range 3).map (fun s =>
        (List.range 4).map (fun comp =>
          if s == subset && comp < (if sepA != 0 then 3 else 4) then c.hiAt s comp
          else c.loAt s comp))
      hi := (List.range 3).map (fun s =>
        (List.range 4).map (fun comp =>
          if s == subset && comp < (if sepA != 0 then 3 else 4) then c.loAt s comp
          else c.hiAt s comp))
      pbits := if sharedP != 0 then c.pbits
        else (List.range 3).map (fun s =>
          if s == subset then [c.pAt s 1, c.pAt s 0] else c.pbits.getD s []) }
  if sepA != 0 then
    { c1 with
      alphaSelectors := (List.range 16).map (fun i =>
        if part.getD i 0 == subset then (nalpha - 1) - c1.alphaSelectors.getD i 0
        else c1.alphaSelectors.getD i 0)
      lo := (List.range 3).map (fun s =>
        (List.range 4).map (fun comp =>
          if s == subset && comp == 3 then c1.hiAt s 3 else c1.loAt s comp))
      hi := (List.range 3).map (fun s =>
        (List.range 4).map (fun comp =>
          if s == subset && comp == 3 then c1.loAt s 3 else c1.hiAt s comp)) }
  else c1

@[simp] theorem bc7SwapSubset_mode (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat) :
    (bc7SwapSubset c subset ncolor nalpha sepA sharedP).mode = c.mode := by
  unfold bc7SwapSubset
  split <;> rfl

@[simp] theorem bc7SwapSubset_indexSelector (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat) :
    (bc7SwapSubset c subset ncolor nalpha sepA sharedP).indexSelector = c.indexSelector := by
  unfold bc7SwapSubset
  split <;> rfl

theorem swap_channel (c : Bc7Candidate) (subset comp sel ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hcomp : comp < 3)
    (hb0 : 2 ≤ bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)
    (hb1 : bc7ColorIndexBits.getD c.mode 0 + c.indexSelector ≤ 4)
    (hsel : sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hw : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    let sw := bc7SwapSubset c subset ncolor nalpha sepA sharedP
    let w := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD sel 0
    let w' := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD (ncolor - 1 - sel) 0
    let prec := bc7ColorPrecision.getD c.mode 0
    let hasP := bc7HasPbits.getD c.mode 0
    bc7LerpChannel (sw.loAt subset comp) (sw.hiAt subset comp) (sw.pAt subset 0) (sw.pAt subset 1) prec hasP w' =
      bc7LerpChannel (c.loAt subset comp) (c.hiAt subset comp) (c.pAt subset 0) (c.pAt subset 1) prec hasP w := by
  subst ncolor
  dsimp only
  have hw' : (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD
      (1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) - 1 - sel) 0 =
      64 - (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD sel 0 := by
    simpa [Nat.shiftLeft_eq, Nat.pow_two] using
      (bc7WeightsForBits_sym (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) sel hb0 hb1 hsel)
  rw [hw']
  have hcomp4 : comp < 4 := by omega
  have hne3 : comp ≠ 3 := by omega
  by_cases hsepA : sepA != 0
  · by_cases hsP : sharedP != 0
    · simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
        List.getD_eq_getElem?_getD, hsub, hcomp, hcomp4, hne3, hsP, hsepA]
      have hpe : (c.pbits[subset]?.getD [])[0]?.getD 0 = (c.pbits[subset]?.getD [])[1]?.getD 0 := by
        simpa [Bc7Candidate.pAt, List.getD_eq_getElem?_getD] using hshared hsP
      rw [hpe]
      apply bc7LerpChannel_swap
      exact bc7WeightsForBits_le _ _ hb0 hb1 hsel
    · simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
        List.getD_eq_getElem?_getD, hsub, hcomp, hcomp4, hne3, hsP, hsepA]
      apply bc7LerpChannel_swap
      exact bc7WeightsForBits_le _ _ hb0 hb1 hsel
  · by_cases hsP : sharedP != 0
    · simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
        List.getD_eq_getElem?_getD, hsub, hcomp, hcomp4, hne3, hsP, hsepA]
      have hpe : (c.pbits[subset]?.getD [])[0]?.getD 0 = (c.pbits[subset]?.getD [])[1]?.getD 0 := by
        simpa [Bc7Candidate.pAt, List.getD_eq_getElem?_getD] using hshared hsP
      rw [hpe]
      apply bc7LerpChannel_swap
      exact bc7WeightsForBits_le _ _ hb0 hb1 hsel
    · simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
        List.getD_eq_getElem?_getD, hsub, hcomp, hcomp4, hne3, hsP, hsepA]
      apply bc7LerpChannel_swap
      exact bc7WeightsForBits_le _ _ hb0 hb1 hsel


theorem bc7ReconColor_swap_noalpha (c : Bc7Candidate) (subset sel asel ncolor nalpha sharedP : Nat)
    (hsub : subset < 3)
    (hb0 : 2 ≤ bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)
    (hb1 : bc7ColorIndexBits.getD c.mode 0 + c.indexSelector ≤ 4)
    (hsel : sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hsep : bc7SepAlpha.getD c.mode 0 = 0)
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    bc7ReconColor (bc7SwapSubset c subset ncolor nalpha 0 sharedP) subset (ncolor - 1 - sel) asel =
      bc7ReconColor c subset sel asel := by
  have hsel' : ncolor - 1 - sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by
    rw [hnc]
    omega
  have hrgb :
      (List.range 3).map (fun comp =>
        let sw := bc7SwapSubset c subset ncolor nalpha 0 sharedP
        let w' := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD (ncolor - 1 - sel) 0
        bc7LerpChannel (sw.loAt subset comp) (sw.hiAt subset comp) (sw.pAt subset 0) (sw.pAt subset 1)
          (bc7ColorPrecision.getD c.mode 0) (bc7HasPbits.getD c.mode 0) w') =
      (List.range 3).map (fun comp =>
        let w := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD sel 0
        bc7LerpChannel (c.loAt subset comp) (c.hiAt subset comp) (c.pAt subset 0) (c.pAt subset 1)
          (bc7ColorPrecision.getD c.mode 0) (bc7HasPbits.getD c.mode 0) w) := by
    apply List.map_congr_left
    intro comp hcomp'
    exact swap_channel c subset comp sel ncolor nalpha 0 sharedP hsub (by simpa using hcomp') hb0 hb1 hsel hnc hshared
  have hsep' : bc7SepAlpha[c.mode]?.getD 0 = 0 := by
    simpa [List.getD_eq_getElem?_getD] using hsep
  by_cases hm : c.mode < 4
  · simpa [bc7ReconColor, hm, bc7LerpChannel] using hrgb
  · -- alpha plane with sepA = 0 uses the colour weight and comp 3
    have halpha :
        (let sw := bc7SwapSubset c subset ncolor nalpha 0 sharedP
         let w' := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD (ncolor - 1 - sel) 0
         bc7LerpChannel (sw.loAt subset 3) (sw.hiAt subset 3) (sw.pAt subset 0) (sw.pAt subset 1)
           (bc7AlphaPrecision.getD c.mode 0) (if bc7HasPbits.getD c.mode 0 != 0 then 1 else 0) w') =
        (let w := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD sel 0
         bc7LerpChannel (c.loAt subset 3) (c.hiAt subset 3) (c.pAt subset 0) (c.pAt subset 1)
           (bc7AlphaPrecision.getD c.mode 0) (if bc7HasPbits.getD c.mode 0 != 0 then 1 else 0) w) := by
      -- comp 3 swap with sepA = 0: same proof as swap_channel but comp < 4
      subst ncolor
      dsimp only
      have hw' : (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD
          (1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) - 1 - sel) 0 =
          64 - (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD sel 0 := by
        simpa [Nat.shiftLeft_eq, Nat.pow_two] using
          (bc7WeightsForBits_sym (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) sel hb0 hb1 hsel)
      rw [hw']
      by_cases hsP : sharedP != 0
      · simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
          List.getD_eq_getElem?_getD, hsub, hsP]
        have hpe : (c.pbits[subset]?.getD [])[0]?.getD 0 = (c.pbits[subset]?.getD [])[1]?.getD 0 := by
          simpa [Bc7Candidate.pAt, List.getD_eq_getElem?_getD] using hshared hsP
        rw [hpe]
        apply bc7LerpChannel_swap
        exact bc7WeightsForBits_le _ _ hb0 hb1 hsel
      · simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
          List.getD_eq_getElem?_getD, hsub, hsP]
        apply bc7LerpChannel_swap
        exact bc7WeightsForBits_le _ _ hb0 hb1 hsel
    simp [bc7ReconColor, hm, bc7LerpChannel, hsep, hsep', List.getD_eq_getElem?_getD]
    constructor
    · simpa [bc7LerpChannel] using hrgb
    · simpa [bc7LerpChannel] using halpha

theorem swap_alpha_channel (c : Bc7Candidate) (subset asel ncolor nalpha sharedP : Nat)
    (hsub : subset < 3)
    (hb0 : 2 ≤ bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)
    (hb1 : bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector ≤ 4)
    (hasel : asel < 2 ^ (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector))
    (hna : nalpha = 1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector))
    (hsepA : bc7SepAlpha.getD c.mode 0 != 0) :
    let sw := bc7SwapSubset c subset ncolor nalpha (bc7SepAlpha.getD c.mode 0) sharedP
    let aw := bc7WeightsForBits (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)
    let w := aw.getD asel 0
    let w' := aw.getD (nalpha - 1 - asel) 0
    bc7LerpChannel (sw.loAt subset 3) (sw.hiAt subset 3) (sw.pAt subset 0) (sw.pAt subset 1)
      (bc7AlphaPrecision.getD c.mode 0) 0 w' =
    bc7LerpChannel (c.loAt subset 3) (c.hiAt subset 3) (c.pAt subset 0) (c.pAt subset 1)
      (bc7AlphaPrecision.getD c.mode 0) 0 w := by
  subst nalpha
  dsimp only
  have hw' : (bc7WeightsForBits (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)).getD
      (1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector) - 1 - asel) 0 =
      64 - (bc7WeightsForBits (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)).getD asel 0 := by
    simpa [Nat.shiftLeft_eq, Nat.pow_two] using
      (bc7WeightsForBits_sym (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector) asel hb0 hb1 hasel)
  rw [hw']
  have hab0b : (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector != 0) = true := by
    simpa using (Nat.ne_of_gt (lt_of_lt_of_le (by decide : 0 < 2) hb0))
  have habneq : bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector ≠ 0 :=
    Nat.ne_of_gt (lt_of_lt_of_le (by decide : 0 < 2) hb0)
  have hsepA' : bc7SepAlpha[c.mode]?.getD 0 != 0 := by
    simpa [List.getD_eq_getElem?_getD] using hsepA
  simp [bc7SwapSubset, Bc7Candidate.loAt, Bc7Candidate.hiAt, Bc7Candidate.pAt,
        List.getD_eq_getElem?_getD, hsub, hsepA, hsepA']
  apply bc7LerpChannel_swap
  exact bc7WeightsForBits_le _ _ hb0 hb1 hasel


theorem bc7ReconColor_swap_sepalpha (c : Bc7Candidate) (subset sel asel ncolor nalpha sharedP : Nat)
    (hsub : subset < 3)
    (hc0 : 2 ≤ bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)
    (hc1 : bc7ColorIndexBits.getD c.mode 0 + c.indexSelector ≤ 4)
    (hsel : sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (ha0 : 2 ≤ bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)
    (ha1 : bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector ≤ 4)
    (hasel : asel < 2 ^ (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector))
    (hna : nalpha = 1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector))
    (hsepA : bc7SepAlpha.getD c.mode 0 != 0)
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    bc7ReconColor (bc7SwapSubset c subset ncolor nalpha (bc7SepAlpha.getD c.mode 0) sharedP)
        subset (ncolor - 1 - sel) (nalpha - 1 - asel) = bc7ReconColor c subset sel asel := by
  have hab0b : (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector != 0) = true := by
    simpa using (Nat.ne_of_gt (lt_of_lt_of_le (by decide : 0 < 2) ha0))
  have habneq : bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector ≠ 0 :=
    Nat.ne_of_gt (lt_of_lt_of_le (by decide : 0 < 2) ha0)
  have hsepA' : bc7SepAlpha[c.mode]?.getD 0 != 0 := by
    simpa [List.getD_eq_getElem?_getD] using hsepA
  have hsepAneq0 : bc7SepAlpha.getD c.mode 0 ≠ 0 := by simpa using hsepA
  have habneq' : bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector ≠ 0 := by
    simpa [List.getD_eq_getElem?_getD] using habneq
  have hsepAneq : bc7SepAlpha[c.mode]?.getD 0 ≠ 0 := by
    simpa [List.getD_eq_getElem?_getD] using hsepAneq0
  have hrgb :
      (List.range 3).map (fun comp =>
        let sw := bc7SwapSubset c subset ncolor nalpha (bc7SepAlpha.getD c.mode 0) sharedP
        let w' := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD (ncolor - 1 - sel) 0
        bc7LerpChannel (sw.loAt subset comp) (sw.hiAt subset comp) (sw.pAt subset 0) (sw.pAt subset 1)
          (bc7ColorPrecision.getD c.mode 0) (bc7HasPbits.getD c.mode 0) w') =
      (List.range 3).map (fun comp =>
        let w := (bc7WeightsForBits (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)).getD sel 0
        bc7LerpChannel (c.loAt subset comp) (c.hiAt subset comp) (c.pAt subset 0) (c.pAt subset 1)
          (bc7ColorPrecision.getD c.mode 0) (bc7HasPbits.getD c.mode 0) w) := by
    apply List.map_congr_left
    intro comp hcomp'
    exact swap_channel c subset comp sel ncolor nalpha (bc7SepAlpha.getD c.mode 0) sharedP
      hsub (by simpa using hcomp') hc0 hc1 hsel hnc hshared
  have halpha := swap_alpha_channel c subset asel ncolor nalpha sharedP hsub ha0 ha1 hasel hna hsepA
  by_cases hm : c.mode < 4
  · have hsep0 : bc7SepAlpha.getD c.mode 0 = 0 := by interval_cases c.mode <;> decide
    rw [hsep0] at hsepA
    contradiction
  · simp [bc7ReconColor, hm, bc7LerpChannel, hsepA, hsepA', hsepAneq, hab0b, habneq, habneq', List.getD_eq_getElem?_getD]
    constructor
    · simpa [bc7LerpChannel] using hrgb
    · simpa [bc7LerpChannel] using halpha



theorem bc7ReconColor_swap_twice (c : Bc7Candidate) (subset sel ncolor nalpha sharedP : Nat)
    (hsub : subset < 3)
    (hc0 : 2 ≤ bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)
    (hc1 : bc7ColorIndexBits.getD c.mode 0 + c.indexSelector ≤ 4)
    (hsel : sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hsep0 : bc7SepAlpha.getD c.mode 0 = 0)
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    bc7ReconColor (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 sharedP)
        subset ncolor nalpha 0 sharedP) subset sel 0 = bc7ReconColor c subset sel 0 := by
  let c1 := bc7SwapSubset c subset ncolor nalpha 0 sharedP
  have hsel1 : ncolor - 1 - sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by
    rw [hnc]; omega
  have hshare1 : sharedP != 0 → c1.pAt subset 0 = c1.pAt subset 1 := by
    intro hs
    dsimp [c1]
    simpa [bc7SwapSubset, hs, Bc7Candidate.pAt] using hshared hs
  have h2 := bc7ReconColor_swap_noalpha c subset sel 0 ncolor nalpha sharedP
      hsub hc0 hc1 hsel hnc hsep0 hshared
  have h1 := bc7ReconColor_swap_noalpha c1 subset (ncolor - 1 - sel) 0 ncolor nalpha sharedP
      hsub hc0 hc1 hsel1 hnc hsep0 hshare1
  have hcomp : ncolor - 1 - (ncolor - 1 - sel) = sel := by
    rw [hnc]; omega
  dsimp [c1] at h1
  rw [hcomp] at h1
  exact h1.trans h2



/-- Alpha-only swap used by the second stage of normalisation. -/
def bc7SwapAlphaSubset (c : Bc7Candidate) (subset nalph : Nat) : Bc7Candidate :=
  let part := bc7PartitionFor c.mode c.partition
  { c with
    alphaSelectors := (List.range 16).map (fun i =>
      if part.getD i 0 == subset then (nalph - 1) - c.alphaSelectors.getD i 0
      else c.alphaSelectors.getD i 0)
    lo := (List.range 3).map (fun s =>
      (List.range 4).map (fun comp =>
        if s == subset && comp == 3 then c.hiAt s 3 else c.loAt s comp))
    hi := (List.range 3).map (fun s =>
      (List.range 4).map (fun comp =>
        if s == subset && comp == 3 then c.loAt s 3 else c.hiAt s comp)) }

/-- Colour-only first stage of the packer's normalisation. -/
def bc7ColourSwapSubset (c : Bc7Candidate) (subset ncolor sepA sharedP : Nat) : Bc7Candidate :=
  let part := bc7PartitionFor c.mode c.partition
  { c with
    selectors := (List.range 16).map (fun i =>
      if part.getD i 0 == subset then (ncolor - 1) - c.selectors.getD i 0
      else c.selectors.getD i 0)
    lo := (List.range 3).map (fun s =>
      (List.range 4).map (fun comp =>
        if s == subset && comp < (if sepA != 0 then 3 else 4) then c.hiAt s comp
        else c.loAt s comp))
    hi := (List.range 3).map (fun s =>
      (List.range 4).map (fun comp =>
        if s == subset && comp < (if sepA != 0 then 3 else 4) then c.loAt s comp
        else c.hiAt s comp))
    pbits := if sharedP != 0 then c.pbits
      else (List.range 3).map (fun s =>
        if s == subset then [c.pAt s 1, c.pAt s 0] else c.pbits.getD s []) }

def bc7NormaliseSubset (c : Bc7Candidate) (subset : Nat) : Bc7Candidate :=
  let cidxBits := bc7ColorIndexBits.getD c.mode 0 + c.indexSelector
  let ncolor := 1 <<< cidxBits
  let sepA := bc7SepAlpha.getD c.mode 0
  let sharedP := bc7SharedPbits.getD c.mode 0
  let anchor := bc7AnchorForSubset c.mode c.partition subset
  let flip := ((c.selectors.getD anchor 0) &&& (ncolor >>> 1)) != 0
  let c1 := if flip then bc7ColourSwapSubset c subset ncolor sepA sharedP else c
  let nalph := 1 <<< (bc7AlphaIndexBits.getD c1.mode 0 - c1.indexSelector)
  if sepA != 0 && ((c1.alphaSelectors.getD anchor 0) &&& (nalph >>> 1)) != 0 then
    bc7SwapAlphaSubset c1 subset nalph
  else c1

def bc7NormaliseCandidate (c : Bc7Candidate) : Bc7Candidate :=
  (List.range (bc7NumSubsets.getD c.mode 1)).foldl bc7NormaliseSubset c

/-- The packer's inline normalisation loop is exactly the fold of our
normalisation transform (the anchor list is built alongside). -/
private def bc7PackerStep (st : Bc7Candidate × List Nat) (subset : Nat) : Bc7Candidate × List Nat :=
  let (cand, anchors) := st
  let part := bc7PartitionFor cand.mode cand.partition
  let subsets := bc7NumSubsets.getD cand.mode 1
  let cidxBits := bc7ColorIndexBits.getD cand.mode 0 + cand.indexSelector
  let ncolor := 1 <<< cidxBits
  let sepA := bc7SepAlpha.getD cand.mode 0
  let sharedP := bc7SharedPbits.getD cand.mode 0
  let anchor := bc7AnchorForSubset cand.mode cand.partition subset
  let flip := ((cand.selectors.getD anchor 0) &&& (ncolor >>> 1)) != 0
  let cand := if flip then
      { cand with
        selectors := (List.range 16).map (fun i =>
          if part.getD i 0 == subset then (ncolor - 1) - cand.selectors.getD i 0
          else cand.selectors.getD i 0)
        lo := (List.range 3).map (fun s =>
          (List.range 4).map (fun comp =>
            if s == subset && comp < (if sepA != 0 then 3 else 4) then cand.hiAt s comp
            else cand.loAt s comp))
        hi := (List.range 3).map (fun s =>
          (List.range 4).map (fun comp =>
            if s == subset && comp < (if sepA != 0 then 3 else 4) then cand.loAt s comp
            else cand.hiAt s comp))
        pbits := if sharedP != 0 then cand.pbits
          else (List.range 3).map (fun s =>
            if s == subset then [cand.pAt s 1, cand.pAt s 0] else cand.pbits.getD s []) }
    else cand
  let aBits := bc7AlphaIndexBits.getD cand.mode 0
  let nalpha := 1 <<< (aBits - cand.indexSelector)
  let cand := if sepA != 0 && ((cand.alphaSelectors.getD anchor 0) &&& (nalpha >>> 1)) != 0 then
      { cand with
        alphaSelectors := (List.range 16).map (fun i =>
          if part.getD i 0 == subset then (nalpha - 1) - cand.alphaSelectors.getD i 0
          else cand.alphaSelectors.getD i 0)
        lo := (List.range 3).map (fun s =>
          (List.range 4).map (fun comp =>
            if s == subset && comp == 3 then cand.hiAt s 3 else cand.loAt s comp))
        hi := (List.range 3).map (fun s =>
          (List.range 4).map (fun comp =>
            if s == subset && comp == 3 then cand.loAt s 3 else cand.hiAt s comp)) }
    else cand
  (cand, anchors ++ [anchor])

theorem packerStep_eq (c : Bc7Candidate) (subset : Nat) (anchors : List Nat) :
    bc7PackerStep (c, anchors) subset =
      (bc7NormaliseSubset c subset, anchors ++ [bc7AnchorForSubset c.mode c.partition subset]) := by
  by_cases hflip : ((c.selectors.getD (bc7AnchorForSubset c.mode c.partition subset) 0) &&&
      (1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) >>> 1)) != 0
  · have hflip' : (c.selectors[bc7AnchorForSubset c.mode c.partition subset]?.getD 0 &&&
        (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector) >>> 1) != 0) = true := by
      simpa [List.getD_eq_getElem?_getD] using hflip
    by_cases hsepA : bc7SepAlpha.getD c.mode 0 != 0
    · have hsepA' : (bc7SepAlpha[c.mode]?.getD 0 != 0) = true := by
        simpa [List.getD_eq_getElem?_getD] using hsepA
      by_cases haf : ((bc7ColourSwapSubset c subset (1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
          (bc7SepAlpha.getD c.mode 0) (bc7SharedPbits.getD c.mode 0)).alphaSelectors.getD
          (bc7AnchorForSubset c.mode c.partition subset) 0 &&&
          (1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector) >>> 1)) != 0
      · have haf' : (c.alphaSelectors[bc7AnchorForSubset c.mode c.partition subset]?.getD 0 &&&
            (1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector) >>> 1) != 0) = true := by
          simpa [bc7ColourSwapSubset, List.getD_eq_getElem?_getD] using haf
        simp [bc7PackerStep, bc7NormaliseSubset, bc7ColourSwapSubset, bc7SwapAlphaSubset,
          hflip, hflip', hsepA, hsepA', haf, haf', List.getD_eq_getElem?_getD]
      · have haf' : (c.alphaSelectors[bc7AnchorForSubset c.mode c.partition subset]?.getD 0 &&&
            (1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector) >>> 1) != 0) = false := by
          simpa [bc7ColourSwapSubset, List.getD_eq_getElem?_getD] using haf
        simp [bc7PackerStep, bc7NormaliseSubset, bc7ColourSwapSubset, bc7SwapAlphaSubset,
          hflip, hflip', hsepA, hsepA', haf, haf', List.getD_eq_getElem?_getD]
    · simp [bc7PackerStep, bc7NormaliseSubset, bc7ColourSwapSubset, bc7SwapAlphaSubset,
        hflip, hflip', hsepA, List.getD_eq_getElem?_getD]
  · have hflip' : ¬(c.selectors[bc7AnchorForSubset c.mode c.partition subset]?.getD 0 &&&
        (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector) >>> 1) != 0) = true := by
      simpa [List.getD_eq_getElem?_getD] using hflip
    simp [bc7PackerStep, bc7NormaliseSubset, bc7ColourSwapSubset, bc7SwapAlphaSubset,
      hflip, hflip', List.getD_eq_getElem?_getD]



theorem recon_swap_lt4 (c : Bc7Candidate) (subset sel asel ncolor nalpha sharedP : Nat)
    (hsub : subset < 3) (hm : c.mode < 4) (his : c.indexSelector = 0)
    (hsel : sel < ncolor)
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    bc7ReconColor (bc7SwapSubset c subset ncolor nalpha 0 sharedP) subset (ncolor - 1 - sel) asel =
      bc7ReconColor c subset sel asel := by
  have hsel2 : sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by
    simpa [hnc, Nat.one_shiftLeft] using hsel
  have hc0 : 2 ≤ bc7ColorIndexBits.getD c.mode 0 + c.indexSelector := by
    interval_cases c.mode <;> simp [his] <;> decide
  have hc1 : bc7ColorIndexBits.getD c.mode 0 + c.indexSelector ≤ 4 := by
    interval_cases c.mode <;> simp [his] <;> decide
  have hsep0 : bc7SepAlpha.getD c.mode 0 = 0 := by
    interval_cases c.mode <;> decide
  exact bc7ReconColor_swap_noalpha c subset sel asel ncolor nalpha sharedP
    hsub hc0 hc1 hsel2 hnc hsep0 hshared


theorem palette_at (c : Bc7Candidate) (subset : Nat) (hsubn : subset < bc7NumSubsets.getD c.mode 1) :
    (bc7FillPalette c).getD subset [] =
      (List.range (max (1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
        (if bc7AlphaIndexBits.getD c.mode 0 > c.indexSelector
         then 1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)
         else 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)))).map
        (fun sel =>
          bc7ReconColor c subset
            (if sel < 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) then sel
             else 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) - 1)
            (if sel < (if bc7AlphaIndexBits.getD c.mode 0 > c.indexSelector
                        then 1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)
                        else 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
             then sel else (if bc7AlphaIndexBits.getD c.mode 0 > c.indexSelector
                        then 1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector)
                        else 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector)) - 1)) := by
  have hsubn' : (List.range (bc7NumSubsets[c.mode]?.getD 1))[subset]? = some subset := by
    simpa [List.getD_eq_getElem?_getD] using (List.getElem?_range hsubn)
  unfold bc7FillPalette
  simp [List.getD_eq_getElem?_getD, hsubn']

theorem palette_entry_swap_lt4 (c : Bc7Candidate) (subset sel ncolor nalpha sharedP : Nat)
    (hsubn : subset < bc7NumSubsets.getD c.mode 1) (hsub : subset < 3)
    (hm : c.mode < 4) (his : c.indexSelector = 0)
    (halpha : bc7AlphaIndexBits.getD c.mode 0 = 0)
    (hsel : sel < ncolor)
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    ((bc7FillPalette (bc7SwapSubset c subset ncolor nalpha 0 sharedP)).getD subset []).getD (ncolor - 1 - sel) [] =
      ((bc7FillPalette c).getD subset []).getD sel [] := by
  let sw := bc7SwapSubset c subset ncolor nalpha 0 sharedP
  have hmode : sw.mode = c.mode := by simp [sw]
  have hsubn2 : subset < bc7NumSubsets.getD sw.mode 1 := by rw [hmode]; exact hsubn
  rw [palette_at sw subset hsubn2, palette_at c subset hsubn]
  have hsel' : ncolor - 1 - sel < ncolor := by omega
  have hselc : sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by
    simpa [hnc, Nat.one_shiftLeft] using hsel
  have hsel'c : ncolor - 1 - sel < 2 ^ (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by
    simpa [hnc, Nat.one_shiftLeft] using hsel'
  have hselc2 : sel < 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by simpa [hnc] using hsel
  have hsel'c2 : ncolor - 1 - sel < 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector) := by simpa [hnc] using hsel'
  have hcomp : ncolor - 1 - (ncolor - 1 - sel) = sel := by omega
  have halpha' : bc7AlphaIndexBits[c.mode]?.getD 0 = 0 := by
    simpa [List.getD_eq_getElem?_getD] using halpha
  have hmax : max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector)) = ncolor := by
    simp [halpha, halpha', his, hnc, Nat.one_shiftLeft]
  have hi1 : ncolor - 1 - sel < max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector)) := by
    rw [hmax]
    exact hsel'
  have hi1' : (List.range (max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))))[ncolor - 1 - sel]? = some (ncolor - 1 - sel) := by
    rw [hmax]
    exact List.getElem?_range hsel'
  have hi2 : (List.range (max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))))[sel]? = some sel := by
    rw [hmax]
    exact List.getElem?_range hsel
  have hi2b : (List.range (2 ^ bc7ColorIndexBits[c.mode]?.getD 0))[sel]? = some sel := by
    simpa [his, Nat.one_shiftLeft] using (List.getElem?_range hselc)
  have hi1b : (List.range (2 ^ bc7ColorIndexBits[c.mode]?.getD 0))[ncolor - 1 - sel]? = some (ncolor - 1 - sel) := by
    simpa [hnc, his, Nat.one_shiftLeft] using (List.getElem?_range hsel')
  have hsel2b : sel < 2 ^ bc7ColorIndexBits[c.mode]?.getD 0 := by
    simpa [his] using hselc
  have hcomp2 : 2 ^ bc7ColorIndexBits[c.mode]?.getD 0 - 1 -
      (2 ^ bc7ColorIndexBits[c.mode]?.getD 0 - 1 - sel) = sel := by omega
  have hsel'2 : 2 ^ bc7ColorIndexBits[c.mode]?.getD 0 - 1 - sel < 2 ^ bc7ColorIndexBits[c.mode]?.getD 0 := by
    simpa [hnc, his, Nat.one_shiftLeft] using hsel'
  have hi1c : (List.range (2 ^ bc7ColorIndexBits[c.mode]?.getD 0))[
      2 ^ bc7ColorIndexBits[c.mode]?.getD 0 - 1 - sel]? = some (2 ^ bc7ColorIndexBits[c.mode]?.getD 0 - 1 - sel) := by
    simpa [hnc, his, Nat.one_shiftLeft] using (List.getElem?_range hsel')
  simp [sw, halpha, halpha', his, hm, hnc, Nat.one_shiftLeft, hsel, hsel',
    hselc, hsel'c, hselc2, hsel'c2, hcomp, hi1', hi1b, hi1c, hi2, hi2b]
  have heq := recon_swap_lt4 c subset sel (ncolor - 1 - sel) ncolor nalpha sharedP
    hsub hm his hsel hnc hshared
  simpa [hnc, his, hselc, hsel2b, hsel'2, hcomp, hcomp2, Nat.one_shiftLeft, bc7ReconColor, hm] using heq



theorem palette_entry_swap_sepalpha_mode5 (c : Bc7Candidate)
    (subset sel ncolor nalpha sharedP : Nat)
    (hsubn : subset < bc7NumSubsets.getD c.mode 1) (hsub : subset < 3)
    (hm : c.mode = 5) (his : c.indexSelector = 0)
    (hsel : sel < ncolor)
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hna : nalpha = 1 <<< (bc7AlphaIndexBits.getD c.mode 0 - c.indexSelector))
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    ((bc7FillPalette (bc7SwapSubset c subset ncolor nalpha (bc7SepAlpha.getD c.mode 0) sharedP)).getD subset []).getD (ncolor - 1 - sel) [] =
      ((bc7FillPalette c).getD subset []).getD sel [] := by
  let sw := bc7SwapSubset c subset ncolor nalpha (bc7SepAlpha.getD c.mode 0) sharedP
  have hmode : sw.mode = c.mode := by simp [sw]
  have hsubn2 : subset < bc7NumSubsets.getD sw.mode 1 := by rw [hmode]; exact hsubn
  rw [palette_at sw subset hsubn2, palette_at c subset hsubn]
  have hsepA : bc7SepAlpha.getD c.mode 0 != 0 := by rw [hm]; decide
  have hsepA' : bc7SepAlpha[c.mode]?.getD 0 != 0 := by
    rw [← List.getD_eq_getElem?_getD]
    exact hsepA
  have hnc4 : ncolor = 4 := by rw [hnc, hm, his]; norm_num [bc7ColorIndexBits]
  have hna4 : nalpha = 4 := by rw [hna, hm, his]; norm_num [bc7AlphaIndexBits]
  have hsel' : ncolor - 1 - sel < ncolor := by omega
  have hsel4 : sel < 4 := by omega
  have hsel'4 : ncolor - 1 - sel < 4 := by omega
  have hcomp : ncolor - 1 - (ncolor - 1 - sel) = sel := by omega
  have hmax : max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector)) = ncolor := by
    norm_num [hm, his, hnc4, bc7ColorIndexBits, bc7AlphaIndexBits, Nat.one_shiftLeft]
  have hi1' : (List.range (max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))))[ncolor - 1 - sel]? = some (ncolor - 1 - sel) := by
    rw [hmax]
    exact List.getElem?_range hsel'
  have hi2' : (List.range (max (1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))
      (if c.indexSelector < bc7AlphaIndexBits[c.mode]?.getD 0 then
        1 <<< (bc7AlphaIndexBits[c.mode]?.getD 0 - c.indexSelector)
       else 1 <<< (bc7ColorIndexBits[c.mode]?.getD 0 + c.indexSelector))))[sel]? = some sel := by
    rw [hmax]
    exact List.getElem?_range hsel
  have hi1c : (List.range 4)[3 - sel]? = some (3 - sel) := List.getElem?_range (by omega)
  have hi2c : (List.range 4)[sel]? = some sel := List.getElem?_range hsel4
  have hc2 : 2 ^ bc7ColorIndexBits[5]?.getD 0 = 4 := by norm_num [bc7ColorIndexBits]
  have ha2 : 2 ^ bc7AlphaIndexBits[5]?.getD 0 = 4 := by norm_num [bc7AlphaIndexBits]
  have hmax2 : max (2 ^ bc7ColorIndexBits[5]?.getD 0)
      (if 0 < bc7AlphaIndexBits[5]?.getD 0 then 2 ^ bc7AlphaIndexBits[5]?.getD 0
       else 2 ^ bc7ColorIndexBits[5]?.getD 0) = 4 := by
    norm_num [bc7ColorIndexBits, bc7AlphaIndexBits]
  have hi2b : (List.range (max (2 ^ bc7ColorIndexBits[5]?.getD 0)
      (if 0 < bc7AlphaIndexBits[5]?.getD 0 then 2 ^ bc7AlphaIndexBits[5]?.getD 0
       else 2 ^ bc7ColorIndexBits[5]?.getD 0)))[sel]? = some sel := by
    rw [hmax2]
    exact List.getElem?_range hsel4
  have hi1b : (List.range (max (2 ^ bc7ColorIndexBits[5]?.getD 0)
      (if 0 < bc7AlphaIndexBits[5]?.getD 0 then 2 ^ bc7AlphaIndexBits[5]?.getD 0
       else 2 ^ bc7ColorIndexBits[5]?.getD 0)))[3 - sel]? = some (3 - sel) := by
    rw [hmax2]
    exact List.getElem?_range (by omega : 3 - sel < 4)
  simp [sw, hm, his, hsepA, hsepA', hnc4, hna4, Nat.one_shiftLeft,
    hsel4, hsel'4, hcomp, hi1', hi2', hi1b, hi2b, hi1c, hi2c, hc2, ha2]
  have h3sel : 3 - sel < 4 := by omega
  simp [hsel4, h3sel]
  have heq := bc7ReconColor_swap_sepalpha c subset sel sel ncolor nalpha sharedP
    hsub
    (by rw [hm, his]; norm_num [bc7ColorIndexBits])
    (by rw [hm, his]; norm_num [bc7ColorIndexBits])
    (by simpa [hnc4, hm, his, bc7ColorIndexBits, Nat.one_shiftLeft] using hsel4) hnc
    (by rw [hm, his]; norm_num [bc7AlphaIndexBits])
    (by rw [hm, his]; norm_num [bc7AlphaIndexBits])
    (by simpa [hna4, hm, his, bc7AlphaIndexBits, Nat.one_shiftLeft] using hsel4) hna hsepA hshared
  simpa [hm, his, hnc4, hna4, hcomp, h3sel] using heq



theorem palette_reverse_lt4 (c : Bc7Candidate) (subset ncolor nalpha sharedP : Nat)
    (hsubn : subset < bc7NumSubsets.getD c.mode 1) (hsub : subset < 3)
    (hm : c.mode < 4) (his : c.indexSelector = 0)
    (hnc : ncolor = 1 <<< (bc7ColorIndexBits.getD c.mode 0 + c.indexSelector))
    (hshared : sharedP != 0 → c.pAt subset 0 = c.pAt subset 1) :
    (bc7FillPalette (bc7SwapSubset c subset ncolor nalpha 0 sharedP)).getD subset [] =
      List.reverse ((bc7FillPalette c).getD subset []) := by
  let sw := bc7SwapSubset c subset ncolor nalpha 0 sharedP
  have halpha : bc7AlphaIndexBits.getD c.mode 0 = 0 := by interval_cases c.mode <;> decide
  have halpha' : bc7AlphaIndexBits[c.mode]?.getD 0 = 0 := by
    rw [← List.getD_eq_getElem?_getD]
    exact halpha
  have hmode : sw.mode = c.mode := by simp [sw]
  have hsubn2 : subset < bc7NumSubsets.getD sw.mode 1 := by rw [hmode]; exact hsubn
  have hlen1 : ((bc7FillPalette c).getD subset []).length = ncolor := by
    rw [palette_at c subset hsubn]
    simp [halpha, halpha', his, hnc, Nat.one_shiftLeft]
  have hlen2 : ((bc7FillPalette sw).getD subset []).length = ncolor := by
    rw [palette_at sw subset hsubn2]
    simp [sw, halpha, halpha', his, hnc, Nat.one_shiftLeft]
  apply List.ext_getElem?
  intro i
  by_cases hi : i < ncolor
  · have hi1 : i < ((bc7FillPalette sw).getD subset []).length := by rw [hlen2]; exact hi
    have hi2 : i < ((bc7FillPalette c).getD subset []).length := by rw [hlen1]; exact hi
    let sel := ncolor - 1 - i
    have hsel : sel < ncolor := by dsimp [sel]; omega
    have hentry := palette_entry_swap_lt4 c subset sel ncolor nalpha sharedP
      hsubn hsub hm his halpha hsel hnc hshared
    have hidx : ncolor - 1 - sel = i := by dsimp [sel]; omega
    have hswget : ((bc7FillPalette sw).getD subset []).getD i [] =
        ((bc7FillPalette c).getD subset []).getD (ncolor - 1 - i) [] := by
      rw [← hidx]
      have hidx2 : ncolor - 1 - (ncolor - 1 - sel) = sel := by omega
      rw [hidx2]
      simpa [sw] using hentry
    have hrev : ((bc7FillPalette c).getD subset []).reverse[i]? =
        ((bc7FillPalette c).getD subset [])[ncolor - 1 - i]? := by
      rw [List.getElem?_reverse hi2, hlen1]
    have hswsome : ((bc7FillPalette sw).getD subset [])[i]? =
        some (((bc7FillPalette sw).getD subset []).getD i []) := by
      rw [List.getElem?_eq_some_iff]
      exact ⟨hi1, List.getElem_eq_getD (l := (bc7FillPalette sw).getD subset []) (i := i) (h := hi1) []⟩
    have hrevsome : ((bc7FillPalette c).getD subset [])[ncolor - 1 - i]? =
        some (((bc7FillPalette c).getD subset []).getD (ncolor - 1 - i) []) := by
      have hi3 : ncolor - 1 - i < ((bc7FillPalette c).getD subset []).length := by rw [hlen1]; omega
      rw [List.getElem?_eq_some_iff]
      exact ⟨hi3, List.getElem_eq_getD (l := (bc7FillPalette c).getD subset []) (i := ncolor - 1 - i) (h := hi3) []⟩
    rw [hrev, hswsome, hrevsome, hswget]
  · have hi1 : ((bc7FillPalette sw).getD subset []).length ≤ i := by rw [hlen2]; exact Nat.le_of_not_lt hi
    have hi2 : ((bc7FillPalette c).getD subset []).length ≤ i := by rw [hlen1]; exact Nat.le_of_not_lt hi
    have hswnone : ((bc7FillPalette sw).getD subset [])[i]? = none := List.getElem?_eq_none hi1
    have hrevnone : ((bc7FillPalette c).getD subset []).reverse[i]? = none := by
      have hi2r : ((bc7FillPalette c).getD subset []).reverse.length ≤ i := by
        rw [List.length_reverse]
        exact hi2
      exact List.getElem?_eq_none hi2r
    rw [hswnone, hrevnone]



@[simp] theorem getD_map_range {α : Type} (f : Nat → α) (i n : Nat) (d : α) (hi : i < n) :
    ((List.range n).map f).getD i d = f i := by
  simp [List.getD_eq_getElem?_getD, hi]

theorem selectors_swap_twice (c : Bc7Candidate) (subset ncolor nalpha : Nat)
    (hsub : subset < 3) (hsel : ∀ i, c.selectors.getD i 0 < ncolor) (hslen : c.selectors.length = 16) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).selectors =
      c.selectors := by
  let part := bc7PartitionFor c.mode c.partition
  simp [bc7SwapSubset, hsub, getD_map_range, List.getElem?_eq_some_iff]
  apply List.ext_getElem?
  intro i
  by_cases hi : i < 16
  · simp [List.getElem?_range hi, getD_map_range]
    have hp_eq : (bc7PartitionFor c.mode c.partition)[i]?.getD 0 = part.getD i 0 := by
      simp [part, List.getD_eq_getElem?_getD]
    by_cases hp : part.getD i 0 = subset
    · have hp' : (bc7PartitionFor c.mode c.partition)[i]?.getD 0 = subset := by rwa [hp_eq]
      simp [hp, hp', List.getElem?_eq_some_iff, hslen, hi]
      have hle2 : c.selectors[i] ≤ ncolor - 1 := by
        have : c.selectors[i] < ncolor := by
          simpa [List.getD_eq_getElem?_getD, show i < c.selectors.length by omega] using hsel i
        omega
      rw [Nat.sub_sub_self hle2]
    · have hp' : ¬(bc7PartitionFor c.mode c.partition)[i]?.getD 0 = subset := by rw [hp_eq]; exact hp
      simp [hp, hp', List.getElem?_eq_some_iff, hslen, hi]
  · have hi16 : 16 ≤ i := by omega
    have hselNone : c.selectors[i]? = none := List.getElem?_eq_none (by omega)
    simp [hi16, hselNone]

theorem swap_lo_entry2 (c : Bc7Candidate) (subset s comp ncolor nalpha : Nat)
    (hsub : subset < 3) (hs : s < 3) (hsep0 : bc7SepAlpha.getD c.mode 0 = 0) (hc : comp < 4) :
    ((bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).lo.getD s []).getD comp 0 =
      (c.lo.getD s []).getD comp 0 := by
  simp [bc7SwapSubset, hsub, hsep0, getD_map_range, Bc7Candidate.hiAt,
    Bc7Candidate.loAt, hs, hc]
  by_cases hseq : s = subset <;> simp [hseq]

theorem swap_hi_entry2 (c : Bc7Candidate) (subset s comp ncolor nalpha : Nat)
    (hsub : subset < 3) (hs : s < 3) (hsep0 : bc7SepAlpha.getD c.mode 0 = 0) (hc : comp < 4) :
    ((bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).hi.getD s []).getD comp 0 =
      (c.hi.getD s []).getD comp 0 := by
  simp [bc7SwapSubset, hsub, hsep0, getD_map_range, Bc7Candidate.hiAt,
    Bc7Candidate.loAt, hs, hc]
  by_cases hseq : s = subset <;> simp [hseq]

theorem list_eq_of_getD_eq {α : Type} (d : α) (n : Nat) (l1 l2 : List α)
    (h1 : l1.length = n) (h2 : l2.length = n) (he : ∀ i, i < n → l1.getD i d = l2.getD i d) : l1 = l2 := by
  apply List.ext_getElem (by omega)
  intro i hi1 h2i
  rw [List.getElem_eq_getD (l := l1) d, List.getElem_eq_getD (l := l2) d]
  exact he i (by omega)


theorem swap_lo_row_length (c : Bc7Candidate) (subset s ncolor nalpha sepA sharedP : Nat) (hs : s < 3) :
    ((bc7SwapSubset c subset ncolor nalpha sepA sharedP).lo.getD s []).length = 4 := by
  by_cases hsep : sepA = 0 <;> simp [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, hs, hsep]

theorem swap_hi_row_length (c : Bc7Candidate) (subset s ncolor nalpha sepA sharedP : Nat) (hs : s < 3) :
    ((bc7SwapSubset c subset ncolor nalpha sepA sharedP).hi.getD s []).length = 4 := by
  by_cases hsep : sepA = 0 <;> simp [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, hs, hsep]

theorem swap_pbits_row_len0 (c : Bc7Candidate) (subset s ncolor nalpha : Nat)
    (hsub : subset < 3) (hs : s < 3)
    (hprow : (c.pbits.getD s []).length = 2) :
    ((bc7SwapSubset c subset ncolor nalpha 0 0).pbits.getD s []).length = 2 := by
  by_cases hseq : s = subset
  · subst s
    simp [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD,
      List.getElem?_range hsub]
  · simpa [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, hs, hseq] using hprow

theorem lo_swap_twice (c : Bc7Candidate) (subset ncolor nalpha : Nat)
    (hsub : subset < 3) (hsep0 : bc7SepAlpha.getD c.mode 0 = 0)
    (hlolen : c.lo.length = 3) (hlorow : ∀ s, s < 3 → (c.lo.getD s []).length = 4) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).lo = c.lo := by
  apply list_eq_of_getD_eq [] 3
  · simp [bc7SwapSubset]
  · exact hlolen
  · intro s hs
    apply list_eq_of_getD_eq 0 4
    · exact swap_lo_row_length (bc7SwapSubset c subset ncolor nalpha 0 0) subset s ncolor nalpha 0 0 hs
    · exact hlorow s hs
    · intro comp hc
      exact swap_lo_entry2 c subset s comp ncolor nalpha hsub hs hsep0 hc

theorem hi_swap_twice (c : Bc7Candidate) (subset ncolor nalpha : Nat)
    (hsub : subset < 3) (hsep0 : bc7SepAlpha.getD c.mode 0 = 0)
    (hhilen : c.hi.length = 3) (hhirow : ∀ s, s < 3 → (c.hi.getD s []).length = 4) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).hi = c.hi := by
  apply list_eq_of_getD_eq [] 3
  · simp [bc7SwapSubset]
  · exact hhilen
  · intro s hs
    apply list_eq_of_getD_eq 0 4
    · exact swap_hi_row_length (bc7SwapSubset c subset ncolor nalpha 0 0) subset s ncolor nalpha 0 0 hs
    · exact hhirow s hs
    · intro comp hc
      exact swap_hi_entry2 c subset s comp ncolor nalpha hsub hs hsep0 hc

theorem swap_pbits_entry2 (c : Bc7Candidate) (subset s k ncolor nalpha : Nat)
    (hsub : subset < 3) (hs : s < 3) (hk : k < 2)
    (hprow : (c.pbits.getD s []).length = 2) :
    ((bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).pbits.getD s []).getD k 0 =
      (c.pbits.getD s []).getD k 0 := by
  by_cases hseq : s = subset
  · subst s
    interval_cases k <;> simp [bc7SwapSubset, getD_map_range, Bc7Candidate.pAt, hsub, hs, hprow]
  · simp [bc7SwapSubset, getD_map_range, Bc7Candidate.pAt, hsub, hs, hseq]

theorem pbits_swap_twice (c : Bc7Candidate) (subset ncolor nalpha : Nat)
    (hsub : subset < 3)
    (hplen : c.pbits.length = 3) (hprow : ∀ s, s < 3 → (c.pbits.getD s []).length = 2) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0).pbits = c.pbits := by
  apply list_eq_of_getD_eq [] 3
  · simp [bc7SwapSubset]
  · exact hplen
  · intro s hs
    apply list_eq_of_getD_eq 0 2
    · have hp1 : ((bc7SwapSubset c subset ncolor nalpha 0 0).pbits.getD s []).length = 2 := by
        by_cases hseq : s = subset
        · subst s
          simp [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, List.getElem?_range hsub]
        · simpa [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, hs, hseq] using hprow s hs
      exact swap_pbits_row_len0 (bc7SwapSubset c subset ncolor nalpha 0 0) subset s ncolor nalpha hsub hs hp1
    · exact hprow s hs
    · intro k hk
      exact swap_pbits_entry2 c subset s k ncolor nalpha hsub hs hk (hprow s hs)

theorem bc7SwapSubset_twice_nonSep (c : Bc7Candidate) (subset ncolor nalpha : Nat)
    (hsub : subset < 3) (hsep0 : bc7SepAlpha.getD c.mode 0 = 0)
    (hsel : ∀ i, c.selectors.getD i 0 < ncolor) (hslen : c.selectors.length = 16)
    (hlolen : c.lo.length = 3) (hlorow : ∀ s, s < 3 → (c.lo.getD s []).length = 4)
    (hhilen : c.hi.length = 3) (hhirow : ∀ s, s < 3 → (c.hi.getD s []).length = 4)
    (hplen : c.pbits.length = 3) (hprow : ∀ s, s < 3 → (c.pbits.getD s []).length = 2) :
    bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha 0 0) subset ncolor nalpha 0 0 = c := by
  have hlo := lo_swap_twice c subset ncolor nalpha hsub hsep0 hlolen hlorow
  have hhi := hi_swap_twice c subset ncolor nalpha hsub hsep0 hhilen hhirow
  have hpb := pbits_swap_twice c subset ncolor nalpha hsub hplen hprow
  have hse := selectors_swap_twice c subset ncolor nalpha hsub hsel hslen
  cases c
  rw [Bc7Candidate.mk.injEq]
  exact ⟨by simp [bc7SwapSubset_mode], by simp [bc7SwapSubset],
    by simp [bc7SwapSubset_indexSelector], by simp [bc7SwapSubset],
    hlo, hhi, hpb, hse, by simp [bc7SwapSubset, hsep0]⟩



theorem swap_lo_entry_sep (c : Bc7Candidate) (subset s comp ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hs : s < 3) (hc : comp < 4) (hsepNZ : sepA ≠ 0) :
    ((bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).lo.getD s []).getD comp 0 =
      (c.lo.getD s []).getD comp 0 := by
  simp [bc7SwapSubset, getD_map_range, Bc7Candidate.hiAt, Bc7Candidate.loAt, hs, hc, hsepNZ]
  by_cases hseq : s = subset
  · subst s
    by_cases hc3 : comp = 3
    · simp [hc3]
    · have hc3lt : comp < 3 := by omega
      simp [hc3, hc3lt]
  · simp [hseq]

theorem swap_hi_entry_sep (c : Bc7Candidate) (subset s comp ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hs : s < 3) (hc : comp < 4) (hsepNZ : sepA ≠ 0) :
    ((bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).hi.getD s []).getD comp 0 =
      (c.hi.getD s []).getD comp 0 := by
  simp [bc7SwapSubset, getD_map_range, Bc7Candidate.hiAt, Bc7Candidate.loAt, hs, hc, hsepNZ]
  by_cases hseq : s = subset
  · subst s
    by_cases hc3 : comp = 3
    · simp [hc3]
    · have hc3lt : comp < 3 := by omega
      simp [hc3, hc3lt]
  · simp [hseq]

theorem lo_swap_twice_sep (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hsepNZ : sepA ≠ 0)
    (hlolen : c.lo.length = 3) (hlorow : ∀ s, s < 3 → (c.lo.getD s []).length = 4) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).lo = c.lo := by
  apply list_eq_of_getD_eq [] 3
  · simp [bc7SwapSubset, hsepNZ]
  · exact hlolen
  · intro s hs
    apply list_eq_of_getD_eq 0 4
    · exact swap_lo_row_length (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset s ncolor nalpha sepA sharedP hs
    · exact hlorow s hs
    · intro comp hc
      exact swap_lo_entry_sep c subset s comp ncolor nalpha sepA sharedP hsub hs hc hsepNZ

theorem hi_swap_twice_sep (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hsepNZ : sepA ≠ 0)
    (hhilen : c.hi.length = 3) (hhirow : ∀ s, s < 3 → (c.hi.getD s []).length = 4) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).hi = c.hi := by
  apply list_eq_of_getD_eq [] 3
  · simp [bc7SwapSubset, hsepNZ]
  · exact hhilen
  · intro s hs
    apply list_eq_of_getD_eq 0 4
    · exact swap_hi_row_length (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset s ncolor nalpha sepA sharedP hs
    · exact hhirow s hs
    · intro comp hc
      exact swap_hi_entry_sep c subset s comp ncolor nalpha sepA sharedP hsub hs hc hsepNZ

theorem selectorList_reverse_twice (sel part : List Nat) (subset ncolor : Nat)
    (hbd : ∀ i, sel.getD i 0 < ncolor) (hlen : sel.length = 16) :
    let s1 := (List.range 16).map (fun i =>
      if part.getD i 0 == subset then ncolor - 1 - sel.getD i 0 else sel.getD i 0)
    (List.range 16).map (fun i =>
      if part.getD i 0 == subset then ncolor - 1 - s1.getD i 0 else s1.getD i 0) = sel := by
  dsimp
  apply List.ext_getElem?
  intro i
  by_cases hi : i < 16
  · simp [List.getElem?_range hi, getD_map_range]
    by_cases hp : part.getD i 0 = subset
    · have hp' : part[i]?.getD 0 = subset := by
        simpa [List.getD_eq_getElem?_getD] using hp
      simp [hp, hp', List.getElem?_eq_some_iff, hlen, hi]
      have hlt : sel[i] < ncolor := by
        simpa [List.getD_eq_getElem?_getD, show i < sel.length by omega] using hbd i
      have hle : sel[i] ≤ ncolor - 1 := by omega
      rw [Nat.sub_sub_self hle]
    · have hp' : ¬ part[i]?.getD 0 = subset := by
        simpa [List.getD_eq_getElem?_getD] using hp
      simp [hp, hp', List.getElem?_eq_some_iff, hlen, hi]
  · have hselNone : sel[i]? = none := List.getElem?_eq_none (by omega)
    simp [hi, hselNone]

theorem getD_map_getElem? {α : Type} (f : Nat → α) (l : List Nat) (i : Nat) (d : α) :
    (Option.map f l[i]?).getD d = (l.map f).getD i d := by
  cases h : l[i]? with
  | none => simp [h]
  | some x => simp [h, List.getD_eq_getElem?_getD, List.getElem?_map]

theorem alphaSelectors_swap_twice_sep (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat)
    (hsepNZ : sepA ≠ 0)
    (hbd : ∀ i, c.alphaSelectors.getD i 0 < nalpha) (hlen : c.alphaSelectors.length = 16) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).alphaSelectors =
      c.alphaSelectors := by
  simp [bc7SwapSubset, hsepNZ, getD_map_range]
  simpa only [getD_map_getElem?, List.getD_eq_getElem?_getD, Nat.beq_eq_true_eq] using
    selectorList_reverse_twice c.alphaSelectors (bc7PartitionFor c.mode c.partition) subset nalpha hbd hlen

theorem swap_pbits_entry_sep (c : Bc7Candidate) (subset s k ncolor nalpha sepA : Nat)
    (hsub : subset < 3) (hs : s < 3) (hk : k < 2)
    (hprow : (c.pbits.getD s []).length = 2) (hsepNZ : sepA ≠ 0) :
    ((bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA 0) subset ncolor nalpha sepA 0).pbits.getD s []).getD k 0 =
      (c.pbits.getD s []).getD k 0 := by
  by_cases hseq : s = subset
  · subst s
    interval_cases k <;> simp [bc7SwapSubset, getD_map_range, Bc7Candidate.pAt,
      hsub, hs, hsepNZ, hprow]
  · simp [bc7SwapSubset, getD_map_range, Bc7Candidate.pAt, hsub, hs, hseq, hsepNZ]

theorem pbits_swap_twice_sep (c : Bc7Candidate) (subset ncolor nalpha sepA : Nat)
    (hsub : subset < 3) (hsepNZ : sepA ≠ 0)
    (hplen : c.pbits.length = 3) (hprow : ∀ s, s < 3 → (c.pbits.getD s []).length = 2) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA 0) subset ncolor nalpha sepA 0).pbits = c.pbits := by
  apply list_eq_of_getD_eq [] 3
  · simp [bc7SwapSubset, hsepNZ]
  · exact hplen
  · intro s hs
    apply list_eq_of_getD_eq 0 2
    · have hp1 : ((bc7SwapSubset c subset ncolor nalpha sepA 0).pbits.getD s []).length = 2 := by
        by_cases hseq : s = subset
        · subst s
          simp [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD,
            List.getElem?_range hsub, hsepNZ]
        · simpa [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, hs, hseq, hsepNZ] using hprow s hs
      by_cases hseq : s = subset
      · subst s
        simp [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD,
          List.getElem?_range hsub, hsepNZ]
      · simpa [bc7SwapSubset, getD_map_range, List.getD_eq_getElem?_getD, hs, hseq, hsepNZ] using hp1
    · exact hprow s hs
    · intro k hk
      exact swap_pbits_entry_sep c subset s k ncolor nalpha sepA hsub hs hk (hprow s hs) hsepNZ

theorem selectors_swap_twice_gen (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hsepNZ : sepA ≠ 0) (hsel : ∀ i, c.selectors.getD i 0 < ncolor) (hslen : c.selectors.length = 16) :
    (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).selectors =
      c.selectors := by
  let part := bc7PartitionFor c.mode c.partition
  simp [bc7SwapSubset, hsub, hsepNZ, getD_map_range, List.getElem?_eq_some_iff]
  apply List.ext_getElem?
  intro i
  by_cases hi : i < 16
  · simp [List.getElem?_range hi, getD_map_range]
    have hp_eq : (bc7PartitionFor c.mode c.partition)[i]?.getD 0 = part.getD i 0 := by
      simp [part, List.getD_eq_getElem?_getD]
    by_cases hp : part.getD i 0 = subset
    · have hp' : (bc7PartitionFor c.mode c.partition)[i]?.getD 0 = subset := by rwa [hp_eq]
      simp [hp, hp', List.getElem?_eq_some_iff, hslen, hi]
      have hle2 : c.selectors[i] ≤ ncolor - 1 := by
        have : c.selectors[i] < ncolor := by
          simpa [List.getD_eq_getElem?_getD, show i < c.selectors.length by omega] using hsel i
        omega
      rw [Nat.sub_sub_self hle2]
    · have hp' : ¬(bc7PartitionFor c.mode c.partition)[i]?.getD 0 = subset := by rw [hp_eq]; exact hp
      simp [hp, hp', List.getElem?_eq_some_iff, hslen, hi]
  · have hi16 : 16 ≤ i := by omega
    have hselNone : c.selectors[i]? = none := List.getElem?_eq_none (by omega)
    simp [hi16, hselNone]



theorem bc7SwapSubset_twice_sep (c : Bc7Candidate) (subset ncolor nalpha sepA sharedP : Nat)
    (hsub : subset < 3) (hsepNZ : sepA ≠ 0)
    (hsel : ∀ i, c.selectors.getD i 0 < ncolor) (hslen : c.selectors.length = 16)
    (hbd : ∀ i, c.alphaSelectors.getD i 0 < nalpha) (hlenA : c.alphaSelectors.length = 16)
    (hlolen : c.lo.length = 3) (hlorow : ∀ s, s < 3 → (c.lo.getD s []).length = 4)
    (hhilen : c.hi.length = 3) (hhirow : ∀ s, s < 3 → (c.hi.getD s []).length = 4)
    (hplen : c.pbits.length = 3) (hprow : ∀ s, s < 3 → (c.pbits.getD s []).length = 2) :
    bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP = c := by
  have hlo := lo_swap_twice_sep c subset ncolor nalpha sepA sharedP hsub hsepNZ hlolen hlorow
  have hhi := hi_swap_twice_sep c subset ncolor nalpha sepA sharedP hsub hsepNZ hhilen hhirow
  have hal := alphaSelectors_swap_twice_sep c subset ncolor nalpha sepA sharedP hsepNZ hbd hlenA
  have hse := selectors_swap_twice_gen c subset ncolor nalpha sepA sharedP hsub hsepNZ hsel hslen
  have hpb : (bc7SwapSubset (bc7SwapSubset c subset ncolor nalpha sepA sharedP) subset ncolor nalpha sepA sharedP).pbits = c.pbits := by
    by_cases hsp : sharedP = 0
    · subst sharedP
      exact pbits_swap_twice_sep c subset ncolor nalpha sepA hsub hsepNZ hplen hprow
    · simp [bc7SwapSubset, hsepNZ, hsp]
  cases c
  rw [Bc7Candidate.mk.injEq]
  exact ⟨by simp [bc7SwapSubset_mode, hsepNZ], by simp [bc7SwapSubset, hsepNZ],
    by simp [bc7SwapSubset_indexSelector, hsepNZ], by simp [bc7SwapSubset, hsepNZ],
    hlo, hhi, hpb, hse, hal⟩



end Texcomp
