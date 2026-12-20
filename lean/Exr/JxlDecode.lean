/-
  TinyEXR - verified JPEG XL entropy decoder symbol/permutation execution.

  Models the non-LZ77 symbol-reading path used by TOC permutation decoding:
  `dec_read_symbol`, `nj_dec_read`/`nj_dec_read_clustered` (without LZ77),
  `nj_read_uint`, `perm_context` and `nj_read_permutation` (Lehmer/Fenwick
  tree unranking).  LZ77 copy/distance decoding remains a separate
  boundary.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlStream

namespace Exr.JxlDecode

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

private def lowbit (n : Nat) : Nat :=
  let rec go : Nat → Nat → Nat
    | 0, _ => 1
    | fuel + 1, m => if m % 2 == 1 then 1 else 2 * go fuel (m / 2)
  go 64 n

/-- Decode one entropy symbol from `cluster`, returning
    `(symbol, newState, nextBitPos)`. -/
def decReadSymbol (hdr : DecHeader) (b : Bytes) (pos state cluster : Nat) :
    Option (Nat × Nat × Nat) :=
  if cluster ≥ hdr.numClusters then none
  else if hdr.usePrefix then
    match listGet? hdr.pfx cluster with
    | none => none
    | some h =>
        match pfxRead h b pos with
        | none => none
        | some (sym, p) => some (sym, state, p)
  else
    match listGet? hdr.ans cluster with
    | none => none
    | some h => ansReadSymbol h b pos state

/-- Cluster-aware integer read without LZ77 (`nj_dec_read` /
    `nj_dec_read_clustered`): decode a token symbol, then expand it with the
    cluster's integer config. -/
def decRead (hdr : DecHeader) (b : Bytes) (pos state ctxIdx : Nat) :
    Option (Nat × Nat × Nat) :=
  if ctxIdx ≥ hdr.numDist || hdr.lz77Enabled then none
  else
    let cluster := hdr.clusters.getD ctxIdx 0
    if cluster ≥ hdr.numClusters then none
    else
      match decReadSymbol hdr b pos state cluster with
      | none => none
      | some (token, st1, p1) =>
          match listGet? hdr.configs cluster with
          | none => none
          | some cfg =>
              match readUint b p1 cfg token with
              | none => none
              | some (v, p2) => some (v, st1, p2)

/-- `perm_context`: bit-length clamped to 7. -/
def permContext (x : Nat) : Nat := min (bitlen x) 7

/-- Decode a Lehmer-coded permutation (`nj_read_permutation`) over any
    decoder-state type `σ`: `rd s pos ctx` performs one `nj_dec_read`. Returns
    the permutation, new decoder state and next bit position. -/
def readPermutationWith {σ : Type} (rd : σ → Nat → Nat → Option (Nat × σ × Nat))
    (pos0 : Nat) (state0 : σ) (size skip : Nat) :
    Option (List Nat × σ × Nat) := Id.run do
  if skip > size then return none
  let mut pos := pos0
  let mut state := state0
  let (endVal, st1, p1) ← match rd state pos (permContext size) with
    | none => return none
    | some v => v
  pos := p1
  state := st1
  if endVal > size - skip then return none
  let mut lehmer := Array.replicate endVal 0
  let mut prev := 0
  for i in [0:endVal] do
    let (v, st2, p2) ← match rd state pos (permContext prev) with
      | none => return none
      | some x => x
    pos := p2
    state := st2
    if skip + i > size || v ≥ size - skip - i then return none
    lehmer := lehmer.set! i v
    prev := v
  let n := size - skip
  let mut out := Array.replicate size 0
  for i in [0:skip] do
    out := out.set! i i
  if endVal == 0 then
    for i in [0:n] do
      out := out.set! (skip + i) (skip + i)
    return some (out.toList, state, pos)
  if n > (1 <<< 30) then return none
  let mut log2n := 0
  while (1 <<< log2n) < n do
    log2n := log2n + 1
  let padded := 1 <<< log2n
  let mut tree := Array.replicate padded 0
  for i in [0:padded] do
    tree := tree.set! i (lowbit (i + 1))
  let mut used := Array.replicate n 0
  for i in [0:endVal] do
    let mut rank := lehmer.getD i 0 + 1
    let mut bit := padded
    let mut next := 0
    for _ in [0:log2n + 1] do
      let cand := next + bit
      bit := bit / 2
      if cand ≥ 1 && cand ≤ padded then
        let tv := tree.getD (cand - 1) 0
        if tv < rank then
          next := cand
          rank := rank - tv
    if next ≥ n then return none
    out := out.set! (skip + i) (skip + next)
    used := used.set! next 1
    let mut k := next + 1
    while k ≤ padded do
      tree := tree.set! (k - 1) (tree.getD (k - 1) 0 - 1)
      k := k + lowbit k
  let mut kk := skip + endVal
  for i in [0:n] do
    if used.getD i 0 == 0 then
      out := out.set! kk (skip + i)
      kk := kk + 1
  return some (out.toList, state, pos)

