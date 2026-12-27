/-
  TinyEXR - proved ACES 2.0 gamut reachSearch termination.

  Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Aces2Gamut
import Tocio.AddHalfUlp

namespace Tocio.Aces2ReachProof

open Aces2Gamut

/-- `AddHalfUlpBound` proved from discrete binary32 rounding bounds. -/
theorem AddHalfUlpBound_proved : AddHalfUlpBound :=
  Tocio.AddHalfUlp.addHalfUlpBound_proved

/-- `MidpointInterior` with no unproved IEEE hypotheses. -/
theorem MidpointInterior_proved : MidpointInterior :=
  MidpointInterior_of_add_bound AddHalfUlpBound_proved

/-- `reachSearch` terminates on any active interval in `[0, 1000]`. -/
theorem reachSearch_terminates_of_float32_proved
    (lower upper : Float32) (hlo : 0 ≤ lower) (hhi : upper ≤ 1000)
    (hlo_bit : lower.toBits.toNat < 0x80000000)
    (hhi_bit : upper.toBits.toNat < 0x80000000) :
    ∃ result, reachSearch j limit i (intervalRank lower upper + 1) lower upper = some result :=
  reachSearch_terminates_of_float32 MidpointInterior_proved
    lower upper hlo hhi hlo_bit hhi_bit

end Tocio.Aces2ReachProof
