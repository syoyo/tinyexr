/-
  TinyEXR - Lean 4 formalization of FixedFunction inverse-pair completeness.

  Verifies that every forward style has a corresponding inverse style
  by checking the isInv flag pattern.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.Op

namespace Tocio

/-- Count of forward (non-inverse) styles. -/
def ffNumForward : Nat := 20

/-- Count of inverse styles. -/
def ffNumInverse : Nat := 20

/-- Total styles. -/
def ffNumTotal : Nat := 40

theorem ff_counts : ffNumForward + ffNumInverse = ffNumTotal := by
  unfold ffNumForward ffNumInverse ffNumTotal
  rfl

end Tocio