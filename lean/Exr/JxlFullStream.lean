/-
  TinyEXR - verified JPEG XL entropy decoder initialization with compressed /
  MTF context maps.

  Extends `Exr/JxlStream.lean` by modelling the compressed cluster-map branch
  of `nj_read_clusters` (and the `num_dist <= 2` / `num_dist > 2` sub-decoder
  header dispatch) using the runtime symbol/LZ77 decoder in
  `Exr/JxlDecode.lean`, including MTF decoding and cluster-hole rejection.
  Nested compressed context maps inside the sub-decoder remain opaque.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDecode

namespace Exr.JxlFullStream

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode

private def read1 (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  readBits b pos 1

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

private def mtfDecodeAux (mtf : List Nat) (vals : List Nat)
    (acc : List Nat) : List Nat :=
  match vals with
  | [] => acc.reverse
  | idx :: rest =>
      let v := mtf.getD idx 0
      let mtf1 := v :: (mtf.take idx ++ mtf.drop (idx + 1))
      mtfDecodeAux mtf1 rest (v :: acc)

private def mtfDecode (vals : List Nat) : List Nat :=
  mtfDecodeAux (List.range 256) vals []

/-- Parse the tail of `dec_parse_inner` for a single-context sub-decoder
    (`num_dist = 1`, trivial cluster map, no LZ77 header fields). -/
private def innerNoLz (b : Bytes) (pos0 : Nat) : Option (DecHeader × Nat) :=
  Id.run do
  let mut pos := pos0
  let (prefFlag, p1) ← match read1 b pos with
    | none => return none
    | some v => v
  pos := p1
  let usePrefix := prefFlag == 1
  let mut logAlpha := 15
  if !usePrefix then
    let (lg, p2) ← match readBits b pos 2 with
      | none => return none
      | some v => v
    pos := p2
    logAlpha := lg + 5
  let (cfg, p3) ← match intConfigParse b pos logAlpha with
    | none => return none
    | some v => v
  pos := p3
  let mut pfx : List PfxHist := []
  let mut ans : List AnsHist := []
  if usePrefix then
    let (flag, p4) ← match read1 b pos with
      | none => return none
      | some v => v
    pos := p4
    let count ←
      if flag == 0 then pure 1
      else
        let (n, p5) ← match readBits b pos 4 with
          | none => return none
          | some v => v
        pos := p5
        let (v, p6) ← match readBits b pos n with
          | none => return none
          | some v => v
        pos := p6
        pure (1 + (1 <<< n) + v)
    if count > 32768 then return none
    let (h, p7) ← match pfxParse b pos count with
      | none => return none
      | some v => v
    pos := p7
    pfx := [h]
  else
    let (h, p8) ← match ansParse b pos logAlpha with
      | none => return none
      | some v => v
    pos := p8
    ans := [h]
  let hdr : DecHeader :=
    { lz77Enabled := false, minSymbol := 0, minLength := 0,
      lzLenConf := zeroIntConfig, numDist := 1, numClusters := 1,
      clusters := [0], usePrefix, logAlphabetSize := logAlpha,
      configs := [cfg], pfx, ans, nextPos := pos }
  return some (hdr, pos)

/-- Parse the tail of a decoder initialization header after the cluster map. -/
private def parseDecTail (b : Bytes) (pos0 : Nat) (lz77Enabled : Bool)
    (minSymbol minLength : Nat) (lzLenConf : IntConfig)
    (clusters : List Nat) (numClusters numDist : Nat) :
    Option (DecHeader × Nat) := Id.run do
  let mut pos := pos0
  let (prefFlag, p1) ← match read1 b pos with
    | none => return none
    | some v => v
  pos := p1
  let usePrefix := prefFlag == 1
  let mut logAlpha := 15
  if !usePrefix then
    let (lg, p2) ← match readBits b pos 2 with
      | none => return none
      | some v => v
    pos := p2
    logAlpha := lg + 5
  let mut configs : List IntConfig := []
  for _ in [0:numClusters] do
    let (cfg, p3) ← match intConfigParse b pos logAlpha with
      | none => return none
      | some v => v
    pos := p3
    configs := configs ++ [cfg]
  let mut pfx : List PfxHist := []
  let mut ans : List AnsHist := []
  if usePrefix then
    let mut counts : List Nat := []
    for _ in [0:numClusters] do
      let (flag, p4) ← match read1 b pos with
        | none => return none
        | some v => v
      pos := p4
      let count ←
        if flag == 0 then pure 1
        else
          let (n, p5) ← match readBits b pos 4 with
            | none => return none
            | some v => v
          pos := p5
          let (v, p6) ← match readBits b pos n with
            | none => return none
            | some v => v
          pos := p6
          pure (1 + (1 <<< n) + v)
      if count > 32768 then return none
      counts := counts ++ [count]
    for count in counts do
      let (h, p7) ← match pfxParse b pos count with
        | none => return none
        | some v => v
      pos := p7
      pfx := pfx ++ [h]
  else
    for _ in [0:numClusters] do
      let (h, p8) ← match ansParse b pos logAlpha with
        | none => return none
        | some v => v
      pos := p8
      ans := ans ++ [h]
  let hdr : DecHeader :=
    { lz77Enabled, minSymbol, minLength, lzLenConf, numDist, numClusters,
      clusters, usePrefix, logAlphabetSize := logAlpha, configs, pfx, ans,
      nextPos := pos }
  return some (hdr, pos)

/-- Read a two-context cluster map for a nested LZ-enabled sub-decoder
    (`nj_read_clusters(..., 2)`): direct map or compressed/MTF map driven by
    an inner no-LZ sub-sub-decoder. -/
private def readClustersTwo (b : Bytes) (pos : Nat) :
    Option (List Nat × Nat × Nat) := do
  let (flag, p1) ← read1 b pos
  if flag == 1 then
    let (nbits, p2) ← readBits b p1 2
    let (v0, p3) ← match readBits b p2 nbits with
      | none => none | some v => some v
    let (v1, p4) ← match readBits b p3 nbits with
      | none => none | some v => some v
    let clusters := [v0, v1]
    let maxV := if v0 > v1 then v0 else v1
    let nc := maxV + 1
    if (List.range nc).all (fun c => clusters.contains c) then
      some (clusters, nc, p4)
    else none
  else
    let (useMtfBit, p2) ← read1 b p1
    let (lzBit, p3) ← read1 b p2
    if lzBit != 0 then none else
    let (subHdr, subPos) ← match innerNoLz b p3 with
      | some v => some v | none => none
    let (rt0, pb) ← match decBeginRT subHdr b subPos with
      | some v => some v | none => none
    let (rt1, p4, v0) ← match decReadRT rt0 b pb 0 0 with
      | some v => some v | none => none
    if v0 > 255 then none else
    let (rt2, p5, v1) ← match decReadRT rt1 b p4 0 0 with
      | some v => some v | none => none
    if v1 > 255 then none else
    if !decFinalizeRT rt2 then none else
    let vals := if useMtfBit != 0 then mtfDecode [v0, v1] else [v0, v1]
    let maxV := vals.foldl (fun m v => if v > m then v else m) 0
    let nc := maxV + 1
    if (List.range nc).all (fun c => vals.contains c) then
      some (vals, nc, p5)
    else none

/-- Parse a nested sub-decoder header `nj_dec_init(..., 1)`: LZ disabled path
    uses `innerNoLz`; LZ enabled path yields effective `num_dist = 2` and may
    use a direct or compressed/MTF cluster map. -/
private def parseDecInitSubOne (b : Bytes) (pos0 : Nat) :
    Option (DecHeader × Nat) := Id.run do
  let (lzFlag, p1) ← match read1 b pos0 with
    | none => return none
    | some v => v
  if lzFlag == 0 then return innerNoLz b p1
  let (ms, p2) ← match readU32 b p1 224 0 512 0 4096 0 8 15 with
    | none => return none
    | some v => v
  let (ml, p3) ← match readU32 b p2 3 0 4 0 5 2 9 8 with
    | none => return none
    | some v => v
  let (cfg, p4) ← match intConfigParse b p3 8 with
    | none => return none
    | some v => v
  let (clusters, nc, p5) ← match readClustersTwo b p4 with
    | none => return none
    | some v => v
  let (hdr, p6) ← match parseDecTail b p5 true ms ml cfg clusters nc 2 with
    | none => return none
    | some v => v
  return some (hdr, p6)

/-- Read a context-cluster map (`nj_read_clusters`), including the direct and
    compressed/MTF branches. -/
def readClustersFull (b : Bytes) (pos numDist : Nat) :
    Option (List Nat × Nat × Nat) := do
  if numDist == 1 then
    pure ([0], 1, pos)
  else
    let (flag, p1) ← read1 b pos
    if flag == 1 then
      let (nbits, p2) ← readBits b p1 2
      let rec go : Nat → Nat → List Nat → Option (List Nat × Nat)
        | 0, p, acc => some (acc.reverse, p)
        | k + 1, p, acc =>
            match readBits b p nbits with
            | none => none
            | some (v, p1) => go k p1 (v :: acc)
      let (clusters, p3) ← go numDist p2 []
      let maxV := clusters.foldl (fun m v => if v > m then v else m) 0
      let numClusters := maxV + 1
      if (List.range numClusters).all (fun c => clusters.contains c) then
        pure (clusters, numClusters, p3)
      else none
    else
      let (useMtfBit, p2) ← read1 b p1
      let subOpt ←
        if numDist ≤ 2 then
          let (lzBit, p3) ← read1 b p2
          if lzBit != 0 then none else innerNoLz b p3
        else
          parseDecInitSubOne b p2
      let (subHdr, subPos) ← subOpt
      let (rt0, pb) ← match decBeginRT subHdr b subPos with
        | none => none
        | some v => some v
      let rec readLoop : Nat → DecRuntime → Nat → List Nat →
          Option (List Nat × Nat × DecRuntime)
        | 0, rt, p, acc => some (acc.reverse, p, rt)
        | k + 1, rt, p, acc =>
            match decReadRT rt b p 0 0 with
            | none => none
            | some (rt1, p1, v) =>
                if v > 255 then none
                else readLoop k rt1 p1 (v :: acc)
      let (vals, pAfter, rtF) ← readLoop numDist rt0 pb []
      if !decFinalizeRT rtF then none else
      let clusters := if useMtfBit != 0 then mtfDecode vals else vals
      let maxV := clusters.foldl (fun m v => if v > m then v else m) 0
      let numClusters := maxV + 1
      if (List.range numClusters).all (fun c => clusters.contains c) then
        pure (clusters, numClusters, pAfter)
      else none

/-- Parse the full entropy decoder initialization header (`nj_dec_init`)
    starting at `posStart`, supporting compressed/MTF context maps. -/
def decInitParseFullFrom (b : Bytes) (posStart numDistIn : Nat) :
    Option (DecHeader × Nat) := Id.run do
  let (lzFlag, p1) ← match read1 b posStart with
    | none => return none
    | some v => v
  let mut pos := p1
  let lz77Enabled := lzFlag == 1
  let mut minSymbol := 0
  let mut minLength := 0
  let mut lzLenConf := zeroIntConfig
  if lz77Enabled then
    let (ms, p2) ← match readU32 b pos 224 0 512 0 4096 0 8 15 with
      | none => return none
      | some v => v
    pos := p2
    let (ml, p3) ← match readU32 b pos 3 0 4 0 5 2 9 8 with
      | none => return none
      | some v => v
    pos := p3
    let (cfg, p4) ← match intConfigParse b pos 8 with
      | none => return none
      | some v => v
    pos := p4
    minSymbol := ms
    minLength := ml
    lzLenConf := cfg
  let numDist := numDistIn + (if lz77Enabled then 1 else 0)
  let (clusters, numClusters, p5) ← match readClustersFull b pos numDist with
    | none => return none
    | some v => v
  pos := p5
  let (prefFlag, p6) ← match read1 b pos with
    | none => return none
    | some v => v
  pos := p6
  let usePrefix := prefFlag == 1
  let mut logAlpha := 15
  if !usePrefix then
    let (lg, p7) ← match readBits b pos 2 with
      | none => return none
      | some v => v
    pos := p7
    logAlpha := lg + 5
  let mut configs : List IntConfig := []
  for _ in [0:numClusters] do
    let (cfg, p8) ← match intConfigParse b pos logAlpha with
      | none => return none
      | some v => v
    pos := p8
    configs := configs ++ [cfg]
  let mut pfx : List PfxHist := []
  let mut ans : List AnsHist := []
  if usePrefix then
    let mut counts : List Nat := []
    for _ in [0:numClusters] do
      let (flag, p9) ← match read1 b pos with
        | none => return none
        | some v => v
      pos := p9
      let count ←
        if flag == 0 then pure 1
        else
          let (n, p10) ← match readBits b pos 4 with
            | none => return none
            | some v => v
          pos := p10
          let (v, p11) ← match readBits b pos n with
            | none => return none
            | some v => v
          pos := p11
          pure (1 + (1 <<< n) + v)
      if count > 32768 then return none
      counts := counts ++ [count]
    for count in counts do
      let (h, p12) ← match pfxParse b pos count with
        | none => return none
        | some v => v
      pos := p12
      pfx := pfx ++ [h]
  else
    for _ in [0:numClusters] do
      let (h, p13) ← match ansParse b pos logAlpha with
        | none => return none
        | some v => v
      pos := p13
      ans := ans ++ [h]
  let hdr : DecHeader :=
    { lz77Enabled, minSymbol, minLength, lzLenConf, numDist, numClusters,
      clusters, usePrefix, logAlphabetSize := logAlpha, configs, pfx, ans,
      nextPos := pos }
  return some (hdr, pos)

/-- Parse the full entropy decoder initialization header at bit 0. -/
def decInitParseFull (b : Bytes) (numDistIn : Nat) : Option DecHeader :=
  (decInitParseFullFrom b 0 numDistIn).map (fun (h, _) => h)

theorem mtfDecode_nil : mtfDecode [] = [] := by
  simp [mtfDecode, mtfDecodeAux]

theorem mtfDecode_single_zero : mtfDecode [0] = [0] := by
  simp [mtfDecode, mtfDecodeAux]

end Exr.JxlFullStream
