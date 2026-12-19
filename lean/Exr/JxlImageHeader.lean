/-
  TinyEXR - verified JPEG XL codestream image and frame header parsing.

  Mirrors `nj_read_extensions`, `read_image_header` and `read_frame_header`
  in `deps/nanojpxl/src/nanojpxl_decode.c`, including the C bit-reader
  error-latching semantics and exact OK / UNSUPPORTED / CORRUPT
  classification.  Frame sections, TOC and payload decoding remain separate
  boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlModular

namespace Exr.JxlImageHeader

open Exr Exr.JxlBits Exr.JxlModular

/-- Error-aware `nj_br_skip`: advances by `n` bits or latches error at EOF. -/
def skipBitsC (b : Bytes) (pos : Nat) (err : Bool) (n : Nat) :
    Nat × Bool :=
  if n == 0 then (pos, err)
  else if pos + n ≤ 8 * b.size then (pos + n, err)
  else (8 * b.size, true)

/-- Error-aware `nj_br_u64`. -/
private def u64Loop (b : Bytes) (value : Nat) (pos : Nat) (err : Bool)
    (shift : Nat) : Nat → Nat × Nat × Bool
  | 0 => (value, pos, err)
  | fuel + 1 =>
      let (bit, p1, e1) := readBitsC b pos err 1
      if bit != 1 then (value, p1, e1)
      else if shift == 60 then
        let (v, p2, e2) := readBitsC b p1 e1 4
        (value + v * 2 ^ 60, p2, e2)
      else
        let (v, p2, e2) := readBitsC b p1 e1 8
        u64Loop b (value + v * 2 ^ shift) p2 e2 (shift + 8) fuel

def readU64C (b : Bytes) (pos : Nat) (err : Bool) : Nat × Nat × Bool :=
  let (sel, p1, e1) := readBitsC b pos err 2
  match sel with
  | 0 => (0, p1, e1)
  | 1 =>
      let (v, p2, e2) := readBitsC b p1 e1 4
      (v + 1, p2, e2)
  | 2 =>
      let (v, p2, e2) := readBitsC b p1 e1 8
      (v + 17, p2, e2)
  | _ =>
      let (v, p2, e2) := readBitsC b p1 e1 12
      u64Loop b v p2 e2 12 8

/-- Error-aware `nj_br_enum`. -/
def readEnumC (b : Bytes) (pos : Nat) (err : Bool) : Nat × Nat × Bool :=
  readU32C b pos err 0 0 1 0 2 4 18 6

/-- Error-aware image size header (`nj_read_size`). -/
def readSizeC (b : Bytes) (pos : Nat) (err : Bool) :
    Nat × Nat × Nat × Bool :=
  let (divBit, p1, e1) := readBitsC b pos err 1
  let div8 := divBit == 1
  let (h, p2, e2) :=
    if div8 then
      let (v, q, e) := readBitsC b p1 e1 5
      (8 * (v + 1), q, e)
    else readU32C b p1 e1 1 9 1 13 1 18 1 30
  let (ratio, p3, e3) := readBitsC b p2 e2 3
  let (w, p4, e4) :=
    if ratio == 0 then
      if div8 then
        let (v, q, e) := readBitsC b p3 e3 5
        (8 * (v + 1), q, e)
      else readU32C b p3 e3 1 9 1 13 1 18 1 30
    else
      let w :=
        match ratio with
        | 1 => h
        | 2 => (h * 12 / 10) % 2 ^ 32
        | 3 => (h * 4 / 3) % 2 ^ 32
        | 4 => (h * 3 / 2) % 2 ^ 32
        | 5 => (h * 16 / 9) % 2 ^ 32
        | 6 => (h * 5 / 4) % 2 ^ 32
        | _ => (h * 2) % 2 ^ 32
      (w, p3, e3)
  (w, h, p4, e4)