/-- `readPermutation` with the LZ77-free clustered reader (`decRead`) and a
    raw ANS state; used by TOC permutations. -/
def readPermutation (hdr : DecHeader) (b : Bytes) (pos0 state0 size skip : Nat) :
    Option (List Nat × Nat × Nat) :=
  readPermutationWith (fun st pos ctx =>
    (decRead hdr b pos st ctx).map fun (v, st', p) => (v, st', p)) pos0 state0 size skip

/-- Special LZ77 distance table (`lz77_special_distances[120][2]`). -/
def lz77SpecialDistances : List (Int × Int) :=
  [(0, 1), (1, 0), (1, 1), (-1, 1), (0, 2), (2, 0), (1, 2), (-1, 2),
   (2, 1), (-2, 1), (2, 2), (-2, 2), (0, 3), (3, 0), (1, 3), (-1, 3),
   (3, 1), (-3, 1), (2, 3), (-2, 3), (3, 2), (-3, 2), (0, 4), (4, 0),
   (1, 4), (-1, 4), (4, 1), (-4, 1), (3, 3), (-3, 3), (2, 4), (-2, 4),
   (4, 2), (-4, 2), (0, 5), (3, 4), (-3, 4), (4, 3), (-4, 3), (5, 0),
   (1, 5), (-1, 5), (5, 1), (-5, 1), (2, 5), (-2, 5), (5, 2), (-5, 2),
   (4, 4), (-4, 4), (3, 5), (-3, 5), (5, 3), (-5, 3), (0, 6), (6, 0),
   (1, 6), (-1, 6), (6, 1), (-6, 1), (2, 6), (-2, 6), (6, 2), (-6, 2),
   (4, 5), (-4, 5), (5, 4), (-5, 4), (3, 6), (-3, 6), (6, 3), (-6, 3),
   (0, 7), (7, 0), (1, 7), (-1, 7), (5, 5), (-5, 5), (7, 1), (-7, 1),
   (4, 6), (-4, 6), (6, 4), (-6, 4), (2, 7), (-2, 7), (7, 2), (-7, 2),
   (3, 7), (-3, 7), (7, 3), (-7, 3), (5, 6), (-5, 6), (6, 5), (-6, 5),
   (8, 0), (4, 7), (-4, 7), (7, 4), (-7, 4), (8, 1), (8, 2), (6, 6),
   (-6, 6), (8, 3), (5, 7), (-5, 7), (7, 5), (-7, 5), (8, 4), (6, 7),
   (-6, 7), (7, 6), (-7, 6), (8, 5), (7, 7), (-7, 7), (8, 6), (8, 7)]

/-- Runtime decoder state with LZ77 copy state and decoded history. -/
structure DecRuntime where
  hdr : DecHeader
  state : Nat := 0
  numToCopy : Nat := 0
  copyPos : Nat := 0
  numDecoded : Nat := 0
  err : Bool := false
  history : Array Nat := #[]
  deriving Repr

