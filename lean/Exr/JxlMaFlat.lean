/-
  TinyEXR - verified JPEG XL modular flattened MA-tree construction and leaf
  selection (`ma_flatten` with fold=0 and `ma_get_leaf` property-cache path).

  Mirrors `ma_flatten` and `ma_get_leaf` in
  `deps/nanojpxl/src/nanojpxl_modular.c` for the property-cache (non-channel
  neighbour) path.  Predictor execution and channel payload decoding remain
  separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlMaTree
import Exr.JxlProps

namespace Exr.JxlMaFlat

open Exr Exr.JxlMaTree Exr.JxlProps

/-- Flattened MA-tree entry (`nj_ma_flat`).  Leaf entries use `property = -1`
    and the leaf fields; decision entries use the remaining fields. -/
structure MaFlat where
  property : Int
  offset : Int := 0
  multiplier : Nat := 0
  cluster : Nat := 0
  predictor : Nat := 0
  split0 : Int := 0
  split1 : Int := 0
  split2 : Int := 0
  child : Nat := 0
  prop1 : Int := 0
  prop2 : Int := 0
  deriving Repr, DecidableEq

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

/-- Build the flattened MA tree (`ma_flatten` with `fold = 0`). -/
def flattenMa (cfg : MaConfig) : Option (List MaFlat × Nat) := Id.run do
  let raw := cfg.raw.toArray
  let leaves := cfg.leaves.toArray
  let count := cfg.nraw
  let cap := 4 * count + 8
  let mut bnode := Array.replicate cap 0
  let mut flat := Array.replicate cap
    ({ property := -1, offset := 0, multiplier := 0, cluster := 0,
       predictor := 0, split0 := 0, split1 := 0, split2 := 0, child := 0,
       prop1 := 0, prop2 := 0 } : MaFlat)
  bnode := bnode.set! 0 cfg.root
  let mut n := 1
  let mut fi := 0
  while fi < n do
    let b := bnode.getD fi 0
    let rn := raw.getD b { property := -1, value := 0, child := 0 }
    if rn.property < 0 then
      let lf := leaves.getD rn.child
        { offset := 0, multiplier := 0, cluster := 0, predictor := 0 }
      if fi < cap then
        flat := flat.set! fi
          { property := -1, offset := lf.offset, multiplier := lf.multiplier,
            cluster := lf.cluster, predictor := lf.predictor }
    else
      if n > 4 * count + 4 then return none
      let base := n
      n := n + 4
      let mut entry : MaFlat :=
        { property := rn.property, split0 := rn.value, child := base }
      for side in [0:2] do
        let c := rn.child + side
        let cn := raw.getD c { property := -1, value := 0, child := 0 }
        let slot := base + 2 * side
        let p : Int := if cn.property < 0 then 0 else cn.property
        let s : Int := if cn.property < 0 then 2147483647 else cn.value
        if cn.property < 0 then
          if slot < cap then bnode := bnode.set! slot c
          if slot + 1 < cap then bnode := bnode.set! (slot + 1) c
        else
          if slot < cap then bnode := bnode.set! slot cn.child
          if slot + 1 < cap then bnode := bnode.set! (slot + 1) (cn.child + 1)
        if side == 0 then
          entry := { entry with prop1 := p, split1 := s }
        else
          entry := { entry with prop2 := p, split2 := s }
      if fi < cap then flat := flat.set! fi entry
    fi := fi + 1
  return some (flat.toList.take n, n)

/-- Evaluate the flattened tree with a property cache and optional
    previous-channel context (`ma_get_leaf`; when `ctx = none`, behaves like
    `ps = NULL` and extra-channel properties return 0). -/
def maGetLeafFull (flat : List MaFlat) (cache : List Int)
    (ctx : Option PropContext) : Option MaLeaf :=
  let getProp (p : Int) : Int :=
    if p ≥ 0 && p < 16 then cache.getD p.toNat 0
    else
      match ctx with
      | some c => propsGetExtra c (p - 16).toNat
      | none => 0
  let rec go : Nat → Nat → Option MaLeaf
    | 0, _ => none
    | fuel + 1, idx =>
        match listGet? flat idx with
        | none => none
        | some f =>
            if f.property < 0 then
              some { offset := f.offset, multiplier := f.multiplier,
                     cluster := f.cluster, predictor := f.predictor }
            else
              let v0 := getProp f.property
              let v1 := getProp f.prop1
              let v2 := getProp f.prop2
              let off0 := if v1 ≤ f.split1 then 1 else 0
              let off1 := if v2 ≤ f.split2 then 3 else 2
              let off := if v0 ≤ f.split0 then off1 else off0
              go fuel (f.child + off)
  go (flat.length + 1) 0

/-- Evaluate the flattened tree with a property cache only (`ps = NULL`). -/
def maGetLeaf (flat : List MaFlat) (cache : List Int) : Option MaLeaf :=
  maGetLeafFull flat cache none

private def putU32 (acc : List Nat) (v : Nat) : List Nat :=
  acc ++ [v % 256, (v / 256) % 256, (v / 65536) % 256,
          (v / 16777216) % 256]

private def intToU32 (x : Int) : Nat :=
  if x ≥ 0 then x.toNat % 2 ^ 32
  else ((x + 2 ^ 32 : Int).toNat) % 2 ^ 32

private def serializeFlatEntry (acc : List Nat) (f : MaFlat) : List Nat :=
  if f.property < 0 then
    putU32 (putU32 (putU32 (putU32 (putU32 acc (intToU32 f.property))
      (intToU32 f.offset)) f.multiplier) f.cluster) f.predictor
  else
    putU32 (putU32 (putU32 (putU32 (putU32 (putU32 (putU32 acc
      (intToU32 f.property)) (intToU32 f.split0)) (intToU32 f.split1))
      (intToU32 f.split2)) f.child) (intToU32 f.prop1)) (intToU32 f.prop2)

/-- Canonical flat-table serialization for the differential checker. -/
def serializeFlat (fs : List MaFlat) : List Nat :=
  fs.foldl serializeFlatEntry (putU32 [] fs.length)

/-- Canonical 16-byte leaf serialization: offset, multiplier, cluster,
    predictor as 32-bit little-endian words. -/
def serializeLeaf (l : MaLeaf) : List Nat :=
  putU32 (putU32 (putU32 (putU32 [] (intToU32 l.offset))
    l.multiplier) l.cluster) l.predictor

theorem serializeFlat_nil : serializeFlat [] = [0, 0, 0, 0] := by
  simp [serializeFlat, putU32]

theorem maGetLeaf_eq_full_none (flat : List MaFlat) (cache : List Int) :
    maGetLeaf flat cache = maGetLeafFull flat cache none := rfl

end Exr.JxlMaFlat
