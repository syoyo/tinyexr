/-
  TinyEXR - verified JPEG XL modular MA-tree header/config parser.

  Mirrors `nj_ma_config_read` (node/leaf entropy stream, size limits, predictor
  and multiplier validation, queue/contiguity/root/cycle checks, child
  clustering from the channel decoder header, and fold-0 flattening size) in
  `deps/nanojpxl/src/nanojpxl_modular.c`.  Flat-tree predictor execution and
  channel payload decoding remain separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlFullStream

namespace Exr.JxlMaTree

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode Exr.JxlFullStream

/-- Signed zigzag unpacking (`nj_unpack_signed`). -/
def unpackSigned (u : Nat) : Int :=
  let u32 : Nat := u % 4294967296
  if u32 % 2 == 0 then Int.ofNat (u32 / 2)
  else -Int.ofNat (u32 / 2 + 1)

/-- One MA-tree node (`nj_ma_node`). -/
structure MaNode where
  property : Int
  value : Int
  child : Nat
  deriving Repr, DecidableEq

/-- One MA-tree leaf (`nj_ma_leaf`). -/
structure MaLeaf where
  offset : Int
  multiplier : Nat
  cluster : Nat
  predictor : Nat
  deriving Repr, DecidableEq

/-- Decoded modular MA-tree configuration subset. -/
structure MaConfig where
  raw : List MaNode
  nraw : Nat
  root : Nat
  leaves : List MaLeaf
  nleaves : Nat
  nflat : Nat
  dec : DecHeader
  deriving Repr, DecidableEq

private def nodeGet (raw : Array MaNode) (i : Nat) : MaNode :=
  raw.getD i { property := -1, value := 0, child := 0 }

/-- Fold-0 flattening size / non-flattenability check (`ma_flatten` with
    `fold = 0`): returns the final flat entry count or `none` when the
    > 4*count+4 guard fires. -/
def flattenNflat (raw : Array MaNode) (count root : Nat) : Option Nat := Id.run do
  let cap := 4 * count + 8
  let mut bnode := Array.replicate cap 0
  bnode := bnode.set! 0 root
  let mut n := 1
  let mut fi := 0
  while fi < n do
    let b := bnode.getD fi 0
    if (nodeGet raw b).property < 0 then
      pure ()
    else
      if n > 4 * count + 4 then return none
      let base := n
      n := n + 4
      for side in [0:2] do
        let c := (nodeGet raw b).child + side
        let slot := base + 2 * side
        let cn := nodeGet raw c
        if cn.property < 0 then
          if slot < cap then bnode := bnode.set! slot c
          if slot + 1 < cap then bnode := bnode.set! (slot + 1) c
        else
          if slot < cap then bnode := bnode.set! slot cn.child
          if slot + 1 < cap then bnode := bnode.set! (slot + 1) (cn.child + 1)
    fi := fi + 1
  return some n