/-- `nj_dec_begin`: initialize ANS state if needed and reset copy counters. -/
def decBeginRT (hdr : DecHeader) (b : Bytes) (pos : Nat) :
    Option (DecRuntime × Nat) :=
  if hdr.usePrefix then
    some ({ hdr, state := 0, numToCopy := 0, copyPos := 0, numDecoded := 0,
            err := false, history := #[] }, pos)
  else
    match readBits b pos 32 with
    | none => none
    | some (st, p) =>
        some ({ hdr, state := st, numToCopy := 0, copyPos := 0,
                numDecoded := 0, err := false, history := #[] }, p)

private def listGet2? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

/-- Execute one clustered decoder read with LZ77 copy/distance support
    (`nj_dec_read_clustered`), returning updated runtime, bit position and
    decoded value. -/
def decReadClusteredRT (rt : DecRuntime) (b : Bytes) (pos0 cluster
    distMultiplier : Nat) : Option (DecRuntime × Nat × Nat) := Id.run do
  let hdr := rt.hdr
  if cluster ≥ hdr.numClusters then return none
  let mut rt := rt
  let mut pos := pos0
  if !hdr.lz77Enabled then
    let (token, st1, p1) ← match decReadSymbol hdr b pos rt.state cluster with
      | none => return none
      | some v => v
    rt := { rt with state := st1 }
    let cfg ← match listGet2? hdr.configs cluster with
      | none => return none
      | some c => c
    let (v, p2) ← match readUint b p1 cfg token with
      | none => return none
      | some x => x
    rt := { rt with history := rt.history.push v,
                     numDecoded := rt.numDecoded + 1 }
    return some (rt, p2, v)
  if rt.numToCopy > 0 then
    if rt.copyPos ≥ rt.numDecoded || rt.copyPos ≥ rt.history.size then return none
    let r := rt.history.getD rt.copyPos 0
    rt := { rt with copyPos := rt.copyPos + 1,
                     numToCopy := rt.numToCopy - 1,
                     history := rt.history.push r,
                     numDecoded := rt.numDecoded + 1 }
    return some (rt, pos, r)
  let (token, st1, p1) ← match decReadSymbol hdr b pos rt.state cluster with
    | none => return none
    | some v => v
  pos := p1
  rt := { rt with state := st1 }
  let cfg ← match listGet2? hdr.configs cluster with
    | none => return none
    | some c => c
  if token ≥ hdr.minSymbol then
    if rt.numDecoded == 0 then return none
    let lzCluster := hdr.clusters.getD (hdr.numDist - 1) 0
    if lzCluster ≥ hdr.numClusters then return none
    let lzCfg ← match listGet2? hdr.configs lzCluster with
      | none => return none
      | some c => c
    let (lenExtra, p2) ← match readUint b pos hdr.lzLenConf
        (token - hdr.minSymbol) with
      | none => return none
      | some x => x
    if lenExtra > 4294967295 - hdr.minLength then return none
    let ncopy := lenExtra + hdr.minLength
    let (distToken, st2, p3) ← match decReadSymbol hdr b p2 rt.state lzCluster with
      | none => return none
      | some v => v
    rt := { rt with state := st2 }
    let (distVal, p4) ← match readUint b p3 lzCfg distToken with
      | none => return none
      | some x => x
    let distance0 :=
      if distMultiplier == 0 then distVal
      else if distVal < 120 then
        let (off, d) := lz77SpecialDistances.getD distVal (0, 0)
        let v : Int := off + (distMultiplier : Int) * d - 1
        if v < 0 then 0 else v.toNat
      else distVal - 120
    let distance1 := if distance0 > 1048575 then 1048575 else distance0
    let distance2 := distance1 + 1
    let distance3 := if distance2 > rt.numDecoded then rt.numDecoded else distance2
    let cp := rt.numDecoded - distance3
    if cp ≥ rt.numDecoded || cp ≥ rt.history.size then return none
    let r := rt.history.getD cp 0
    rt := { rt with numToCopy := ncopy - 1, copyPos := cp + 1,
                     history := rt.history.push r,
                     numDecoded := rt.numDecoded + 1 }
    return some (rt, p4, r)
  let (v, p2) ← match readUint b pos cfg token with
    | none => return none
    | some x => x
  rt := { rt with history := rt.history.push v,
                   numDecoded := rt.numDecoded + 1 }
  return some (rt, p2, v)

/-- `nj_dec_read` / `nj_dec_read_mult`: map context index to cluster and read. -/
def decReadRT (rt : DecRuntime) (b : Bytes) (pos ctxIdx
    distMultiplier : Nat) : Option (DecRuntime × Nat × Nat) :=
  if ctxIdx ≥ rt.hdr.numDist then none
  else
    let cluster := rt.hdr.clusters.getD ctxIdx 0
    decReadClusteredRT rt b pos cluster distMultiplier

/-- `nj_read_permutation` through the full runtime decoder (`nj_dec_read`
    with distance multiplier 0), so LZ77-enabled permutation streams and the
    copy history shared by consecutive permutations are modelled. -/
def readPermutationRT (rt : DecRuntime) (b : Bytes) (pos0 size skip : Nat) :
    Option (List Nat × DecRuntime × Nat) :=
  readPermutationWith (fun r pos ctx =>
    (decReadRT r b pos ctx 0).map fun (r', p, v) => (v, r', p)) pos0 rt size skip

/-- `nj_dec_finalize`: error flag and ANS signature check. -/
def decFinalizeRT (rt : DecRuntime) : Bool :=
  !rt.err && (rt.hdr.usePrefix || rt.state == 0x130000)

theorem decFinalizeRT_prefix (rt : DecRuntime) (h : rt.hdr.usePrefix = true)
    (he : rt.err = false) : decFinalizeRT rt = true := by
  simp [decFinalizeRT, h, he]

theorem permContext_le (x : Nat) : permContext x ≤ 7 := by
  unfold permContext
  omega

end Exr.JxlDecode