private def extLoop (b : Bytes) (mask total pos : Nat) (err : Bool) :
    Nat → Nat × Bool
  | 0 => skipBitsC b pos err total
  | fuel + 1 =>
      -- i = 64 - fuel - 1
      let i := 63 - fuel
      if (mask / 2 ^ i) % 2 == 1 then
        let (n, p1, e1) := readU64C b pos err
        if n > 2 ^ 32 || total > 2 ^ 32 then (p1, true)
        else extLoop b mask (total + n) p1 e1 fuel
      else extLoop b mask total pos err fuel

/-- Error-aware `nj_read_extensions`. -/
def readExtensionsC (b : Bytes) (pos : Nat) (err : Bool) : Nat × Bool :=
  let (mask, p1, e1) := readU64C b pos err
  extLoop b mask 0 p1 e1 64

/-- Decoded image header subset. -/
structure ImageHeader where
  width : Nat
  height : Nat
  sampleType : Nat
  deriving Repr, DecidableEq

inductive ImageResult where
  | ok (h : ImageHeader)
  | unsupported
  | corrupt
  deriving Repr, DecidableEq

/-- Parse the codestream image header (`read_image_header`). -/
def readImageHeader (b : Bytes) (pos0 : Nat) : ImageResult × Nat := Id.run do
  let (magic, p1, e1) := readBitsC b pos0 false 16
  if magic != 0x0aff then return (ImageResult.corrupt, p1)
  let (w, h, p2, e2) := readSizeC b p1 e1
  if e2 || w == 0 || h == 0 then return (ImageResult.corrupt, p2)
  let (defMeta, p3, e3) := readBitsC b p2 e2 1
  if defMeta != 0 then return (ImageResult.unsupported, p3)
  let (extra, p4, e4) := readBitsC b p3 e3 1
  if extra != 0 then return (ImageResult.unsupported, p4)
  let (isFloat, p5, e5) := readBitsC b p4 e4 1
  let mut pos := p5
  let mut err := e5
  let mut sampleType := 0
  if isFloat != 0 then
    let (bits, q1, f1) := readU32C b pos err 32 0 16 0 24 0 1 6
    pos := q1; err := f1
    let (eb, q2, f2) := readBitsC b pos err 4
    pos := q2; err := f2
    let exponentBits := eb + 1
    if !((bits == 16 && exponentBits == 5) ||
         (bits == 32 && exponentBits == 8)) then
      return (ImageResult.unsupported, pos)
    sampleType := if bits == 16 then 1 else 2
  else
    let (bits, q1, f1) := readU32C b pos err 8 0 10 0 12 0 1 6
    pos := q1; err := f1
    if bits != 16 then return (ImageResult.unsupported, pos)
    sampleType := 0
  let (_, q3, f3) := readBitsC b pos err 1
  pos := q3; err := f3
  let (extraField, q4, f4) := readU32C b pos err 0 0 1 0 2 4 1 12
  pos := q4; err := f4
  if extraField != 0 then return (ImageResult.unsupported, pos)
  let (xyb, q5, f5) := readBitsC b pos err 1
  pos := q5; err := f5
  if xyb != 0 then return (ImageResult.unsupported, pos)
  let (defColour, q6, f6) := readBitsC b pos err 1
  pos := q6; err := f6
  if defColour != 0 then return (ImageResult.unsupported, pos)
  let (icc, q7, f7) := readBitsC b pos err 1
  pos := q7; err := f7
  if icc != 0 then return (ImageResult.unsupported, pos)
  let (gray, q8, f8) := readEnumC b pos err
  pos := q8; err := f8
  if gray != 1 then return (ImageResult.unsupported, pos)
  let (white, q9, f9) := readEnumC b pos err
  pos := q9; err := f9
  if white == 2 then
    for _ in [0:2] do
      let (_, r1, g1) := readU32C b pos err 0 19 524288 19 1048576 20 2097152 21
      pos := r1; err := g1
  let (intentFlag, q10, f10) := readBitsC b pos err 1
  pos := q10; err := f10
  if intentFlag != 0 then
    let (_, r1, g1) := readBitsC b pos err 24
    pos := r1; err := g1
  else
    let (_, r1, g1) := readEnumC b pos err
    pos := r1; err := g1
  let (_, r1, g1) := readEnumC b pos err
  pos := r1; err := g1
  let (pExt, eExt) := readExtensionsC b pos err
  pos := pExt; err := eExt
  let (noCustom, q11, f11) := readBitsC b pos err 1
  pos := q11; err := f11
  if noCustom == 0 then
    let (extra3, q12, f12) := readBitsC b pos err 3
    pos := q12; err := f12
    if extra3 != 0 then return (ImageResult.unsupported, pos)
  if err then return (ImageResult.corrupt, pos)
  return (ImageResult.ok { width := w, height := h, sampleType }, pos)

