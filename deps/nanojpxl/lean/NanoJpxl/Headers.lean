/-
  nanojpxl - container, image header, frame header and table of contents,
  restricted to the TinyEXR profile. Anything outside it is rejected.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl.Entropy

namespace NanoJpxl

/-! ## Container -/

def be (d : ByteArray) (off n : Nat) : Nat := Id.run do
  let mut v := 0
  for i in [0:n] do
    v := v * 256 + (d.get! (off + i)).toNat
  return v

def containerSignature : ByteArray :=
  ⟨#[0, 0, 0, 0x0c, 0x4a, 0x58, 0x4c, 0x20, 0x0d, 0x0a, 0x87, 0x0a]⟩

def fourcc (s : String) : Nat := s.toList.foldl (fun a c => a * 256 + c.toNat) 0

/-- The codestream of a bare stream or of the `jxlc` / `jxlp` boxes. -/
def codestream (d : ByteArray) : Except String ByteArray := do
  if d.size ≥ 2 && d.get! 0 == 0xff && d.get! 1 == 0x0a then return d
  if d.size < 12 || d.extract 0 12 != containerSignature then throw "not a JPEG XL file"
  let mut pos := 12
  let mut out := ByteArray.empty
  let mut found := false
  for _ in [0:d.size] do
    if pos + 8 > d.size then break
    let mut size := be d pos 4
    let type := be d (pos + 4) 4
    let mut hdr := 8
    if size == 1 then
      if pos + 16 > d.size then break
      size := be d (pos + 8) 8
      hdr := 16
    else if size == 0 then size := d.size - pos
    if size < hdr then throw "bad box size"
    size := min size (d.size - pos)
    if type == fourcc "jxlc" then
      out := out ++ d.extract (pos + hdr) (pos + size)
      found := true
    else if type == fourcc "jxlp" then
      if size < hdr + 4 then throw "short jxlp box"
      out := out ++ d.extract (pos + hdr + 4) (pos + size)
      found := true
    pos := pos + size
  if !found then throw "no codestream box"
  return out

/-! ## Image header -/

/-- What a sample is: a 16-bit integer, or the bit pattern of a half or of a
    float. -/
inductive SampleType where
  | uint16
  | float16
  | float32
  deriving Repr, DecidableEq, Inhabited

def SampleType.bytes : SampleType → Nat
  | .float32 => 4
  | _ => 2

structure Size where
  width : Nat
  height : Nat
  type : SampleType := .uint16
  deriving Repr, Inhabited

def readSize : R Size := do
  let div8 ← bool
  let height ← if div8 then pure (8 * ((← bits 5) + 1)) else u32 1 9 1 13 1 18 1 30
  let ratio ← bits 3
  let width ← match ratio with
    | 0 => if div8 then pure (8 * ((← bits 5) + 1)) else u32 1 9 1 13 1 18 1 30
    | 1 => pure height
    | 2 => pure (height * 12 / 10)
    | 3 => pure (height * 4 / 3)
    | 4 => pure (height * 3 / 2)
    | 5 => pure (height * 16 / 9)
    | 6 => pure (height * 5 / 4)
    | _ => pure (height * 2)
  return { width, height }

def skipBits (n : Nat) : R Unit := do
  let c ← get
  require (c.pos + n ≤ 8 * c.data.size) "truncated"
  set { c with pos := c.pos + n }

def readExtensions : R Unit := do
  let mask ← u64
  let mut lens := #[]
  for i in [0:64] do
    if mask / 2 ^ i % 2 == 1 then lens := lens.push (← u64)
  for n in lens do skipBits n

