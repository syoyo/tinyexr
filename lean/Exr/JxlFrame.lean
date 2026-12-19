/-
  TinyEXR - verified JPEG XL VarDCT frame assembly helpers.

  Starts with the dequantization-matrix materialization (`dq_into_channel`
  composed from the gated per-mode models) and the transpose selection.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlLossy
import Exr.JxlToc
import Exr.JxlGabor

namespace Exr.JxlFrame

open Exr Exr.JxlVarDct Exr.JxlHfCoeff

def invBits (bits : Nat) : Nat :=
  match f32InvPow2 bits with
  | some x => x
  | none => 0

def bitsOfList (xs : List Nat) : Array Float32 :=
  (xs.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray

/-- `dq_into_channel` for one matrix channel: build the weights according to
    the encoding mode, take the reciprocal (except raw mode 7) and validate. -/
def ensureChannel (enc : DqEncoding) (tr c : Nat) : Option (List Nat) :=
  let (w, h) := (trMatrixSize tr).getD (8, 8)
  let dct := enc.dct.getD c { n := 0, v := [] }
  let dct4 := enc.dct4x4.getD c { n := 0, v := [] }
  let fixed := enc.fixed.getD c []
  let params := bitsOfList dct.v
  let params4 := bitsOfList dct4.v
  let fixedF := bitsOfList fixed
  let out : Option (List Nat) :=
    match enc.mode with
    | 0 => mode0MatrixBits params w h
    | 1 => some ((mode1LayoutBits fixed).map fun u =>
        (Float32.toBits (1.0 / Float32.ofBits (UInt32.ofNat u))).toNat)
    | 2 => some ((mode2LayoutBits fixed).map fun u =>
        (Float32.toBits (1.0 / Float32.ofBits (UInt32.ofNat u))).toNat)
    | 3 => mode3MatrixBits fixedF params
    | 4 => mode4MatrixBits fixedF params
    | 5 => mode5MatrixBits fixedF params params4
    | 7 => some (enc.raw.getD c [] |>.map fun r =>
        (Float32.toBits (Float32.ofInt r * Float32.ofBits (UInt32.ofNat enc.denominator))).toNat)
    | _ => none
  match out with
  | none => none
  | some xs =>
      if xs.all (fun u =>
          let v := Float32.ofBits (UInt32.ofNat u)
          v < 1e8 && 0.0 < v) then some xs else none

/-- `nj_dequant_matrices_ensure` matrix for one channel (transposed when the
    transform wants it). -/
def ensureMatrix (encs : List DqEncoding) (tr c : Nat) : Option (List Nat) :=
  let slot := (trMatrixIndex tr).getD 0
  let enc := encs.getD slot { mode := 0, dct := [], dct4x4 := [], fixed := [], denominator := 0 }
  match ensureChannel enc tr c with
  | none => none
  | some xs =>
      let (w, h) := (trMatrixSize tr).getD (8, 8)
      if (trNeedTranspose tr).getD false then some (transposeBits w h xs)
      else some xs

open Exr Exr.JxlBits Exr.JxlToc Exr.JxlLossy Exr.JxlVarDct Exr.JxlHfCoeff
  Exr.JxlMaTree Exr.JxlEpf Exr.JxlGabor Exr.JxlCfl Exr.JxlDct

/-- `div_up`. -/
def divUp (a b : Nat) : Nat := (a + b - 1) / b

structure FrameState where
  coeff : Array (Array Nat)
  lf : Array (Array Float32)
  lfq : Array (Array Int)
  sigma : Array Float32
  xFromY : Array Int
  bFromY : Array Int
  blockInfo : Array HfBlockInfo

def zeroDqEnc : DqEncoding :=
  { mode := 0, dct := [], dct4x4 := [], fixed := [], denominator := 0 }

def bitsArr (xs : List Nat) : Array Float32 :=
  (xs.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray

def toOrderArr (orders : List (Nat × Nat × List (Nat × Nat))) : Array (Array (List (Nat × Nat))) :=
  orders.foldl (fun acc (e : Nat × Nat × List (Nat × Nat)) =>
    acc.set! e.1 ((acc.getD e.1 #[]).set! e.2.1 e.2.2)) (Array.replicate 13 #[[], [], []])

def secPos (toc : List TocEntry) (brSize i cur : Nat) : Option Nat :=
  match enterSection toc brSize i with
  | .okUnchanged => some cur
  | .okRange off _ => some (off * 8)
  | .corrupt => none

/-- The full `decode_frame` assembly for the single-section case. -/
def decodeFrame (b : Bytes) (width height channels stride : Nat) :
    Option (Array Float32) := do
  let (info, p1) ←
    match readLossyImageHeader b 0 with
    | .ok v => some v
    | _ => none
  let p1 ← zeroPadToByte b p1
  let (fh, p2) ←
    match readLossyFrameHeader b p1 with
    | .ok v => some v
    | _ => none
  let groupsPerRow := divUp width 256
  let numGroups := groupsPerRow * divUp height 256
  let lfPerRow := divUp (divUp width 8) 256
  let numLfGroups := lfPerRow * divUp (divUp height 8) 256
  let tocCount := if numGroups == 1 && fh.numPasses == 1 then 1
    else 2 + numLfGroups + numGroups * fh.numPasses
  let (toc, p3) ← readToc b tocCount p2
  let bw := divUp width 8
  let bh := divUp height 8
  let ps0 := bw * 8
  let ps := if ps0 % 1024 < 32 || ps0 % 1024 > 1024 - 32 then ps0 + 64 else ps0
  let cflW := divUp (bw * 8) 64
  let cflH := divUp (bh * 8) 64
  let pos ← secPos toc b.size 0 p3
  let (allDefault, q1) ← readBits b pos 1
  let (mLf, q2) ←
    if allDefault == 0 then
      let (m0, r1, f1) := readF16C b q1 false
      let (m1v, r2, f2) := readF16C b r1 f1
      let (m2v, r3, f3) := readF16C b r2 f2
      if f3 then none else some ([m0, m1v, m2v], r3)
    else some ([0x3d000000, 0x3e800000, 0x3f000000], q1)
  let (quant, q3, _quantErr) := quantizerReadC b q2 false
  let (bctx, q4) ← hfBlockCtxRead b q3
  let (corr, q5, corrErr) := lfChanCorrReadC b q4 false
  if corrErr || quant.globalScale == 0 || quant.quantLf == 0 then none
  let (hasGlobal, q6) ← readBits b q5 1
  let (global, q7) ←
    if hasGlobal == 1 then
      match maConfigReadFrom b q6 (min (1024 + width * height * 3 / 16) (1 <<< 22)) with
      | some (g, q) => some (some g, q)
      | none => none
    else some (none, q6)
  let epfParams : EpfParams :=
    { enabled := fh.epf.enabled, quantMulBits := fh.epf.quantMulBits,
      sharpLutBits := fh.epf.sharpLutBits }
  let mut st : FrameState :=
    { coeff := Array.replicate 3 (Array.replicate (ps * bh * 8) 0),
      lf := Array.replicate 3 (Array.replicate (bw * bh) 0),
      lfq := Array.replicate 3 (Array.replicate (bw * bh) 0),
      sigma := Array.replicate (bw * bh) 0,
      xFromY := Array.replicate (cflW * cflH) 0,
      bFromY := Array.replicate (cflW * cflH) 0,
      blockInfo := Array.replicate (bw * bh) { dctSelect := 255, hfMul := 0, hfNonzeroMask := 0 } }
  let mut posM := q7
  for i in [0:numLfGroups] do
    let bx0 := (i % lfPerRow) * 256
    let byy0 := (i / lfPerRow) * 256
    let bwG := min 256 (bw - bx0)
    let bhG := min 256 (bh - byy0)
    let posI ← secPos toc b.size (1 + i) posM
    let (lf, lfq, q8) ← readLf global i bwG bhG bx0 byy0 bw quant.globalScale
      quant.quantLf (bitsArr mLf) st.lf st.lfq b posI
    let (metaI, q9) ← hfMetaRead global numLfGroups i (bwG * 8) (bhG * 8) [0, 0, 0]
      b q8 (epf := some epfParams) (globalScale := quant.globalScale)
    let mBi : Array HfBlockInfo :=
      (metaI.blockInfo.map fun (ds, hm) =>
        ({ dctSelect := ds, hfMul := hm, hfNonzeroMask := 0 } : HfBlockInfo)).toArray
    let (vBi, vSig, vX, vB) := mergeHfMeta bw bh cflW cflH st.blockInfo st.sigma
      st.xFromY st.bFromY metaI.bw metaI.bh metaI.cflW metaI.cflH mBi (bitsArr metaI.sigma)
      metaI.xFromY.toArray metaI.bFromY.toArray bx0 byy0
    st := { st with lf := lf, lfq := lfq, blockInfo := vBi, sigma := vSig, xFromY := vX, bFromY := vB }
    posM := q9
  let pos ← secPos toc b.size (1 + numLfGroups) posM
  let (encs, q10) ← dequantMatricesRead global numLfGroups b pos
  let (presetsMinus1, q11) ← readBits b q10
    (Exr.JxlEntropy.bitlen (if numGroups > 1 then numGroups - 1 else 0))
  let numPresets := presetsMinus1 + 1
  let mut passes : List HfPass := []
  let mut posH := q11
  for _ in [0:fh.numPasses] do
    let (hp, q12) ← hfPassRead b posH numPresets bctx.numBlockClusters
    passes := passes ++ [hp]
    posH := q12
  for p in [0:fh.numPasses] do
    for g in [0:numGroups] do
      let bx0 := (g % groupsPerRow) * 32
      let byy0 := (g / groupsPerRow) * 32
      let posG ← secPos toc b.size (2 + numLfGroups + p * numGroups + g) posH
      let hp := passes.getD p { orders := [], dist := none }
      let hpL : HfPassL :=
        { order := toOrderArr hp.orders, dist := hp.dist.getD { clusters := [], configs := [], usePrefix := true, lz77Enabled := false, numDist := 0, numClusters := 0, minSymbol := 0, minLength := 0, lzLenConf := { splitExponent := 0, split := 0, msbInToken := 0, lsbInToken := 0 }, logAlphabetSize := 0, pfx := [], ans := [] } }
      let prm : HfCoeffParams :=
        { biW := min 32 (bw - bx0), biH := min 32 (bh - byy0),
          biOrigin := byy0 * bw + bx0, biStride := bw,
          outOrigin := (byy0 * 8) * ps + bx0 * 8, outStride := ps,
          coeffShift := fh.shift.getD p 0, discardMask := 0,
          numHfPresets := numPresets }
      let bcL : HfBlockCtxL :=
        { nlf := bctx.nlf, lfThresholds := bctx.lfThresholds, nqf := bctx.nqf,
          qfThresholds := bctx.qfThresholds, map := bctx.map,
          numBlockClusters := bctx.numBlockClusters }
      let coeffInt := st.coeff.map fun ch => ch.map fun u => ((u : Nat) : Int)
      let (coeffI, blockInfo, _, _, q13) ←
        writeHfCoeff prm bcL hpL st.blockInfo (some st.lfq) coeffInt b posG
      let coeff := coeffI.map fun ch => ch.map fun u => (u % 4294967296).toNat
      st := { st with coeff := coeff, blockInfo := blockInfo }
      posH := q13
  -- reconstruction
  let lf := cflLf st.lf bw bh bw (Float32.ofBits (UInt32.ofNat corr.baseCorrXBits))
    (Float32.ofBits (UInt32.ofNat corr.baseCorrBBits)) (corr.xFactorLf : Int)
    (corr.bFactorLf : Int) corr.colourFactor
  let lf ←
    if fh.skipSmoothing then some lf
    else adaptiveLfSmoothing lf bw bh bw (bitsArr mLf) quant.globalScale quant.quantLf
  let mut dmMat : Array (Array (Array Float32)) := Array.replicate 17 (Array.replicate 3 (#[] : Array Float32))
  let mut dmMatTr : Array (Array (Array Float32)) := Array.replicate 17 (Array.replicate 3 (#[] : Array Float32))
  let mut dmOk := true
  for i in [0:bw * bh] do
    let t := (st.blockInfo.getD i { dctSelect := 255, hfMul := 0, hfNonzeroMask := 0 }).dctSelect
    if t < 27 then
      let slot := (trMatrixIndex t).getD 0
      for c in [0:3] do
        let (w8, h8) := (trMatrixSize t).getD (8, 8)
        match ensureChannel (encs.getD slot zeroDqEnc) t c with
        | some bits =>
            dmMat := dmMat.set! slot ((dmMat.getD slot #[]).set! c (bitsArr bits))
            dmMatTr := dmMatTr.set! slot ((dmMatTr.getD slot #[]).set! c (bitsArr (transposeBits w8 h8 bits)))
        | none => dmOk := false
  if !dmOk then none
  else
    let qmScale : Array Float32 :=
      #[Float32.pow 0.8 (Float32.ofNat fh.xQmScale - 2.0), 1.0,
        Float32.pow 0.8 (Float32.ofNat fh.bQmScale - 2.0)]
    let coeffBits := finishBlocks
      { bw := bw, bh := bh, ps := ps, cflW := cflW, cflH := cflH,
        blockInfo := st.blockInfo, coeff := st.coeff, lf := lf,
        xFromY := st.xFromY, bFromY := st.bFromY,
        baseCorrX := Float32.ofBits (UInt32.ofNat corr.baseCorrXBits),
        baseCorrB := Float32.ofBits (UInt32.ofNat corr.baseCorrBBits),
        colourFactor := corr.colourFactor,
        dmMatrix := dmMat, dmMatrixTr := dmMatTr,
        quantGlobalScale := quant.globalScale, quantLf := quant.quantLf,
        qmScale := qmScale,
        quantBias := bitsArr info.quantBiasBits,
        quantBiasNum := Float32.ofBits (UInt32.ofNat info.quantBiasNumBits) }
    let coeff := coeffBits.map fun ch => ch.map fun u => Float32.ofBits (UInt32.ofNat u)
    let gabWeights : Array (Array Float32) :=
      #[ #[Float32.ofBits (UInt32.ofNat (fh.gab.weights.getD 0 0)), Float32.ofBits (UInt32.ofNat (fh.gab.weights.getD 1 0))],
         #[Float32.ofBits (UInt32.ofNat (fh.gab.weights.getD 2 0)), Float32.ofBits (UInt32.ofNat (fh.gab.weights.getD 3 0))],
         #[Float32.ofBits (UInt32.ofNat (fh.gab.weights.getD 4 0)), Float32.ofBits (UInt32.ofNat (fh.gab.weights.getD 5 0))] ]
    let coeff := if fh.gab.enabled then applyGabor coeff 3 width height ps gabWeights else coeff
    let epfF : EpfFilter :=
      { pass0SigmaScale := Float32.ofBits (UInt32.ofNat fh.epf.pass0Bits),
        pass2SigmaScale := Float32.ofBits (UInt32.ofNat fh.epf.pass2Bits),
        borderSadMul := Float32.ofBits (UInt32.ofNat fh.epf.borderBits),
        channelScale := bitsArr fh.epf.channelScaleBits }
    let coeffP : FPlane := { p := coeff, bias := 0 }
    let coeffP ← if fh.epf.enabled then
        applyEpf coeffP 0 width height ps st.sigma bw epfF true fh.epf.iters
      else some coeffP
    let coeff := coeffP.p
    writeOutput coeff width height ps stride channels
      (Float32.ofBits (UInt32.ofNat info.intensityTargetBits)) (bitsArr info.opsinInvBits)
      (bitsArr info.opsinBiasBits)
end Exr.JxlFrame
