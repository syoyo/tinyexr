/-
  TinyEXR - verified JPEG XL modular gradient-only / RLE channel fast path.

  Mirrors `nj_dec_is_rle` and `nj_dec_gradient` from
  `deps/nanojpxl/src/nanojpxl_entropy.c`: prefix-only gradient decoding with
  LZ77 previous-value copies, carried state across channels, bit reader
  position tracking and channel row updates.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlChannel

namespace Exr.JxlRle

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlPredictor Exr.JxlWeighted
  Exr.JxlProps Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlChannel

private def defaultPfx : PfxHist :=
  { root := [], sub := [], rootBits := 0, rootMask := 0, subLen := 0,
    singleSymbol := none }

/-- State of the gradient-only loop (`nj_rle`). -/
structure RleState where
  last : Nat := 0
  copy : Nat := 0
  decoded : Nat := 0
  deriving Repr, DecidableEq

/-- `nj_dec_is_rle`: prefix-only stream whose LZ77 copy (if enabled) is special
    distance 1 (previous value). -/
def decIsRle (hdr : DecHeader) (distMultiplier : Nat) : Bool :=
  if !hdr.usePrefix then false
  else if !hdr.lz77Enabled then true
  else if hdr.numDist == 0 then false
  else
    let c := hdr.clusters.getD (hdr.numDist - 1) 0
    let hist := hdr.pfx.getD c defaultPfx
    let cfg := hdr.configs.getD c zeroIntConfig
    distMultiplier != 0 && hist.singleSymbol == some 1 && cfg.split > 1

/-- `nj_dec_gradient`: decode one channel using the gradient predictor with
    prefix-coded tokens and optional previous-value LZ77 copies.  Returns the
    updated state, updated channel and next bit position, or `none` on error
    (corrupt cluster/input or truncated stream). -/
def decGradient (hdr : DecHeader) (b : Bytes) (pos0 : Nat)
    (cluster multiplier : Nat) (state : RleState) (chIn : Channel) :
    Option (RleState × Channel × Nat) := Id.run do
  if cluster >= hdr.numClusters then return none
  let cfg := hdr.configs.getD cluster zeroIntConfig
  let hist := hdr.pfx.getD cluster defaultPfx
  let minSymbol := if hdr.lz77Enabled then hdr.minSymbol else 4294967295
  let mut s := state
  let mut pos := pos0
  let mut ch := chIn
  for y in [0:ch.h] do
    let mut west : Int := 0
    let mut nw : Int := 0
    for x in [0:ch.w] do
      if s.copy > 0 then
        s := { s with copy := s.copy - 1 }
      else
        let (token, p1) ← match pfxRead hist b pos with
          | some v => pure v
          | none => return none
        pos := p1
        if token >= minSymbol then
          if s.decoded == 0 then return none
          let (lenExtra, p2) ← match
              readUint b pos hdr.lzLenConf (token - minSymbol) with
            | some v => pure v
            | none => return none
          pos := p2
          if lenExtra > 4294967295 - hdr.minLength then return none
          let len := lenExtra + hdr.minLength
          if len == 0 then return none
          s := { s with copy := len - 1 }
        else
          let (last, p2) ← match readUint b pos cfg token with
            | some v => pure v
            | none => return none
          pos := p2
          s := { s with last := last }
      s := { s with decoded := s.decoded + 1 }
      let (n, westEff, nwEff) :=
        if y != 0 then
          let n := ch.data.getD ((y - 1) * ch.stride + x) 0
          if x == 0 then (n, n, n) else (n, west, nw)
        else
          let n := if x != 0 then west else 0
          (n, west, n)
      let pred := njGradient n westEff nwEff
      let val := toI32 (unpackSigned s.last * (multiplier : Int) + pred)
      ch := { ch with data := ch.data.set! (y * ch.stride + x) val }
      west := val
      nw := n
  return some (s, ch, pos)

theorem decIsRle_no_prefix (hdr : DecHeader) (distMultiplier : Nat)
    (h : hdr.usePrefix = false) :
    decIsRle hdr distMultiplier = false := by
  unfold decIsRle
  simp [h]

end Exr.JxlRle
