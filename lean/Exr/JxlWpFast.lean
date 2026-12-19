/-
  TinyEXR - verified JPEG XL modular weighted-predictor channel fast path.

  Mirrors `wp_fast_range`, `wp_fill` and `wp_channel` from
  `deps/nanojpxl/src/nanojpxl_modular.c`: error-range classification, LUT
  construction over property 15 splits, single/ANS symbol reading,
  self-correcting prediction and channel reconstruction with gradient or
  self-correcting leaf predictors.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlChannel

namespace Exr.JxlWpFast

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlPredictor Exr.JxlWeighted
  Exr.JxlProps Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlChannel

private def defaultNode : MaNode :=
  { property := -1, value := 0, child := 0 }

private def defaultLeaf : MaLeaf :=
  { offset := 0, multiplier := 0, cluster := 0, predictor := 0 }

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

/-- `wp_fast_range`: validate a tree for the weighted fast path and return
    the effective weighted-error range `[lo, hi]` (inclusive). -/
def wpFastRange (cfg : MaConfig) : Option (Int × Int) := Id.run do
  let raw := cfg.raw.toArray
  let leaves := cfg.leaves.toArray
  if cfg.nraw == 0 || cfg.nraw > 65535 then return none
  let mut ok := true
  let mut lo : Int := 0
  let mut hi : Int := 0
  let mut seen := false
  for i in [0:cfg.nraw] do
    if ok then
      let n := raw.getD i defaultNode
      if n.property < 0 then
        let p := (leaves.getD n.child defaultLeaf).predictor
        if p != 5 && p != 6 then ok := false
      else if n.property == 15 then
        if n.value < -32768 || n.value > 32768 then ok := false
        else
          if !seen || n.value < lo then lo := n.value
          if !seen || n.value + 1 > hi then hi := n.value + 1
          seen := true
      else if n.property != 0 && n.property != 1 then
        ok := false
  if !ok then return none
  if hi - lo < 32768 then return some (lo, hi) else return none

/-- `wp_fill`: map each weighted error in `[lo, hi]` to the leaf node index
    reached by the MA tree. -/
def wpFill (cfg : MaConfig) (lo hi : Int) (channel stream : Int) :
    Array Nat := Id.run do
  if hi < lo then return #[]
  let nlen := (hi - lo + 1).toNat
  let raw := cfg.raw.toArray
  let mut lut := Array.replicate nlen 0
  let mut stack : List (Nat × Int × Int) := [(cfg.root, lo, hi)]
  while !stack.isEmpty do
    match stack with
    | [] => pure ()
    | (node, itLo, itHi) :: rest =>
        stack := rest
        let n := raw.getD node defaultNode
        if n.property < 0 then
          let count := if itHi < itLo then 0 else (itHi - itLo + 1).toNat
          for k in [0:count] do
            let idxInt := itLo + Int.ofNat k - lo
            if idxInt ≥ 0 && idxInt.toNat < lut.size then
              lut := lut.set! idxInt.toNat node
        else if n.property != 15 then
          let v := if n.property == 0 then channel else stream
          let child := n.child + (if v > n.value then 0 else 1)
          stack := (child, itLo, itHi) :: stack
        else
          if itHi > n.value then
            let lo1 := if itLo > n.value then itLo else n.value + 1
            stack := (n.child, lo1, itHi) :: stack
          if itLo <= n.value then
            let hi1 := if itHi < n.value then itHi else n.value
            stack := (n.child + 1, itLo, hi1) :: stack
  return lut

/-- `wp_channel`: weighted-predictor fast-path channel decode.  `lut` selects
    the LUT form; `none` walks the flattened tree with full neighbour
    properties.  Returns updated channel, decoder state and bit position, or
    `none` on corrupt cluster/stream. -/
