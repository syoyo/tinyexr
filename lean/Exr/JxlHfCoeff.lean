import Exr.JxlVarDct

namespace Exr.JxlHfCoeff

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlVarDct
  Exr.JxlDecodeChannels

structure HfCoeffParams where
  biW : Nat
  biH : Nat
  biOrigin : Nat
  biStride : Nat
  outOrigin : Nat
  outStride : Nat
  coeffShift : Nat
  discardMask : Nat
  numHfPresets : Nat
  deriving Repr

structure HfBlockCtxL where
  nlf : List Nat
  lfThresholds : List (List Int)
  nqf : Nat
  qfThresholds : List Nat
  map : List Nat
  numBlockClusters : Nat
  deriving Repr

structure HfPassL where
  order : Array (Array (List (Nat × Nat)))
  dist : DecHeader
  deriving Repr

/-- One `nj_block_info` entry: `dct_select`, `hf_mul`, `hf_nonzero_mask`. -/
structure HfBlockInfo where
  dctSelect : Nat
  hfMul : Int
  hfNonzeroMask : Nat
  deriving Repr, DecidableEq

private def chan0 : Array Int := #[]

def writeHfCoeff (p : HfCoeffParams) (bc : HfBlockCtxL) (pass : HfPassL)
    (blockInfo : Array HfBlockInfo) (lfQuant : Option (Array (Array Int)))
    (out0 : Array (Array Int)) (b : Bytes) (pos0 : Nat) :
    Option (Array (Array Int) × Array HfBlockInfo × HfPassL × DecRuntime × Nat) := Id.run do
  let hfpBits := hfPresetBits p.numHfPresets
  let (hfp, p1, _) := readBitsC b pos0 false hfpBits
  if hfp >= p.numHfPresets then none else
  let ctxSize := 495 * bc.numBlockClusters
  let clusterBase := ctxSize * hfp
  if clusterBase + ctxSize > pass.dist.numDist then none else
  let (rt0, pos1) ← match decBeginRT pass.dist b p1 with
    | some v => pure v
    | none => return none
  let lfIdxMul := (bc.nlf.getD 0 0 + 1) * (bc.nlf.getD 1 0 + 1) * (bc.nlf.getD 2 0 + 1)
  let hfIdxMul := bc.nqf + 1
  let mut rt := rt0
  let mut pos := pos1
  let mut out := out0
  let mut bis := blockInfo
  let mut order := pass.order
  let mut nz : Array Nat := Array.replicate (3 * p.biW) 0
  let mut order0Ready : Array Bool := #[false, false, false]
  let mut order0Offsets : Array (Array Nat) := #[Array.replicate 64 0, Array.replicate 64 0, Array.replicate 64 0]
  for y in [0:p.biH] do
    for x in [0:p.biW] do
      let biIdx := p.biOrigin + y * p.biStride + x
      let bi := bis.getD biIdx { dctSelect := 255, hfMul := 0, hfNonzeroMask := 0 }
      if bi.dctSelect >= trSize.length then continue
      let qf := bi.hfMul
      let (bw8, bh8) ← match trSelectSize bi.dctSelect with
        | some v => pure v
        | none => return none
      let numBlocks := bw8 * bh8
      let numBlocksLog := bitlen numBlocks - 1
      let orderId := (trOrderId bi.dctSelect).getD 0
      let needTranspose := (trNeedTranspose bi.dctSelect).getD false
      let mut lfIdx := 0
      if let some lq := lfQuant then
        for k in [0:3] do
          let cc := [0, 2, 1].getD k 0
          let sx := x
          let sy := y
          lfIdx := lfIdx * (bc.nlf.getD cc 0 + 1)
          if sx >= p.biW || sy >= p.biH then continue
          let q := (lq.getD cc chan0).getD (p.biOrigin + sy * p.biStride + sx) 0
          for i in [0:(bc.nlf.getD cc 0)] do
            if q > ((bc.lfThresholds.getD cc []).getD i 0) then lfIdx := lfIdx + 1
      let mut hfIdx := 0
      for i in [0:bc.nqf] do
        if qf > ((bc.qfThresholds.getD i 0) : Int) then hfIdx := hfIdx + 1
      for ci in [0:3] do
        let chIdx := ci * 13 + orderId
        let cc := if ci == 0 then 1 else if ci == 1 then 0 else 2
        let sx := x
        let sy := y
        let idx := (chIdx * hfIdxMul + hfIdx) * lfIdxMul + lfIdx
        if idx >= bc.map.length then return none
        let blockCtx := bc.map.getD idx 0
        let predicted :=
          if sy == 0 then (if sx == 0 then 32 else nz.getD (cc * p.biW + (sx - 1)) 0)
          else if sx == 0 then nz.getD (cc * p.biW + sx) 0
          else (nz.getD (cc * p.biW + sx) 0 + nz.getD (cc * p.biW + (sx - 1)) 0 + 1) / 2
        let nzCtx := blockCtx +
          (if predicted >= 8 then 4 + predicted / 2 else predicted) * bc.numBlockClusters
        let clusterNz := pass.dist.clusters.getD (clusterBase + nzCtx) 0
        let (rt1, pos2, nonZeros) ← match decReadClusteredRT rt b pos clusterNz 0 with
          | some v => pure v
          | none => return none
        rt := rt1
        pos := pos2
        if nonZeros > (63 <<< numBlocksLog) then return none
        let nonZerosVal := (nonZeros + numBlocks - 1) >>> numBlocksLog
        for dx8 in [0:bw8] do
          if sx + dx8 < p.biW then
            nz := nz.set! (cc * p.biW + sx + dx8) nonZerosVal
        if nonZeros == 0 then continue
        let cur := bis.getD biIdx bi
        bis := bis.set! biIdx { cur with hfNonzeroMask := cur.hfNonzeroMask ||| (1 <<< cc) }
        let mut isPrevNonzero := if nonZeros <= numBlocks * 4 then 1 else 0
        let coeffAt := p.outOrigin + (sy * 8) * p.outStride + sx * 8
        let mut haveOrd := false
        let mut useOffsets := false
        if (p.discardMask &&& (1 <<< cc)) == 0 then
          if (order.getD orderId #[]).getD cc [] |>.isEmpty then
            match naturalOrder orderId with
            | some nat =>
                order := order.set! orderId ((order.getD orderId #[]).set! cc nat)
            | none => return none
          haveOrd := true
          if numBlocks == 1 && orderId == 0 then
            if order0Ready.getD cc false == false then
              let ord := (order.getD orderId #[]).getD cc []
              let mut offs := Array.replicate 64 0
              for oi in [0:64] do
                let odx := (ord.getD oi (0, 0)).1
                let ody := (ord.getD oi (0, 0)).2
                let (odx, ody) := if needTranspose then (ody, odx) else (odx, ody)
                offs := offs.set! oi (ody * p.outStride + odx)
              order0Offsets := order0Offsets.set! cc offs
              order0Ready := order0Ready.set! cc true
            useOffsets := true
        let coeffCtxBase := blockCtx * 458 + 37 * bc.numBlockClusters
        let mut nonZeros := nonZeros
        let coeffOut := out.getD cc chan0
        let mut coeffOut := coeffOut
        if useOffsets && p.coeffShift == 0 then
          let offsets := order0Offsets.getD cc #[]
          for k in [1:64] do
            let nzi := nonZeros - 1
            let fi := k - 1
            let coeffCtx := (coeffNumNonzeroContext.getD nzi 0 + coeffFreqContext.getD fi 0) * 2 + isPrevNonzero
            if coeffCtx >= 458 then return none
            let cl := pass.dist.clusters.getD (clusterBase + coeffCtxBase + coeffCtx) 0
            let (rt2, pos3, ucoeff) ← match decReadClusteredRT rt b pos cl 0 with
              | some v => pure v
              | none => return none
            rt := rt2
            pos := pos3
            let coeff := unpackSigned ucoeff
            let oi := coeffAt + offsets.getD k 0
            coeffOut := coeffOut.set! oi (coeffAdd (coeffOut.getD oi 0) coeff)
            isPrevNonzero := if ucoeff != 0 then 1 else 0
            nonZeros := nonZeros - isPrevNonzero
            if nonZeros == 0 then break
        else if numBlocks == 1 then
          for k in [1:64] do
            let nzi := nonZeros - 1
            let fi := k - 1
            let coeffCtx := (coeffNumNonzeroContext.getD nzi 0 + coeffFreqContext.getD fi 0) * 2 + isPrevNonzero
            if coeffCtx >= 458 then return none
            let cl := pass.dist.clusters.getD (clusterBase + coeffCtxBase + coeffCtx) 0
            let (rt2, pos3, ucoeff) ← match decReadClusteredRT rt b pos cl 0 with
              | some v => pure v
              | none => return none
            rt := rt2
            pos := pos3
            if ucoeff == 0 then
              isPrevNonzero := 0
              continue
            let coeff := (unpackSigned ucoeff) * (2 : Int) ^ p.coeffShift
            if haveOrd then
              let ord := (order.getD orderId #[]).getD cc []
              let dx := (ord.getD k (0, 0)).1
              let dy := (ord.getD k (0, 0)).2
              let (dx, dy) := if needTranspose then (dy, dx) else (dx, dy)
              let oi := coeffAt + dy * p.outStride + dx
              coeffOut := coeffOut.set! oi (coeffAdd (coeffOut.getD oi 0) coeff)
            isPrevNonzero := 1
            nonZeros := nonZeros - 1
            if nonZeros == 0 then break
        else
          for k in [numBlocks:(numBlocks * 64)] do
            let kk := k - numBlocks
            let nzi := (nonZeros - 1) >>> numBlocksLog
            let fi := kk >>> numBlocksLog
            if nzi > 62 || fi > 62 then return none
            let coeffCtx := (coeffNumNonzeroContext.getD nzi 0 + coeffFreqContext.getD fi 0) * 2 + isPrevNonzero
            if coeffCtx >= 458 then return none
            let cl := pass.dist.clusters.getD (clusterBase + coeffCtxBase + coeffCtx) 0
            let (rt2, pos3, ucoeff) ← match decReadClusteredRT rt b pos cl 0 with
              | some v => pure v
              | none => return none
            rt := rt2
            pos := pos3
            if ucoeff == 0 then
              isPrevNonzero := 0
              continue
            let coeff := (unpackSigned ucoeff) * (2 : Int) ^ p.coeffShift
            if haveOrd then
              let ord := (order.getD orderId #[]).getD cc []
              let dx := (ord.getD k (0, 0)).1
              let dy := (ord.getD k (0, 0)).2
              let (dx, dy) := if needTranspose then (dy, dx) else (dx, dy)
              let oi := coeffAt + dy * p.outStride + dx
              coeffOut := coeffOut.set! oi (coeffAdd (coeffOut.getD oi 0) coeff)
            isPrevNonzero := 1
            nonZeros := nonZeros - 1
            if nonZeros == 0 then break
        if nonZeros != 0 then return none
        if rt.err then return none
        out := out.set! cc coeffOut
  if !decFinalizeRT rt then return none
  return some (out, bis, { order := order, dist := pass.dist }, rt, pos)

end Exr.JxlHfCoeff
