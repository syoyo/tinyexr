/-
  TinyEXR - verified JPEG XL modular stream header and weighted-predictor
  header parsing.

  Mirrors `wp_header_read`, `read_header` and the `nj_br_read`/`nj_br_u32`
  error semantics used by `deps/nanojpxl/src/nanojpxl_modular.c` for the
  modular stream header (global-tree flag, weighted predictor parameters,
  palette transform descriptors).  MA-tree entropy headers and channel
  decoding remain separate payload-internal boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlBits

namespace Exr.JxlModular

open Exr Exr.JxlBits

/-- Weighted-predictor header fields (`nj_wp_header`). -/
structure WpHeader where
  p1 : Nat
  p2 : Nat
  p3a : Nat
  p3b : Nat
  p3c : Nat
  p3d : Nat
  p3e : Nat
  w0 : Nat
  w1 : Nat
  w2 : Nat
  w3 : Nat
  deriving Repr, DecidableEq

/-- Default weighted-predictor parameters. -/
def defaultWp : WpHeader :=
  { p1 := 16, p2 := 10, p3a := 7, p3b := 7, p3c := 7, p3d := 0, p3e := 0,
    w0 := 13, w1 := 12, w2 := 12, w3 := 12 }

/-- One palette transform descriptor (`nj_palette`). -/
structure PaletteTransform where
  colours : Nat
  deltas : Nat
  predictor : Nat
  deriving Repr, DecidableEq

/-- Decoded modular stream header (`nj_header`). -/
structure ModHeader where
  useGlobalTree : Bool
  wp : WpHeader
  transforms : List PaletteTransform
  deriving Repr, DecidableEq

/-- Result of modular stream-header parsing. -/
inductive HeaderResult where
  | ok (h : ModHeader)
  | unsupported
  | corrupt
  deriving Repr, DecidableEq

/-- Bit read with C `nj_br_read` error semantics: reading `n` bits past the
    end returns 0 and latches `err`; once `err` is set, all reads return 0.
    The returned position is tracked for successful reads. -/
def readBitsC (b : Bytes) (pos : Nat) (err : Bool) (n : Nat) :
    Nat × Nat × Bool :=
  if n == 0 then (0, pos, err)
  else if pos + n ≤ 8 * b.size then
    let v := if err then 0 else peekBits b pos n
    (v, pos + n, err)
  else (0, 8 * b.size, true)

/-- Fixed-selector U32 read with C `nj_br_u32` error semantics. -/
def readU32C (b : Bytes) (pos : Nat) (err : Bool)
    (c0 : Nat) (n0 : Nat) (c1 : Nat) (n1 : Nat)
    (c2 : Nat) (n2 : Nat) (c3 : Nat) (n3 : Nat) : Nat × Nat × Bool :=
  let (sel, p1, e1) := readBitsC b pos err 2
  let (c, n) :=
    match sel with
    | 0 => (c0, n0)
    | 1 => (c1, n1)
    | 2 => (c2, n2)
    | _ => (c3, n3)
  if n == 0 then (c, p1, e1)
  else
    let (v, p2, e2) := readBitsC b p1 e1 n
    (c + v, p2, e2)

/-- Weighted-predictor header with C bit-reader error semantics. -/
def wpHeaderReadC (b : Bytes) (pos : Nat) (err : Bool) :
    WpHeader × Nat × Bool :=
  let (flag, p1, e1) := readBitsC b pos err 1
  if flag == 1 then (defaultWp, p1, e1)
  else
    let (a1, p2, e2) := readBitsC b p1 e1 5
    let (a2, p3, e3) := readBitsC b p2 e2 5
    let (a3, p4, e4) := readBitsC b p3 e3 5
    let (a4, p5, e5) := readBitsC b p4 e4 5
    let (a5, p6, e6) := readBitsC b p5 e5 5
    let (a6, p7, e7) := readBitsC b p6 e6 5
    let (a7, p8, e8) := readBitsC b p7 e7 5
    let (b1, p9, e9) := readBitsC b p8 e8 4
    let (b2, p10, e10) := readBitsC b p9 e9 4
    let (b3, p11, e11) := readBitsC b p10 e10 4
    let (b4, p12, e12) := readBitsC b p11 e11 4
    ({ p1 := a1, p2 := a2, p3a := a3, p3b := a4, p3c := a5, p3d := a6,
       p3e := a7, w0 := b1, w1 := b2, w2 := b3, w3 := b4 }, p12, e12)

/-- Non-error wrapper for weighted-predictor header parsing. -/
def wpHeaderRead (b : Bytes) (pos : Nat) : Option (WpHeader × Nat) :=
  let (w, p, e) := wpHeaderReadC b pos false
  if e then none else some (w, p)

/-- Parse the modular stream header (`read_header`), mirroring exact
    unsupported/corrupt classification including short-read error latching. -/
def readHeader (b : Bytes) (pos0 : Nat) : HeaderResult × Nat := Id.run do
  let (useG, p1, e1) := readBitsC b pos0 false 1
  let (wp, p2, e2) := wpHeaderReadC b p1 e1
  let (nt, p3, e3) := readU32C b p2 e2 0 0 1 0 2 4 18 8
  let mut pos := p3
  let mut err := e3
  if nt > 4 then return (HeaderResult.unsupported, pos)
  let mut trans : List PaletteTransform := []
  for _ in [0:nt] do
    let (t2, p4, e4) := readBitsC b pos err 2
    if t2 != 1 then return (HeaderResult.unsupported, p4)
    pos := p4
    err := e4
    let (a, p5, e5) := readU32C b pos err 0 3 8 6 72 10 1096 13
    let (bb, p6, e6) := readU32C b p5 e5 1 0 3 0 4 0 1 13
    pos := p6
    err := e6
    if a != 0 || bb != 1 then return (HeaderResult.unsupported, pos)
    let (colours, p7, e7) := readU32C b pos err 0 8 256 10 1280 12 5376 16
    let (deltas, p8, e8) := readU32C b p7 e7 0 0 1 8 257 10 1281 16
    let (pred, p9, e9) := readBitsC b p8 e8 4
    pos := p9
    err := e9
    if pred > 13 then return (HeaderResult.corrupt, pos)
    trans := trans ++ [{ colours := colours, deltas := deltas,
                         predictor := pred }]
  if err then (HeaderResult.corrupt, pos)
  else (HeaderResult.ok { useGlobalTree := useG == 1, wp := wp,
                          transforms := trans }, pos)

theorem defaultWp_p1 : defaultWp.p1 = 16 := rfl

theorem defaultWp_p2 : defaultWp.p2 = 10 := rfl

theorem defaultWp_w0 : defaultWp.w0 = 13 := rfl

theorem readBitsC_zero (b : Bytes) (pos : Nat) (err : Bool) :
    readBitsC b pos err 0 = (0, pos, err) := by
  simp [readBitsC]

end Exr.JxlModular
