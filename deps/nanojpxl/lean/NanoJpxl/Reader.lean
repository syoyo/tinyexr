/-
  nanojpxl - the decoder's reading monad over `Bits`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl.Bits

namespace NanoJpxl

structure Cursor where
  data : ByteArray
  pos : Nat := 0  -- bit position
  deriving Inhabited

abbrev R := StateT Cursor (Except String)

def fail {α} (msg : String) : R α := fun _ => .error msg

def require (b : Bool) (msg : String) : R Unit := if b then pure () else fail msg

/-- Read `n` bits; reading past the end is an error. -/
def bits (n : Nat) : R Nat := fun c =>
  if c.pos + n ≤ 8 * c.data.size then
    .ok (peekBits c.data c.pos n, { c with pos := c.pos + n })
  else .error "truncated"

def bool : R Bool := do return (← bits 1) == 1

/-- `U32(c0+u(n0), c1+u(n1), c2+u(n2), c3+u(n3))`. -/
def u32 (c0 n0 c1 n1 c2 n2 c3 n3 : Nat) : R Nat := do
  match ← bits 2 with
  | 0 => return c0 + (← bits n0)
  | 1 => return c1 + (← bits n1)
  | 2 => return c2 + (← bits n2)
  | _ => return c3 + (← bits n3)

def u64 : R Nat := do
  match ← bits 2 with
  | 0 => return 0
  | 1 => return 1 + (← bits 4)
  | 2 => return 17 + (← bits 8)
  | _ =>
    let mut v ← bits 12
    let mut shift := 12
    for _ in [0:8] do
      if (← bits 1) == 0 then break
      if shift == 60 then
        v := v + (← bits 4) * 2 ^ shift
        break
      v := v + (← bits 8) * 2 ^ shift
      shift := shift + 8
    return v

def enumU32 : R Nat := u32 0 0 1 0 2 4 18 6

def zeroPadToByte : R Unit := do
  let c ← get
  let rem := c.pos % 8
  if rem != 0 then require ((← bits (8 - rem)) == 0) "non-zero padding"

/-- Number of bits needed to write `x` (0 for 0). -/
def bitLen (x : Nat) : Nat := if x == 0 then 0 else Nat.log2 x + 1

end NanoJpxl
