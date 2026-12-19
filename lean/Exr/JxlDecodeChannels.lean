/-
  TinyEXR - verified JPEG XL modular top-level channel decoding dispatch.

  Mirrors `nj_decode_channels` from
  `deps/nanojpxl/src/nanojpxl_modular.c`: single-leaf gradient/RLE fast path,
  weighted-predictor ANS fast path with optional LUT, and fallback to the
  generic channel decode loop, including begin/finalize and channel-stack
  updates.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlRle
import Exr.JxlWpFast

namespace Exr.JxlDecodeChannels

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlPredictor Exr.JxlWeighted
  Exr.JxlProps Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlChannel Exr.JxlRle
  Exr.JxlWpFast

private def defaultNode : MaNode :=
  { property := -1, value := 0, child := 0 }

private def defaultLeaf : MaLeaf :=
  { offset := 0, multiplier := 0, cluster := 0, predictor := 0 }

private def defaultChannel : Channel :=
  { data := #[], stride := 0, w := 0, h := 0 }

/-- Top-level `nj_decode_channels`: choose the single-leaf gradient/RLE fast
    path, the weighted-predictor fast path, or the generic channel loop.
    Returns updated channels, final runtime state and bit position on OK;
    `none` on CORRUPT/unsupported input. -/
def decodeChannels (cfg : MaConfig) (wp : WpHeader) (streamIdx : Nat)
    (b : Bytes) (posStart : Nat) (chansIn : Array Channel) :
    Option (Array Channel × DecRuntime × Nat) := Id.run do
  if chansIn.size == 0 then
    return some (chansIn, { hdr := cfg.dec }, posStart)
  let width := chansIn.foldl (fun m c => if c.w > m then c.w else m) 0
  let raw0 := cfg.raw.getD 0 defaultNode
  let leaf0 :=
    if raw0.property < 0 then cfg.leaves.getD raw0.child defaultLeaf
    else defaultLeaf
  let isRle := cfg.nraw == 1 && raw0.property < 0 &&
    leaf0.predictor == 5 && leaf0.offset == 0 && decIsRle cfg.dec width
  if isRle then
    let (rt0, p0) ← match decBeginRT cfg.dec b posStart with
      | some v => pure v
      | none => return none
    let mut rt := rt0
    let mut pos := p0
    let mut chans := chansIn
    let mut st : RleState := {}
    for ci in [0:chans.size] do
      let ch := chans.getD ci defaultChannel
      if ch.w != 0 && ch.h != 0 then
        match decGradient cfg.dec b pos leaf0.cluster leaf0.multiplier st ch with
        | some (st1, ch1, p1) =>
            st := st1
            pos := p1
            chans := chans.set! ci ch1
        | none => return none
    if !decFinalizeRT rt then return none
    return some (chans, rt, pos)
  else
    let weighted := usesWeighted cfg
    let fastWp := !cfg.dec.usePrefix && !cfg.dec.lz77Enabled &&
      weighted && wpFastTree cfg
    if fastWp then
      let (rt0, p0) ← match decBeginRT cfg.dec b posStart with
        | some v => pure v
        | none => return none
      let rangeOpt := wpFastRange cfg
      let (rLo, rHi) : Int × Int :=
        match rangeOpt with
        | some (lo, hi) => (lo, hi)
        | none => (0, 0)
      let mut state := rt0.state
      let mut pos := p0
      let mut chans := chansIn
      for ci in [0:chans.size] do
        let ch := chans.getD ci defaultChannel
        if ch.w != 0 && ch.h != 0 then
          let sat := maGradientLookup cfg (ci : Int) (streamIdx : Int)
          let lutOpt := match rangeOpt with
            | some (lo, hi) =>
                some (wpFill cfg lo hi (ci : Int) (streamIdx : Int))
            | none => none
          match wpChannel cfg wp lutOpt rLo rHi (ci : Int) (streamIdx : Int)
              sat b pos state ch with
          | some (ch1, state1, p1) =>
              chans := chans.set! ci ch1
              state := state1
              pos := p1
          | none => return none
      let rtFinal := { rt0 with state := state, err := false }
      if !decFinalizeRT rtFinal then return none
      return some (chans, rtFinal, pos)
    else
      decodeChannelsGeneric cfg wp streamIdx b posStart chansIn

theorem decodeChannels_empty (cfg : MaConfig) (wp : WpHeader)
    (streamIdx pos : Nat) (b : Bytes) :
    decodeChannels cfg wp streamIdx b pos #[] =
      some (#[], { hdr := cfg.dec }, pos) := by
  simp [decodeChannels]

end Exr.JxlDecodeChannels
