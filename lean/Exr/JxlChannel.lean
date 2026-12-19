/-
  TinyEXR - verified JPEG XL modular generic channel payload decoding.

  Mirrors the generic path of `nj_decode_channels` in
  `deps/nanojpxl/src/nanojpxl_modular.c`: tree property classification
  (`uses_weighted`, `uses_neighbour_properties`, `ma_gradient_lookup`),
  per-channel predictor state with previous-channel context, MA-tree leaf
  selection, clustered entropy symbol reads (`nj_dec_read_clustered` with
  LZ77/multiplier support from `Exr/JxlDecode.lean`), value reconstruction,
  and predictor recording.  Fast-path dispatch (`wp_channel`/LUT/RLE) and
  error-code distinctions beyond OK/CORRUPT remain documented boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlMaFlat

namespace Exr.JxlChannel

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlPredictor Exr.JxlWeighted
  Exr.JxlProps Exr.JxlMaTree Exr.JxlMaFlat

private def defaultNode : MaNode :=
  { property := -1, value := 0, child := 0 }

private def defaultLeaf : MaLeaf :=
  { offset := 0, multiplier := 0, cluster := 0, predictor := 0 }

private def defaultChannel : Channel :=
  { data := #[], stride := 0, w := 0, h := 0 }

/-- `uses_weighted`: tree uses property 15 or a self-correcting leaf. -/
def usesWeighted (cfg : MaConfig) : Bool :=
  let raw := cfg.raw.toArray
  let leaves := cfg.leaves.toArray
  (List.range cfg.nraw).any fun i =>
    let n := raw.getD i defaultNode
    n.property == 15 ||
      (n.property < 0 &&
        (leaves.getD n.child defaultLeaf).predictor == 6)

/-- `uses_neighbour_properties`: tree reads any property outside 0,1,15. -/
def usesNeighbourProperties (cfg : MaConfig) : Bool :=
  let raw := cfg.raw.toArray
  (List.range cfg.nraw).any fun i =>
    let p := (raw.getD i defaultNode).property
    p >= 0 && p != 0 && p != 1 && p != 15

/-- `saturated_gradient`: 64-bit `n + w - nw` clamped to int32. -/
def saturatedGradient (n w nw : Int) : Int :=
  let v := n + w - nw
  if v > 2147483647 then 2147483647
  else if v < -2147483648 then -2147483648
  else v

/-- `magnitude`: unsigned 32-bit magnitude of an int32 value. -/
def magnitude (v : Int) : Nat :=
  toU32 (if v < 0 then -v else v)

/-- `wp_fast_tree`: no tree property >=16 and only gradient/self-correcting
    leaves. -/
def wpFastTree (cfg : MaConfig) : Bool :=
  let raw := cfg.raw.toArray
  let leaves := cfg.leaves.toArray
  (List.range cfg.nraw).all fun i =>
    let n := raw.getD i defaultNode
    if n.property >= 16 then false
    else if n.property < 0 then
      let p := (leaves.getD n.child defaultLeaf).predictor
      p == 5 || p == 6
    else true

/-- `ma_gradient_lookup`: decides whether the tree for this channel/stream is
    a plain gradient leaf lookup over property 9 only.  (Workspace failure
    `-1` is not modelled.) -/
def maGradientLookup (cfg : MaConfig) (channel stream : Int) : Bool := Id.run do
  let raw := cfg.raw.toArray
  let leaves := cfg.leaves.toArray
  let size := if cfg.nraw == 0 then 1 else cfg.nraw
  let mut reach := Array.replicate size false
  let mut ok := true
  if cfg.root < cfg.nraw && cfg.root < size then
    reach := reach.set! cfg.root true
  let mut i := cfg.root
  while ok && i < cfg.nraw do
    if reach.getD i false then
      let n := raw.getD i defaultNode
      if n.property < 0 then
        let l := leaves.getD n.child defaultLeaf
        ok := l.predictor == 5 && l.offset == 0 && l.multiplier == 1
      else if n.property < 2 then
        let v := if n.property == 0 then channel else stream
        let idx := n.child + (if v > n.value then 0 else 1)
        if idx < size then reach := reach.set! idx true
      else
        ok := n.property == 9 && n.value >= -8193 && n.value <= 8190
        if n.child < size then reach := reach.set! n.child true
        if n.child + 1 < size then reach := reach.set! (n.child + 1) true
    i := i + 1
  return ok

/-- Previous channels with matching dimensions, in descending channel index
    order, capped at `NJ_MAX_TRANSFORMS + 1` entries (9). -/
def prevChannels (chans : Array Channel) (ci w h : Nat) : List Nat :=
  let rec go (ks : List Nat) (acc : List Nat) : List Nat :=
    match ks with
    | [] => acc.reverse
    | k :: rest =>
        if acc.length >= 9 then acc.reverse
        else
          let c := chans.getD k defaultChannel
          if c.w == w && c.h == h then go rest (k :: acc)
          else go rest acc
  go (List.range ci).reverse []

/-- Generic `nj_decode_channels` path (prefix/ANS/LZ77 decoder runtime shared
    with `Exr/JxlDecode.lean`).  Returns updated channels, runtime state and
    bit position on OK; `none` on CORRUPT/unsupported input. -/
def decodeChannelsGeneric (cfg : MaConfig) (wp : WpHeader) (streamIdx : Nat)
    (b : Bytes) (posStart : Nat) (chansIn : Array Channel) :
    Option (Array Channel × DecRuntime × Nat) := Id.run do
  if chansIn.size == 0 then
    return some (chansIn, { hdr := cfg.dec }, posStart)
  let flat ← match flattenMa cfg with
    | some (fs, _) => pure fs
    | none => return none
  let weighted := usesWeighted cfg
  let full := usesNeighbourProperties cfg
  let (rt0, p0) ← match decBeginRT cfg.dec b posStart with
    | some v => pure v
    | none => return none
  let mut rt := rt0
  let mut pos := p0
  let mut chans := chansIn
  let width := chans.foldl (fun m c => if c.w > m then c.w else m) 0
  for ci in [0:chans.size] do
    let ch0 := chans.getD ci defaultChannel
    if ch0.w != 0 && ch0.h != 0 then
      let sat := maGradientLookup cfg (ci : Int) (streamIdx : Int)
      let prevFull := prevChannels chans ci ch0.w ch0.h
      let prevCtx := (prevFull.take 5).toArray
      let mut ps := predReset ch0.w
      let mut sc := scReset ch0.w wp
      for y in [0:ch0.h] do
        for x in [0:ch0.w] do
          let scOpt := if weighted then some sc else none
          let props0 := propsCompute ps scOpt (ci : Int) (streamIdx : Int)
          let props :=
            if full && sat then
              { props0 with cache :=
                  props0.cache.set! 9 (saturatedGradient ps.n ps.w ps.nw) }
            else props0
          let ctx : PropContext :=
            { x := ps.x, y := ps.y, prev := prevCtx,
              chans := chans.map (fun c => some c) }
          let leaf ← match maGetLeafFull flat props.cache.toList (some ctx) with
            | some l => pure l
            | none => return none
          let (rt1, p1, rawTok) ←
            match decReadClusteredRT rt b pos leaf.cluster width with
            | some v => pure v
            | none => return none
          rt := rt1
          pos := p1
          let diff := toU32
            (unpackSigned rawTok * (leaf.multiplier : Int) + leaf.offset)
          let pred := predictSample ps leaf.predictor props.sc.prediction
          let value := toI32 ((diff : Int) + pred)
          let cur := chans.getD ci defaultChannel
          let idx := y * ch0.stride + x
          chans := chans.set! ci
            { cur with data := cur.data.set! idx value }
          if weighted then
            let ws1 := weightedRecord { ps := ps, sc := sc } value
            ps := ws1.ps
            sc := ws1.sc
          else
            ps := predRecord ps value
  if !decFinalizeRT rt then return none
  return some (chans, rt, pos)

theorem saturatedGradient_zero : saturatedGradient 0 0 0 = 0 := by decide

end Exr.JxlChannel