def readImageHeader : R Size := do
  require ((← bits 16) == 0x0aff) "bad codestream signature"
  let size ← readSize
  require (size.width != 0 && size.height != 0) "empty image"
  require (!(← bool)) "unsupported: default metadata"
  if ← bool then  -- extra fields
    require ((← bits 3) == 0) "unsupported: orientation"
    require (!(← bool)) "unsupported: intrinsic size"
    require (!(← bool)) "unsupported: preview"
    require (!(← bool)) "unsupported: animation"
    fail "unsupported: tone mapping"
  let type ← if ← bool then
      let width ← u32 32 0 16 0 24 0 1 6
      let exponent := (← bits 4) + 1
      require (width == 16 && exponent == 5 || width == 32 && exponent == 8)
        "unsupported: float format"
      pure (if width == 16 then SampleType.float16 else SampleType.float32)
    else
      require ((← u32 8 0 10 0 12 0 1 6) == 16) "unsupported: not 16-bit"
      pure SampleType.uint16
  let _ ← bool  -- 16-bit buffers suffice
  require ((← u32 0 0 1 0 2 4 1 12) == 0) "unsupported: extra channels"
  require (!(← bool)) "unsupported: XYB"
  -- colour encoding
  require (!(← bool)) "unsupported: not grayscale"
  require (!(← bool)) "unsupported: ICC profile"
  require ((← enumU32) == 1) "unsupported: not grayscale"
  let white ← enumU32
  if white == 2 then
    for _ in [0:2] do
      let _ ← u32 0 19 524288 19 1048576 20 2097152 21
  if ← bool then let _ ← bits 24
  else let _ ← enumU32
  let _ ← enumU32  -- rendering intent
  readExtensions
  if !(← bool) then require ((← bits 3) == 0) "unsupported: custom upsampling"
  return { size with type }

/-! ## Frame header and table of contents -/

def readFrameHeader : R Nat := do
  require (!(← bool)) "unsupported: VarDCT frame"
  require ((← bits 2) == 0) "unsupported: frame type"
  require ((← bits 1) == 1) "unsupported: VarDCT frame"
  require ((← u64) == 0) "unsupported: frame flags"
  require (!(← bool)) "unsupported: YCbCr"
  require ((← u32 1 0 2 0 4 0 8 0) == 1) "unsupported: upsampling"
  let groupShift ← bits 2
  require ((← u32 1 0 2 0 3 0 4 3) == 1) "unsupported: passes"
  require (!(← bool)) "unsupported: crop"
  require ((← u32 0 0 1 0 2 0 3 2) == 0) "unsupported: blending"
  require (← bool) "unsupported: more than one frame"
  let nameLen ← u32 0 0 0 4 16 5 48 10
  skipBits (8 * nameLen)
  require (!(← bool)) "unsupported: restoration filters"
  require (!(← bool)) "unsupported: gaborish"
  require ((← bits 2) == 0) "unsupported: edge-preserving filter"
  readExtensions  -- restoration filter
  readExtensions  -- frame
  return groupShift

def permContext (x : Nat) : Nat := min (bitLen x) 7

/-- A permutation as a Lehmer code. -/
def readPermutation (code : Code) (size : Nat) (s : Sym) : R (Array Nat × Sym) := do
  let (stop, s') ← code.read (permContext size) 0 s
  let mut s := s'
  require (stop ≤ size) "bad permutation length"
  let mut remaining := Array.range size
  let mut out := #[]
  let mut prev := 0
  for i in [0:stop] do
    let (v, s') ← code.read (permContext prev) 0 s
    s := s'
    require (v < size - i) "bad permutation entry"
    prev := v
    out := out.push remaining[v]!
    remaining := remaining.extract 0 v ++ remaining.extract (v + 1) remaining.size
  return (out ++ remaining, s)

/-- Byte offset and size of each section, in logical order. -/
def readToc (count : Nat) : R (Array (Nat × Nat)) := do
  let mut perm := Array.range count
  if ← bool then
    let code ← readCode 8
    let s ← code.begin
    let (p, s) ← readPermutation code count s
    code.finish s
    perm := p
  zeroPadToByte
  let mut sizes := #[]
  for _ in [0:count] do
    sizes := sizes.push (← u32 0 10 1024 14 17408 22 4211712 30)
  zeroPadToByte
  let mut acc := (← get).pos / 8
  let mut offs := #[]
  for n in sizes do
    offs := offs.push (acc, n)
    acc := acc + n
  let mut entries := #[]
  for i in [0:count] do
    require (perm[i]! < count) "bad permutation"
    entries := entries.push offs[perm[i]!]!
  return entries

end NanoJpxl