/-- Decoded frame header subset. -/
structure FrameHeader where
  groupShift : Nat
  deriving Repr, DecidableEq

inductive FrameResult where
  | ok (h : FrameHeader)
  | unsupported
  | corrupt
  deriving Repr, DecidableEq

/-- Parse the codestream frame header (`read_frame_header`). -/
def readFrameHeader (b : Bytes) (pos0 : Nat) : FrameResult × Nat := Id.run do
  let mut pos := pos0
  let mut err := false
  let (varDefault, p1, e1) := readBitsC b pos err 1
  pos := p1; err := e1
  if varDefault != 0 then return (FrameResult.unsupported, pos)
  let (regular, p2, e2) := readBitsC b pos err 2
  pos := p2; err := e2
  if regular != 0 then return (FrameResult.unsupported, pos)
  let (modular, p3, e3) := readBitsC b pos err 1
  pos := p3; err := e3
  if modular != 1 then return (FrameResult.unsupported, pos)
  let (flags, p4, e4) := readU64C b pos err
  pos := p4; err := e4
  if flags != 0 then return (FrameResult.unsupported, pos)
  let (ycbcr, p5, e5) := readBitsC b pos err 1
  pos := p5; err := e5
  if ycbcr != 0 then return (FrameResult.unsupported, pos)
  let (enc, p6, e6) := readU32C b pos err 1 0 2 0 4 0 8 0
  pos := p6; err := e6
  if enc != 1 then return (FrameResult.unsupported, pos)
  let (groupShift, p7, e7) := readBitsC b pos err 2
  pos := p7; err := e7
  let (passes, p8, e8) := readU32C b pos err 1 0 2 0 3 0 4 3
  pos := p8; err := e8
  if passes != 1 then return (FrameResult.unsupported, pos)
  let (crop, p9, e9) := readBitsC b pos err 1
  pos := p9; err := e9
  if crop != 0 then return (FrameResult.unsupported, pos)
  let (replace, p10, e10) := readU32C b pos err 0 0 1 0 2 0 3 2
  pos := p10; err := e10
  if replace != 0 then return (FrameResult.unsupported, pos)
  let (onlyFrame, p11, e11) := readBitsC b pos err 1
  pos := p11; err := e11
  if onlyFrame != 1 then return (FrameResult.unsupported, pos)
  let (name, p12, e12) := readU32C b pos err 0 0 0 4 16 5 48 10
  pos := p12; err := e12
  let (pSkip, eSkip) := skipBitsC b pos err (name * 8)
  pos := pSkip; err := eSkip
  let (defFilters, p13, e13) := readBitsC b pos err 1
  pos := p13; err := e13
  if defFilters != 0 then return (FrameResult.unsupported, pos)
  let (gaborish, p14, e14) := readBitsC b pos err 1
  pos := p14; err := e14
  if gaborish != 0 then return (FrameResult.unsupported, pos)
  let (epf, p15, e15) := readBitsC b pos err 2
  pos := p15; err := e15
  if epf != 0 then return (FrameResult.unsupported, pos)
  let (pE1, eE1) := readExtensionsC b pos err
  pos := pE1; err := eE1
  let (pE2, eE2) := readExtensionsC b pos err
  pos := pE2; err := eE2
  if err then return (FrameResult.corrupt, pos)
  return (FrameResult.ok { groupShift }, pos)

theorem skipBitsC_zero (b : Bytes) (pos : Nat) (err : Bool) :
    skipBitsC b pos err 0 = (pos, err) := by
  simp [skipBitsC]

end Exr.JxlImageHeader
