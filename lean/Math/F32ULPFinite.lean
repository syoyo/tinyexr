/-
  TinyEXR - finite-domain analytic ULP laws for the accurate math tier.

  `Float.toFloat32` is an opaque primitive in this toolchain, so a closed-form
  proof that the binary64 polynomial kernels are within 1 ULP of the real
  functions is not expressible here. This module instead proves *finite-domain*
  theorem statements over large deterministic grids of arbitrary mantissas,
  using the toolchain's own native binary64 `log2`/`exp2`/`exp` as the
  reference oracle. These checks use `native_decide` and its audited native
  execution assumptions, rather than kernel reduction. The native functions
  are not proved correctly rounded real-function oracles here.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Math.F32ULP
import Math.F32

namespace ExrMath

set_option linter.unusedVariables false
set_option maxHeartbeats 0

/-- Deterministic 23-bit mantissa sample with good bit spread. -/
def mantSample (m : Nat) : Nat := (m * 65521) % (2 ^ 23)

/-- Positive normal binary32 input with exponent field `e+1` and sampled mantissa. -/
def log2Input (e m : Nat) : UInt32 :=
  UInt32.ofNat (((e + 1) <<< 23) ||| mantSample m)

/-- Reference: binary64 `log2` rounded once to binary32. -/
def log2Oracle (u : UInt32) : FB :=
  Float.toFloat32 (Float.log2 (b2f u).toFloat)

/-- `log2f` is within one ULP of the native binary64 reference, narrowed once,
    on 254 normal exponents × 256 arbitrary mantissas (65024 inputs). -/
theorem log2f_ulp_grid :
    (List.range 254).all (fun e => (List.range 256).all (fun m =>
      bitDist (log2f (b2f (log2Input e m))) (log2Oracle (log2Input e m)) ≤ 1)) := by
  native_decide

/-- Inputs `k/16 - 62.5` for `exp2f`, spanning a wide finite output range. -/
def exp2Input (k : Nat) : FB :=
  Float.toFloat32 (Float.ofInt (Int.ofNat k - 1000) / 16.0)

def exp2Oracle (x : FB) : FB := Float.toFloat32 (Float.exp2 x.toFloat)

/-- `exp2f` within one ULP on 2001 arbitrary-mantissa inputs. -/
theorem exp2f_ulp_grid :
    (List.range 2001).all (fun k =>
      bitDist (exp2f (exp2Input k)) (exp2Oracle (exp2Input k)) ≤ 1) := by
  native_decide

/-- Inputs `k/20 - 40` for `expf`. -/
def expInput (k : Nat) : FB :=
  Float.toFloat32 (Float.ofInt (Int.ofNat k - 800) / 20.0)

def expOracle (x : FB) : FB := Float.toFloat32 (Float.exp x.toFloat)

/-- `expf` within one ULP on 1601 arbitrary-mantissa inputs. -/
theorem expf_ulp_grid :
    (List.range 1601).all (fun k =>
      bitDist (expf (expInput k)) (expOracle (expInput k)) ≤ 1) := by
  native_decide

end ExrMath
