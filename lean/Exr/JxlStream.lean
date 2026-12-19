/-
  TinyEXR - verified JPEG XL entropy decoder initialization header.

  Models the header/config layer of `nj_dec_init` / `dec_parse_inner` in
  `deps/nanojpxl/src/nanojpxl_entropy.c`: LZ77 configuration (enabled flag,
  minimum symbol/length, length integer config), context-cluster map
  (single-context case and direct-cluster-map branch with hole rejection),
  prefix/ANS alphabet-size selection, per-cluster integer configs, prefix
  alphabet counts and simple prefix-code headers, and ANS distribution
  headers.  Compressed/MTF context maps, complex prefix-code headers, LZ77
  copy/distance decoding and channel payloads remain separate boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlEntropy
import Exr.JxlAns

namespace Exr.JxlStream

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns

/-- Default unused integer config. -/
def zeroIntConfig : IntConfig :=
  { splitExponent := 0, split := 0, msbInToken := 0, lsbInToken := 0 }

/-- Parsed entropy-decoder initialization header. -/
structure DecHeader where
  lz77Enabled : Bool
  minSymbol : Nat
  minLength : Nat
  lzLenConf : IntConfig
  numDist : Nat
  numClusters : Nat
  clusters : List Nat
  usePrefix : Bool
  logAlphabetSize : Nat
  configs : List IntConfig
  pfx : List PfxHist
  ans : List AnsHist
  nextPos : Nat := 0
  deriving Repr, DecidableEq

private def read1 (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  readBits b pos 1

private def readClustersDirect (b : Bytes) (pos numDist : Nat) :
    Option (List Nat × Nat × Nat) := do
  if numDist == 1 then
    pure ([0], 1, pos)
  else
    let (flag, p1) ← read1 b pos
    if flag != 1 then none else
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

/-- Parse the entropy decoder initialization header starting at `posStart`
    (`nj_dec_init` config). -/
def decInitParseFrom (b : Bytes) (posStart numDistIn : Nat) :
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
  let (clusters, numClusters, p5) ← match readClustersDirect b pos numDist with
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
      let (h, p13) ← match pfxParse b pos count with
        | none => return none
        | some v => v
      pos := p13
      pfx := pfx ++ [h]
  else
    for _ in [0:numClusters] do
      let (h, p14) ← match ansParse b pos logAlpha with
        | none => return none
        | some v => v
      pos := p14
      ans := ans ++ [h]
  let hdr : DecHeader :=
    { lz77Enabled, minSymbol, minLength, lzLenConf, numDist,
      numClusters, clusters, usePrefix, logAlphabetSize := logAlpha,
      configs, pfx, ans, nextPos := pos }
  return some (hdr, pos)

/-- Parse the entropy decoder initialization header at bit 0. -/
def decInitParse (b : Bytes) (numDistIn : Nat) : Option DecHeader :=
  (decInitParseFrom b 0 numDistIn).map (fun (h, _) => h)

private def putU32 (acc : List Nat) (v : Nat) : List Nat :=
  acc ++ [v % 256, (v / 256) % 256, (v / 65536) % 256,
          (v / 16777216) % 256]

private def putU16 (acc : List Nat) (v : Nat) : List Nat :=
  acc ++ [v % 256, (v / 256) % 256]

private def putU8 (acc : List Nat) (v : Nat) : List Nat :=
  acc ++ [v % 256]

private def putConfig (acc : List Nat) (cfg : IntConfig) : List Nat :=
  putU32 (putU32 (putU32 (putU32 acc cfg.splitExponent) cfg.split)
    cfg.msbInToken) cfg.lsbInToken

private def serializePfx (acc : List Nat) (h : PfxHist) : List Nat :=
  let acc := putU32 (putU32 (putU32 (putU32 acc h.rootBits) h.rootMask)
    h.subLen) (match h.singleSymbol with | none => 4294967295 | some s => s)
  let acc := putU32 acc h.root.length
  let acc := h.root.foldl putU32 acc
  h.sub.foldl putU32 acc

private def serializeBucket (acc : List Nat) (bk : AnsBucket) : List Nat :=
  let acc := putU8 (putU8 acc bk.aliasSymbol) bk.aliasCutoff
  let acc := putU16 (putU16 (putU16 acc bk.dist) bk.aliasOffset)
    bk.aliasDistXor
  acc

private def serializeAns (acc : List Nat) (h : AnsHist) : List Nat :=
  let acc := putU32 (putU32 (putU32 acc h.logBucketSize) h.bucketMask)
    h.nbuckets
  h.buckets.foldl serializeBucket acc

/-- Canonical byte serialization used by the differential checker. -/
def serializeDec (h : DecHeader) : List Nat :=
  let acc := if h.lz77Enabled then
      let acc := putU8 [] 1
      let acc := putU32 acc h.minSymbol
      let acc := putU32 acc h.minLength
      putConfig acc h.lzLenConf
    else putU8 [] 0
  let acc := putU32 (putU32 acc h.numDist) h.numClusters
  let acc := putU8 acc (if h.usePrefix then 1 else 0)
  let acc := h.clusters.foldl putU8 acc
  let acc := h.configs.foldl putConfig acc
  if h.usePrefix then
    h.pfx.foldl serializePfx acc
  else
    h.ans.foldl serializeAns acc

theorem putU32_length (acc : List Nat) (v : Nat) :
    (putU32 acc v).length = acc.length + 4 := by
  simp [putU32]

end Exr.JxlStream