def wpChannel (cfg : MaConfig) (wp : WpHeader) (lutOpt : Option (Array Nat))
    (rLo rHi : Int) (channel streamIdx : Int) (saturate : Bool)
    (b : Bytes) (pos0 state0 : Nat) (chIn : Channel) :
    Option (Channel × Nat × Nat) := Id.run do
  let flat ← if lutOpt.isSome then pure [] else
    match flattenMa cfg with
    | some (fs, _) => pure fs
    | none => return none
  let raw := cfg.raw.toArray
  let leaves := cfg.leaves.toArray
  let hdr := cfg.dec
  let mut data := chIn.data
  let mut sc := scReset chIn.w wp
  let mut state := state0
  let mut pos := pos0
  for y in [0:chIn.h] do
    let mut west : Int := 0
    let mut nw : Int := 0
    let mut prevGrad : Int := 0
    if y != 0 then
      west := data.getD ((y - 1) * chIn.stride) 0
      nw := west
    for x in [0:chIn.w] do
      let n : Int :=
        if y != 0 then data.getD ((y - 1) * chIn.stride + x) 0 else west
      let ne : Int :=
        if y != 0 && x + 1 < chIn.w then
          data.getD ((y - 1) * chIn.stride + x + 1) 0
        else n
      let nn : Int :=
        if y > 1 then data.getD ((y - 2) * chIn.stride + x) 0 else n
      let res := scPredict sc n nw ne west nn
      let grad := toI32 (west - nw + n)
      let leaf ← match lutOpt with
        | some lut =>
            let e0 := res.maxError
            let e := if e0 < rLo then rLo else if e0 > rHi then rHi else e0
            let idxInt := e - rLo
            let idx := if idxInt < 0 then 0 else idxInt.toNat
            let nodeIdx := lut.getD idx 0
            let node := raw.getD nodeIdx defaultNode
            pure (leaves.getD node.child defaultLeaf)
        | none =>
            let ww : Int :=
              if x > 1 then data.getD (y * chIn.stride + x - 2) 0 else west
            let c0 := toI32 channel
            let c1 := toI32 streamIdx
            let c2 := toI32 (y : Int)
            let c3 := toI32 (x : Int)
            let c4 := toI32 ((magnitude n : Nat) : Int)
            let c5 := toI32 ((magnitude west : Nat) : Int)
            let c6 := n
            let c7 := west
            let c8 := toI32 (west - prevGrad)
            let c9 := if saturate then saturatedGradient n west nw else grad
            let c10 := toI32 (west - nw)
            let c11 := toI32 (nw - n)
            let c12 := toI32 (n - ne)
            let c13 := toI32 (n - nn)
            let c14 := toI32 (west - ww)
            let c15 := res.maxError
            let cache : Array Int :=
              #[c0, c1, c2, c3, c4, c5, c6, c7,
                c8, c9, c10, c11, c12, c13, c14, c15]
            match maGetLeafFull flat cache.toList none with
            | some l => pure l
            | none => return none
      prevGrad := grad
      if leaf.cluster >= hdr.numClusters then return none
      let hist ← match listGet? hdr.ans leaf.cluster with
        | some h => pure h
        | none => return none
      let cfgCluster ← match listGet? hdr.configs leaf.cluster with
        | some c => pure c
        | none => return none
      let (token, st1, p1) ← match ansReadSymbol hist b pos state with
        | some v => pure v
        | none => return none
      state := st1
      pos := p1
      let (rawTok, p2) ← match readUint b pos cfgCluster token with
        | some v => pure v
        | none => return none
      pos := p2
      let diff := toU32
        (unpackSigned rawTok * (leaf.multiplier : Int) + leaf.offset)
      let pred : Int :=
        if leaf.predictor == 5 then njGradient n west nw
        else toI32 (ashr (res.prediction + 3) 3)
      let value := toI32 ((diff : Int) + pred)
      data := data.set! (y * chIn.stride + x) value
      sc := scRecord sc res value
      west := value
      nw := if y != 0 then n else value
  return some ({ chIn with data := data }, state, pos)

theorem wpFill_empty_range (cfg : MaConfig) (lo hi : Int)
    (channel stream : Int) (h : hi < lo) :
    wpFill cfg lo hi channel stream = #[] := by
  unfold wpFill
  simp [h]

end Exr.JxlWpFast