private def read1 (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  readBits b pos 1

/-- Parse an MA-tree header/config (`nj_ma_config_read`) starting at a bit
    position. -/
def maConfigReadFrom (b : Bytes) (posStart : Nat) (nodeLimit : Nat) :
    Option (MaConfig × Nat) := Id.run do
  let (treeHdr, p1) ← match decInitParseFullFrom b posStart 6 with
    | none => return none
    | some v => v
  let (treeRT0, pb) ← match decBeginRT treeHdr b p1 with
    | none => return none
    | some v => v
  let mut rt := treeRT0
  let mut pos := pb
  let mut nodesLeft := 1
  let mut count := 0
  let mut raw : Array MaNode := #[]
  let mut leaves : Array MaLeaf := #[]
  let mut ctxCount := 0
  while nodesLeft > 0 do
    if count ≥ 67108864 || count > nodeLimit then return none
    nodesLeft := nodesLeft - 1
    let (rt1, q1, property) ← match decReadRT rt b pos 1 0 with
      | none => return none
      | some v => v
    rt := rt1
    pos := q1
    if property > 256 then return none
    let mut node : MaNode := { property := 0, value := 0, child := 0 }
    if property > 0 then
      node := { node with property := (property : Int) - 1 }
      let (rt2, q2, valTok) ← match decReadRT rt b pos 0 0 with
        | none => return none
        | some v => v
      rt := rt2
      pos := q2
      node := { node with value := unpackSigned valTok }
      nodesLeft := nodesLeft + 2
    else
      let (rt2, q2, pred) ← match decReadRT rt b pos 2 0 with
        | none => return none
        | some v => v
      rt := rt2
      pos := q2
      if pred > 13 then return none
      let (rt3, q3, offTok) ← match decReadRT rt b pos 3 0 with
        | none => return none
        | some v => v
      rt := rt3
      pos := q3
      let (rt4, q4, mulLog) ← match decReadRT rt b pos 4 0 with
        | none => return none
        | some v => v
      rt := rt4
      pos := q4
      if mulLog > 30 then return none
      let (rt5, q5, mulBits) ← match decReadRT rt b pos 5 0 with
        | none => return none
        | some v => v
      rt := rt5
      pos := q5
      if mulBits > (1 <<< (31 - mulLog)) - 2 then return none
      let leaf : MaLeaf :=
        { offset := unpackSigned offTok, multiplier := (mulBits + 1) <<< mulLog,
          cluster := 0, predictor := pred }
      leaves := leaves.push leaf
      node := { property := -1, value := 0, child := ctxCount }
      ctxCount := ctxCount + 1
    raw := raw.push node
    count := count + 1
  if !decFinalizeRT rt then return none
  let (chHdr, _p2) ← match decInitParseFullFrom b pos ctxCount with
    | none => return none
    | some v => v
  if ctxCount > chHdr.numDist then return none
  for i in [0:ctxCount] do
    let cluster := chHdr.clusters.getD i 0
    if i < leaves.size then
      let old := leaves.getD i
        { offset := 0, multiplier := 0, cluster := 0, predictor := 0 }
      leaves := leaves.set! i { old with cluster := cluster }
  -- queue / contiguity / root validation
  let mut dq := Array.replicate (count + 2) 0
  let mut head := 0
  let mut tail := 0
  let mut i := count
  while i > 0 do
    let idx := i - 1
    if (nodeGet raw idx).property ≥ 0 then
      if tail - head < 2 then return none
      let right := dq.getD head 0
      let left := dq.getD (head + 1) 0
      head := head + 2
      if right != left + 1 then return none
      raw := raw.set! idx { nodeGet raw idx with child := left }
    if tail < dq.size then dq := dq.set! tail idx
    tail := tail + 1
    i := i - 1
  if tail - head != 1 then return none
  let root := dq.getD head 0
  for j in [0:count] do
    let n := nodeGet raw j
    if n.property < 0 then
      pure ()
    else
      if n.child ≤ j || n.child + 1 ≥ count then return none
  let nflat ← match flattenNflat raw count root with
    | none => return none
    | some v => v
  let cfg : MaConfig :=
    { raw := raw.toList, nraw := count, root, leaves := leaves.toList,
      nleaves := ctxCount, nflat, dec := chHdr }
  return some (cfg, chHdr.nextPos)

/-- Parse an MA-tree header/config (`nj_ma_config_read`) from bit position 0. -/
def maConfigRead (b : Bytes) (nodeLimit : Nat) : Option (MaConfig × Nat) :=
  maConfigReadFrom b 0 nodeLimit

private def putU32 (acc : List Nat) (v : Nat) : List Nat :=
  acc ++ [v % 256, (v / 256) % 256, (v / 65536) % 256,
          (v / 16777216) % 256]

private def intToU32 (x : Int) : Nat :=
  if x ≥ 0 then (x.toNat) % 2 ^ 32
  else ((x + 2 ^ 32 : Int).toNat) % 2 ^ 32

/-- Canonical serialization used by the differential checker. -/
def serializeMa (cfg : MaConfig) : List Nat :=
  let acc := putU32 (putU32 (putU32 (putU32 [] cfg.nraw) cfg.root)
    cfg.nleaves) cfg.nflat
  let acc := cfg.raw.foldl (fun a n =>
    putU32 (putU32 (putU32 a (intToU32 n.property)) (intToU32 n.value))
      n.child) acc
  cfg.leaves.foldl (fun a l =>
    putU32 (putU32 (putU32 (putU32 a l.predictor) l.cluster)
      l.multiplier) (intToU32 l.offset)) acc

theorem unpackSigned_zero : unpackSigned 0 = 0 := by simp [unpackSigned]

theorem unpackSigned_one : unpackSigned 1 = -1 := by simp [unpackSigned]

end Exr.JxlMaTree
