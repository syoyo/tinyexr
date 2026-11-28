/-
  TinyEXR - executable model of the B44/B44A perceptual exp/log table interior.

  The C implementation builds both 65536-entry half-indexed tables from
  private double-precision exp/log kernels followed by half quantization.
  This module reproduces the half conversion with IEEE bit patterns and
  evaluates the same exp/log transforms with doubles. `Exr/B44Kernel.lean`
  additionally derives the entries from a faithful model of the C kernels;
  both models are checked byte-for-byte by `make b44-interior-diff`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Mathlib.Tactic

namespace Exr.B44.Interior

/-- Half bits to single precision, mirroring `b44_h2f`. -/
def h2f (h : UInt16) : Float32 :=
  let i := h.toNat
  let s := (i / 0x8000) % 2
  let e := (i / 0x400) % 32
  let m := i % 0x400
  let bits : Nat :=
    if e = 0 then
      if m = 0 then s * 0x80000000
      else
        let f : Float32 := (Float32.ofNat m / 1024.0) * (1.0 / 16384.0)
        (Float32.toBits f).toNat + s * 0x80000000
    else if e = 31 then s * 0x80000000 + 0x7f800000 + m * 0x2000
    else s * 0x80000000 + (e + 112) * 0x800000 + m * 0x2000
  Float32.ofBits (UInt32.ofNat bits)

/-- Single precision to half bits, mirroring `b44_f2h`. -/
def f2h (f : Float32) : UInt16 :=
  let b := (Float32.toBits f).toNat
  let s := (b / 0x80000000) % 2
  let e := (b / 0x800000) % 256
  let m := b % 0x800000
  let h : Nat :=
    if e = 0 then s * 0x8000
    else if e = 255 then s * 0x8000 + 0x7c00 + m / 0x2000
    else if e < 113 then
      if e < 103 then s * 0x8000
      else s * 0x8000 + ((m + 0x800000) / 2 ^ (114 - e)) / 0x2000
    else if e > 142 then s * 0x8000 + 0x7c00
    else s * 0x8000 + (e - 112) * 0x400 + m / 0x2000
  UInt16.ofNat h

/-- Decode table entry for a half index. -/
def expEntry (i : UInt16) : UInt16 :=
  let x := i.toNat
  if x / 0x400 % 32 = 31 then 0
  else if x >= 0x558c && x < 0x8000 then 0x7bff
  else f2h (Float.toFloat32 (Float.exp ((h2f i).toFloat / 8.0)))

/-- Encode table entry for a half index. -/
def logEntry (i : UInt16) : UInt16 :=
  let x := i.toNat
  if x / 0x400 % 32 = 31 then 0
  else if x > 0x8000 then 0
  else
    let ff := h2f i
    if ff <= 0 then 0
    else f2h (Float.toFloat32 (8.0 * Float.log ff.toFloat))

end Exr.B44.Interior
