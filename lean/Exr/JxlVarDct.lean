/-
  TinyEXR - verified JPEG XL VarDCT header and coefficient-order model.

  Models the non-transform VarDCT header surface of
  `deps/nanojpxl/src/nanojpxl_vardct.c`:
    * transform type descriptor tables and helpers
      (`nj_tr_select_size`, `nj_tr_matrix_index`, `nj_tr_order_id`,
       `nj_tr_matrix_size`, `nj_tr_need_transpose`),
    * natural coefficient order construction (`fill_natural_order`),
    * quantizer header (`nj_quantizer_read`),
    * LF colour-correlation header (`nj_lf_chan_corr_read`, including the
      IEEE half-to-binary32 bit expansion used by `nj_br_f16`),
    * HF block-context header (`nj_hf_block_ctx_read` and its cluster map).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlFullStream
import Exr.JxlModular
import Exr.JxlMaTree
import Exr.JxlPlain

namespace Exr.JxlVarDct

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlMaTree Exr.JxlPlain Exr.JxlProps

/-! ## Transform descriptors -/

private def listGet? {α : Type} (xs : List α) (i : Nat) : Option α :=
  if h : i < xs.length then some (xs[i]'h) else none

private theorem listGet?_none_of_ge {α : Type} (xs : List α) (i : Nat)
    (h : xs.length ≤ i) : listGet? xs i = none := by
  unfold listGet?
  simp [h]

def trSize : List (Nat × Nat) :=
  [(1,1),(1,1),(1,1),(1,1),(2,2),(4,4),(1,2),(2,1),(1,4),(4,1),(2,4),(4,2),
   (1,1),(1,1),(1,1),(1,1),(1,1),(1,1),(8,8),(4,8),(8,4),(16,16),(8,16),
   (16,8),(32,32),(16,32),(32,16)]

def trMatrixIdx : List Nat :=
  [0,1,2,3,4,5,6,6,7,7,8,8,9,9,10,10,10,10,11,12,12,13,14,14,15,16,16]

def trOrder : List Nat :=
  [0,1,1,1,2,3,4,4,5,5,6,6,1,1,1,1,1,1,7,8,8,9,10,10,11,12,12]

def trMatrixDims : List (Nat × Nat) :=
  [(8,8),(8,8),(8,8),(8,8),(16,16),(32,32),(16,8),(32,8),(32,16),(8,8),
   (8,8),(64,64),(64,32),(128,128),(128,64),(256,256),(256,128)]

def trSelectSize (tr : Nat) : Option (Nat × Nat) := listGet? trSize tr

def trMatrixIndex (tr : Nat) : Option Nat := listGet? trMatrixIdx tr

def trOrderId (tr : Nat) : Option Nat := listGet? trOrder tr

def trMatrixSize (tr : Nat) : Option (Nat × Nat) := do
  let idx ← trMatrixIndex tr
  listGet? trMatrixDims idx

def trNeedTranspose (tr : Nat) : Option Bool := do
  let (bw, bh) ← trSelectSize tr
  if tr == 1 || tr == 2 || tr == 3 || tr == 12 || tr == 13 ||
      tr == 14 || tr == 15 || tr == 16 || tr == 17 then
    pure false
  else
    pure (bh >= bw)

theorem trSelectSize_none_of_ge (tr : Nat) (h : 27 ≤ tr) :
    trSelectSize tr = none := by
  unfold trSelectSize
  apply listGet?_none_of_ge
  simp [trSize]
  omega

theorem trMatrixDims_pos :
    trMatrixDims.all (fun p => 0 < p.1 && 0 < p.2) = true := by decide

theorem trNeedTranspose_dct8 : trNeedTranspose 0 = some true := by
  unfold trNeedTranspose trSelectSize listGet? trSize
  decide

/-! ## Natural coefficient order -/

def orderBlockSizes : List (Nat × Nat) :=
  [(8,8),(8,8),(16,16),(32,32),(16,8),(32,8),(32,16),(64,64),(64,32),
   (128,128),(128,64),(256,256),(256,128)]

/-- `fill_natural_order` from `nanojpxl_vardct.c`: LF-block entries first,
    then anti-diagonals with the exact `x < lbw && y < lbw` skip test. -/
def fillNaturalOrder (bw bh : Nat) : List (Nat × Nat) := Id.run do
  let yScale := bw / bh
  let lbw := bw / 8
  let lbh := bh / 8
  let mut out : Array (Nat × Nat) := #[]
  for idx in [0:lbw * lbh] do
    out := out.push (idx % lbw, idx / lbw)
  for dist in [1:2 * bw] do
    let margin := if dist > bw then dist - bw else 0
    for order in [margin:dist - margin] do
      let (x, y) :=
        if dist % 2 == 1 then (order, dist - 1 - order)
        else (dist - 1 - order, order)
      if !(x < lbw && y < lbw) && y % yScale == 0 then
        out := out.push (x, y / yScale)
  return out.toList

def naturalOrder (id : Nat) : Option (List (Nat × Nat)) := do
  let (bw, bh) ← listGet? orderBlockSizes id
  pure (fillNaturalOrder bw bh)

/-! ## Half-float to binary32 bit expansion -/

/-- Bit pattern of the binary32 float produced by `nj_br_f16` from a 16-bit
    half pattern.  The `e == 31` invalid case maps to bit pattern 0; the
    caller records the reader error flag. -/
def f16ToF32Bits (v : Nat) : Nat :=
  let sign := (v / 32768) % 2
  let e := (v / 1024) % 32
  let m := v % 1024
  if e == 31 then 0
  else if e == 0 then
    if m == 0 then sign * 2 ^ 31
    else
      let k := bitlen m - 1
      let expField := 103 + k
      let mant := (m * 2 ^ (23 - k)) % 2 ^ 23
      sign * 2 ^ 31 + expField * 2 ^ 23 + mant
  else
    sign * 2 ^ 31 + (e + 112) * 2 ^ 23 + m * 2 ^ 13

def readF16C (b : Bytes) (pos : Nat) (err : Bool) : Nat × Nat × Bool :=
  let (v, p1, e1) := readBitsC b pos err 16
  let invalid := (v / 1024) % 32 == 31
  (if invalid then 0 else f16ToF32Bits v, p1, e1 || invalid)

theorem f16ToF32Bits_one : f16ToF32Bits 0x3c00 = 0x3f800000 := by decide

/-! ## Quantizer and LF colour-correlation headers -/

structure Quantizer where
  globalScale : Nat
  quantLf : Nat
  deriving Repr, DecidableEq

/-- Error-latched `nj_quantizer_read`. -/
def quantizerReadC (b : Bytes) (pos : Nat) (err : Bool) :
    Quantizer × Nat × Bool :=
  let (gs, p1, e1) := readU32C b pos err 1 11 2049 11 4097 12 8193 16
  let (ql, p2, e2) := readU32C b p1 e1 16 0 1 5 1 8 1 16
  ({ globalScale := gs, quantLf := ql }, p2, e2)

structure LfChanCorr where
  colourFactor : Nat
  baseCorrXBits : Nat
  baseCorrBBits : Nat
  xFactorLf : Nat
  bFactorLf : Nat
  deriving Repr, DecidableEq

/-- Error-latched `nj_lf_chan_corr_read`, keeping the two correlation floats
    as binary32 bit patterns so no float arithmetic enters the model. -/
def lfChanCorrReadC (b : Bytes) (pos : Nat) (err : Bool) :
    LfChanCorr × Nat × Bool :=
  let (flag, p1, e1) := readBitsC b pos err 1
  if flag == 1 then
    ({ colourFactor := 84, baseCorrXBits := 0, baseCorrBBits := 0x3f800000,
       xFactorLf := 128, bFactorLf := 128 }, p1, e1)
  else
    let (cf, p2, e2) := readU32C b p1 e1 84 0 256 0 2 8 258 16
    let (bx, p3, e3) := readF16C b p2 e2
    let (bb, p4, e4) := readF16C b p3 e3
    let (xf, p5, e5) := readBitsC b p4 e4 8
    let (bf, p6, e6) := readBitsC b p5 e5 8
    ({ colourFactor := cf, baseCorrXBits := bx, baseCorrBBits := bb,
       xFactorLf := xf, bFactorLf := bf }, p6, e6)

theorem lfChanCorrReadC_default (b : Bytes) (pos : Nat) (err : Bool)
    (h : readBitsC b pos err 1 = (1, pos + 1, err)) :
    lfChanCorrReadC b pos err =
      ({ colourFactor := 84, baseCorrXBits := 0, baseCorrBBits := 0x3f800000,
         xFactorLf := 128, bFactorLf := 128 }, pos + 1, err) := by
  unfold lfChanCorrReadC
  simp [h]

/-! ## HF block-context header -/

def defaultBlockCtxMap : List Nat :=
  [0,1,2,2,3,3,4,5,6,6,6,6,6,7,8,9,9,10,11,12,13,14,14,14,14,14,7,8,9,9,
   10,11,12,13,14,14,14,14,14]

theorem defaultBlockCtxMap_length : defaultBlockCtxMap.length = 39 := by decide

structure HfBlockCtx where
  nqf : Nat
  qfThresholds : List Nat
  nlf : List Nat
  lfThresholds : List (List Int)
  map : List Nat
  numBlockClusters : Nat
  deriving Repr, DecidableEq

private def read1Opt (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  readBits b pos 1

/-- `nj_hf_block_ctx_read`: default map shortcut or custom thresholds plus a
    39 * bsize cluster map (`nj_read_clusters`), with the 64-block and
    16-cluster limits. -/
def hfBlockCtxRead (b : Bytes) (pos : Nat) :
    Option (HfBlockCtx × Nat) := Id.run do
  let (flag, p1) ← match read1Opt b pos with
    | none => return none
    | some v => pure v
  if flag == 1 then
    return some ({ nqf := 0, qfThresholds := [], nlf := [0, 0, 0],
                   lfThresholds := [[], [], []],
                   map := defaultBlockCtxMap, numBlockClusters := 15 }, p1)
  let mut pos := p1
  let mut nlf : Array Nat := #[0, 0, 0]
  let mut lfT : Array (List Int) := #[[], [], []]
  let mut bsize := 1
  for c in [0:3] do
    let (n, q) ← match readBits b pos 4 with
      | none => return none
      | some v => pure v
    pos := q
    if n > 15 then return none
    nlf := nlf.set! c n
    bsize := bsize * (n + 1)
    let mut row : List Int := []
    for _ in [0:n] do
      let (t, q1) ← match readU32 b pos 0 4 16 8 272 16 65808 32 with
        | none => return none
        | some v => pure v
      pos := q1
      row := row ++ [unpackSigned t]
    lfT := lfT.set! c row
  let (nq, q2) ← match readBits b pos 4 with
    | none => return none
    | some v => pure v
  pos := q2
  if nq > 15 then return none
  bsize := bsize * (nq + 1)
  let mut qfT : List Nat := []
  for _ in [0:nq] do
    let (t, q3) ← match readU32 b pos 0 2 4 3 12 5 44 8 with
      | none => return none
      | some v => pure v
    pos := q3
    qfT := qfT ++ [1 + t]
  if bsize > 64 then return none
  let (clusters, nc, pC) ← match readClustersFull b pos (bsize * 39) with
    | none => return none
    | some v => pure v
  if nc > 16 then return none
  return some ({ nqf := nq, qfThresholds := qfT,
                 nlf := nlf.toList, lfThresholds := lfT.toList,
                 map := clusters, numBlockClusters := nc }, pC)

theorem hfBlockCtxRead_default (b : Bytes) (pos : Nat) (p1 : Nat)
    (h : read1Opt b pos = some (1, p1)) :
    hfBlockCtxRead b pos =
      some ({ nqf := 0, qfThresholds := [], nlf := [0, 0, 0],
              lfThresholds := [[], [], []],
              map := defaultBlockCtxMap, numBlockClusters := 15 }, p1) := by
  unfold hfBlockCtxRead
  simp [h]

/-! ## HF pass header (coefficient orders + distribution decoder init) -/

structure HfPass where
  /-- Active `(orderId, channel, order)` tables in traversal order. -/
  orders : List (Nat × Nat × List (Nat × Nat)) := []
  dist : Option DecHeader := none
  deriving Repr

/-- `nj_hf_pass_read`: coefficient-order mask, optional permutation decoder
    with per-order/channel Lehmer permutations applied to the natural order,
    final state check, distribution-count overflow guard, and the 495 ×
    presets × clusters distribution decoder header. -/
def hfPassRead (b : Bytes) (pos0 numHfPresets numClusters : Nat) :
    Option (HfPass × Nat) := Id.run do
  let (usedOrders, p1) ← match readU32 b pos0 0x5F 0 0x13 0 0x00 0 0 13 with
    | none => return none
    | some v => pure v
  let mut pos := p1
  let mut orders : List (Nat × Nat × List (Nat × Nat)) := []
  let mut permHdr : Option DecHeader := none
  let mut permState := 0
  if usedOrders != 0 then
    let (hdr, p2) ← match decInitParseFullFrom b pos 8 with
      | none => return none
      | some v => pure v
    pos := p2
    let (rt0, p3) ← match decBeginRT hdr b pos with
      | none => return none
      | some v => pure v
    pos := p3
    permHdr := some hdr
    permState := rt0.state
  let mut mask := usedOrders
  for idx in [0:13] do
    if permHdr.isSome && mask % 2 == 1 then
      let (bw, bh) ← match listGet? orderBlockSizes idx with
        | none => return none
        | some v => pure v
      let size := bw * bh
      let skip := size / 64
      let nat ← match naturalOrder idx with
        | none => return none
        | some v => pure v
      for c in [0:3] do
        let (perm, st1, p4) ← match permHdr with
          | some hdr =>
              match readPermutation hdr b pos permState size skip with
              | none => return none
              | some v => pure v
          | none => return none
        pos := p4
        permState := st1
        let ord := perm.map (fun pi => nat.getD pi (0, 0))
        orders := orders ++ [(idx, c, ord)]
    mask := mask / 2
  if let some hdr := permHdr then
    if !decFinalizeRT { hdr := hdr, state := permState, err := false } then
      return none
  if 495 * numHfPresets * numClusters > 2147483647 then return none
  let numDist := 495 * numHfPresets * numClusters
  let (dist, p5) ← match decInitParseFullFrom b pos numDist with
    | none => return none
    | some v => pure v
  return some ({ orders := orders, dist := some dist }, p5)

/-! ## HF varblock metadata (`nj_hf_meta_read`, EPF-disabled semantics) -/

/-- EPF parameters that feed the sigma plane of `nj_hf_meta_read`. -/
structure EpfParams where
  enabled : Bool
  /-- Binary32 bits of `quant_mul`. -/
  quantMulBits : Nat
  /-- Binary32 bits of the 8-entry sharpness LUT. -/
  sharpLutBits : List Nat
  deriving Repr

structure HfMeta where
  cflW : Nat
  cflH : Nat
  bw : Nat
  bh : Nat
  xFromY : List Int
  bFromY : List Int
  /-- `(dct_select, hf_mul)` per LF block; occupied blocks use `dct_select = 254`. -/
  blockInfo : List (Nat × Int)
  /-- Binary32 bits of the EPF sigma plane (empty unless EPF was enabled). -/
  sigma : List Nat := []
  deriving Repr

def hfMetaRead (global : Option MaConfig) (numLfGroups lfGroupIdx : Nat)
    (lfWidth lfHeight : Nat) (jpegUpsampling : List Nat) (b : Bytes)
    (pos0 : Nat) (epf : Option EpfParams := none) (globalScale : Nat := 1) :
    Option (HfMeta × Nat) := Id.run do
  let bw0 := (lfWidth + 7) / 8
  let bh0 := (lfHeight + 7) / 8
  let cflW := (lfWidth + 63) / 64
  let cflH := (lfHeight + 63) / 64
  let hUp := jpegUpsampling.any (fun v => v == 1 || v == 2)
  let vUp := jpegUpsampling.any (fun v => v == 1 || v == 3)
  let bw := if hUp then ((bw0 + 1) / 2) * 2 else bw0
  let bh := if vUp then ((bh0 + 1) / 2) * 2 else bh0
  let bits := bitlen (if bw * bh > 1 then bw * bh - 1 else 0)
  let (nbMinus1, p1) ← match readBits b pos0 bits with
    | none => return none
    | some v => pure v
  let nbBlocks := nbMinus1 + 1
  if nbBlocks > bw * bh then return none
  let chansIn : Array Channel := #[
    { data := Array.replicate (cflW * cflH) 0, stride := cflW, w := cflW, h := cflH },
    { data := Array.replicate (cflW * cflH) 0, stride := cflW, w := cflW, h := cflH },
    { data := Array.replicate (nbBlocks * 2) 0, stride := nbBlocks,
      w := nbBlocks, h := 2 },
    { data := Array.replicate (bw * bh) 0, stride := bw, w := bw, h := bh }]
  let streamIdx := 1 + 2 * numLfGroups + lfGroupIdx
  let (chansOut, posAfter) ← match decodePlain global streamIdx chansIn b p1 with
    | .ok chs _ st => pure (chs, st)
    | _ => return none
  let c0 := chansOut.getD 0 { data := #[], stride := 0, w := 0, h := 0 }
  let c1 := chansOut.getD 1 { data := #[], stride := 0, w := 0, h := 0 }
  let c2 := chansOut.getD 2 { data := #[], stride := 0, w := 0, h := 0 }
  let c3 := chansOut.getD 3 { data := #[], stride := 0, w := 0, h := 0 }
  let mut xFromY : Array Int := Array.replicate (cflW * cflH) 0
  let mut bFromY : Array Int := Array.replicate (cflW * cflH) 0
  for y in [0:cflH] do
    for x in [0:cflW] do
      let i := y * cflW + x
      xFromY := xFromY.set! i (c0.data.getD (y * c0.stride + x) 0)
      bFromY := bFromY.set! i (c1.data.getD (y * c1.stride + x) 0)
  let mut dctSel := Array.replicate (bw * bh) 255
  let mut hfMulArr : Array Int := Array.replicate (bw * bh) 0
  let mut sigma : Array Nat := Array.replicate (bw * bh) 0
  let epfQuantMul : Float32 := match epf with
    | some ep =>
        if ep.enabled then
          Float32.ofBits (UInt32.ofNat ep.quantMulBits) * 65536.0 /
            Float32.ofNat globalScale
        else 0.0
    | none => 0.0
  let mut dataIdx := 0
  for y in [0:bh] do
    let mut x := 0
    while x < bw do
      let cur := dctSel.getD (y * bw + x) 0
      if cur != 255 then
        x := x + 1
      else
        if dataIdx ≥ nbBlocks then return none
        let ds := c2.data.getD dataIdx 0
        let hm0 := c2.data.getD (c2.stride + dataIdx) 0
        let hm1 := if hm0 < 0 then 0 else if hm0 > 255 then 255 else hm0
        let hm := hm1 + 1
        let sigmaBase : Float32 :=
          if epfQuantMul != 0.0 then epfQuantMul / Float32.ofInt hm else 0.0
        if ds < 0 || ds >= 27 then return none
        let (dw, dh) ← match trSelectSize ds.toNat with
          | none => return none
          | some v => pure v
        if (dw > 1 || dh > 1) && (hUp || vUp) then return none
        if (x % 32) + dw > 32 || (y % 32) + dh > 32 then return none
        for dy in [0:dh] do
          for dx in [0:dw] do
            let bx := x + dx
            let byy := y + dy
            if bx ≥ bw || byy ≥ bh then return none
            let bi := byy * bw + bx
            if dctSel.getD bi 0 != 255 then return none
            if dx == 0 && dy == 0 then
              dctSel := dctSel.set! bi ds.toNat
              hfMulArr := hfMulArr.set! bi hm
            else
              dctSel := dctSel.set! bi 254
            let sharp := c3.data.getD (byy * c3.stride + bx) 0
            if sharp < 0 || sharp >= 8 then return none
            if sigmaBase != 0.0 then
              if let some ep := epf then
                let sharpBits := ep.sharpLutBits.getD sharp.toNat 0
                sigma := sigma.set! (byy * bw + bx)
                  (Float32.toBits (Float32.ofBits (UInt32.ofNat sharpBits) * sigmaBase)).toNat
        dataIdx := dataIdx + 1
        x := x + dw
  let blockInfo := (List.range (bw * bh)).map fun i =>
    (dctSel.getD i 0, if dctSel.getD i 0 == 254 then 0 else hfMulArr.getD i 0)
  return some ({ cflW, cflH, bw, bh, xFromY := xFromY.toList,
                 bFromY := bFromY.toList, blockInfo, sigma := sigma.toList }, posAfter)

/-! ## Dequantization-matrix header modes 1..6 -/

/-- Binary32 bits of `x * 64.0f` for values coming from `readF16C` (all
    nonzero values are finite normal binary32 with exponent ≤ 142). -/
def mul64F32Bits (bits : Nat) : Nat :=
  if bits % 2 ^ 31 == 0 then bits else bits + 6 * 2 ^ 23

theorem mul64F32Bits_zero (sign : Bool) :
    mul64F32Bits (if sign then 0x80000000 else 0) =
      if sign then 0x80000000 else 0 := by
  cases sign <;> decide

structure DqParams where
  n : Nat
  v : List Nat
  deriving Repr, DecidableEq

structure DqEncoding where
  mode : Nat
  dct : List DqParams
  dct4x4 : List DqParams
  fixed : List (List Nat)
  denominator : Nat
  raw : List (List Int) := [[], [], []]
  deriving Repr, DecidableEq

def emptyDqParams : List DqParams :=
  [{ n := 0, v := [] }, { n := 0, v := [] }, { n := 0, v := [] }]

def zeroFixedRows : List (List Nat) :=
  List.replicate 3 (List.replicate 9 0)

def scaleFixedRows (rows : List (List Nat)) (k : Nat) : List (List Nat) :=
  rows.map fun row =>
    (List.range row.length).map fun i =>
      let v := row.getD i 0
      if i < k then mul64F32Bits v else v

def readFixedC (b : Bytes) (pos : Nat) (err : Bool) (n : Nat) :
    List (List Nat) × Nat × Bool := Id.run do
  let mut pos := pos
  let mut err := err
  let mut rows : Array (List Nat) := #[]
  for _ in [0:3] do
    let mut row : List Nat := []
    for _ in [0:n] do
      let (bits, p1, e1) := readF16C b pos err
      pos := p1
      err := e1
      row := row ++ [bits]
    rows := rows.push (row ++ List.replicate (9 - n) 0)
  return (rows.toList, pos, err)

def readDctParamsC (b : Bytes) (pos : Nat) (err : Bool) :
    Option (List DqParams × Nat × Bool) := Id.run do
  let (nMinus1, p1, e1) := readBitsC b pos err 4
  let n := nMinus1 + 1
  if n > 32 then return none
  let mut pos := p1
  let mut err := e1
  let mut rows : Array DqParams := #[]
  for _ in [0:3] do
    let mut row : List Nat := []
    for _ in [0:n] do
      let (bits, p2, e2) := readF16C b pos err
      pos := p2
      err := e2
      row := row ++ [bits]
    let rowScaled := match row with
      | [] => []
      | x :: xs => mul64F32Bits x :: xs
    rows := rows.push { n := n, v := rowScaled }
  return some (rows.toList, pos, err)

/-- Zero-initialized `w`×`h` channel with stride `w` (the mode-7 raw matrix
    channel shape). -/
def rawChannel (w h : Nat) : Channel :=
  { data := Array.replicate (w * h) 0, stride := w, w := w, h := h }

def parseDqSlotC (global : Option MaConfig) (numLfGroups slot mw mh : Nat)
    (mode : Nat) (b : Bytes) (pos : Nat) (err : Bool) :
    Option (DqEncoding × Nat × Bool) := do
  if mode == 1 then
    let (fixed, p1, e1) := readFixedC b pos err 3
    pure ({ mode := 1, dct := emptyDqParams, dct4x4 := emptyDqParams,
            fixed := scaleFixedRows fixed 3, denominator := 0 }, p1, e1)
  else if mode == 2 then
    let (fixed, p1, e1) := readFixedC b pos err 6
    pure ({ mode := 2, dct := emptyDqParams, dct4x4 := emptyDqParams,
            fixed := scaleFixedRows fixed 6, denominator := 0 }, p1, e1)
  else if mode == 3 then
    let (fixed, p1, e1) := readFixedC b pos err 2
    let (dct, p2, e2) ← readDctParamsC b p1 e1
    pure ({ mode := 3, dct := dct, dct4x4 := emptyDqParams,
            fixed := fixed, denominator := 0 }, p2, e2)
  else if mode == 4 then
    let (fixed, p1, e1) := readFixedC b pos err 1
    let (dct, p2, e2) ← readDctParamsC b p1 e1
    pure ({ mode := 4, dct := dct, dct4x4 := emptyDqParams,
            fixed := fixed, denominator := 0 }, p2, e2)
  else if mode == 5 then
    let (fixed, p1, e1) := readFixedC b pos err 9
    let (dct, p2, e2) ← readDctParamsC b p1 e1
    let (dct4, p3, e3) ← readDctParamsC b p2 e2
    pure ({ mode := 5, dct := dct, dct4x4 := dct4,
            fixed := scaleFixedRows fixed 6, denominator := 0 }, p3, e3)
  else if mode == 6 then
    let (dct, p1, e1) ← readDctParamsC b pos err
    pure ({ mode := 0, dct := dct, dct4x4 := emptyDqParams,
            fixed := zeroFixedRows, denominator := 0 }, p1, e1)
  else if mode == 7 then
    let (den, p1, e1) := readF16C b pos err
    match decodePlain global (1 + numLfGroups * 3 + slot)
        #[rawChannel mw mh, rawChannel mw mh, rawChannel mw mh] b p1 with
    | .ok chans _ p2 =>
        pure ({ mode := 7, dct := emptyDqParams, dct4x4 := emptyDqParams,
                fixed := zeroFixedRows, denominator := den,
                raw := chans.toList.map (fun c => c.data.toList) }, p2, e1)
    | _ => none
  else
    none

def dqSlotTransforms : List Nat :=
  [0, 1, 2, 3, 4, 5, 7, 9, 11, 12, 14, 18, 20, 21, 23, 24, 26]


/-! ## Default dequantization encodings (`dq_default`) -/

def mkDqDefault (mode : Nat) (dct dct4 fixed : List (List Nat)) : DqEncoding :=
  { mode := mode
    dct := dct.map fun v => { n := v.length, v := v }
    dct4x4 := dct4.map fun v => { n := v.length, v := v }
    fixed := fixed.map fun r => r ++ List.replicate (9 - r.length) 0
    denominator := 0 }

/-- `dq_default` for each of the 17 matrix slots' transform types, keeping
    float values as exact binary32 bit patterns. -/
def dqDefault (tr : Nat) : DqEncoding :=
  match tr with
  | 0 => mkDqDefault 0 [[0x4544e000, 0x0, 0xbecccccd, 0xbecccccd, 0xbecccccd, 0xc0000000], [0x440c0000, 0x0, 0xbe99999a, 0xbe99999a, 0xbe99999a, 0xbe99999a], [0x44000000, 0xc0000000, 0xbf800000, 0x0, 0xbf800000, 0xc0000000]] [[], [], []] [[], [], []]
  | 1 => mkDqDefault 1 [[], [], []] [[], [], []] [[0x438c0000, 0x45458000, 0x45458000], [0x42700000, 0x44580000, 0x44580000], [0x41900000, 0x43480000, 0x43480000]]
  | 2 => mkDqDefault 2 [[], [], []] [[], [], []] [[0x45700000, 0x45200000, 0x44a00000, 0x44200000, 0x43f00000, 0x43960000], [0x44700000, 0x44200000, 0x43a00000, 0x43340000, 0x430c0000, 0x42f00000], [0x44200000, 0x43a00000, 0x43000000, 0x42800000, 0x42000000, 0x41800000]]
  | 3 => mkDqDefault 3 [[0x45098000, 0x0, 0x0, 0x0], [0x43c40000, 0x0, 0x0, 0x0], [0x42e00000, 0xbe800000, 0xbe800000, 0xbf000000]] [[], [], []] [[0x3f800000, 0x3f800000], [0x3f800000, 0x3f800000], [0x3f800000, 0x3f800000]]
  | 4 => mkDqDefault 0 [[0x460c937e, 0xbfa668f3, 0xbefd0db8, 0xbee0d0e6, 0xbf229007, 0xbf66da92, 0xbfcedff7], [0x454777bd, 0xbf2c9b60, 0xbf4eb594, 0xbee60532, 0xbeb7a18d, 0xbea05ee2, 0xbec096c4], [0x4490b021, 0xc00366af, 0xbfb33333, 0xbf01c251, 0xbedaab30, 0xbfbe2ae0, 0xc09d7821]] [[], [], []] [[], [], []]
  | 5 => mkDqDefault 0 [[0x467599a2, 0xbf833333, 0xbf7ae148, 0xbf66b50b, 0xbecccccd, 0xbef9f48f, 0xbed795b3, 0xbe8a3d71], [0x45e44e1c, 0xbf4ddfc7, 0xbf4367de, 0xbf0e7d96, 0xbefee698, 0xbedfbdee, 0xbecdb9de, 0xbe8be314], [0x456db882, 0xc043e30f, 0xc002a51a, 0xc0018217, 0xbf0cae96, 0xbecccccd, 0xbecccccd, 0xbe99999a]] [[], [], []] [[], [], []]
  | 7 => mkDqDefault 0 [[0x45e24630, 0xbf333333, 0xbf333333, 0xbe4ccccd, 0xbe4ccccd, 0xbe4ccccd, 0xbf000000], [0x44b504f3, 0xbf000000, 0xbf000000, 0xbf000000, 0xbe4ccccd, 0xbe4ccccd, 0xbe4ccccd], [0x43fd6d54, 0xbfb33333, 0xbe4ccccd, 0xbf000000, 0xbf000000, 0xbfc00000, 0xc0666666]] [[], [], []] [[], [], []]
  | 9 => mkDqDefault 0 [[0x467e6cff, 0xbfe40122, 0xbfd0c186, 0xbf84e453, 0xbf59999a, 0xbf333333, 0xbf666666, 0xbf9e3757], [0x459f0943, 0xbea3dd84, 0xbeb50ecb, 0xbe9b573f, 0xbf1c28f6, 0xbf000000, 0xbf000000, 0xbf19999a], [0x45545c6b, 0xbea48505, 0xbeb0add4, 0xbf341206, 0xbf666666, 0xbf800000, 0xbf800000, 0xbf96757e]] [[], [], []] [[], [], []]
  | 11 => mkDqDefault 0 [[0x465853e2, 0xbf789c80, 0xbf2872b0, 0xbed72c52, 0xbe689225, 0xbe61e4f7, 0xbe676c8b, 0xbf19999a], [0x4595f7b6, 0xbf1c7b15, 0xbf567406, 0xbf4a472e, 0xbe89de1e, 0xbec3f4e2, 0xbe6abe79, 0xbe5429e0], [0x44e1e795, 0xbf99999a, 0xbf99999a, 0xbf333333, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | 12 => mkDqDefault 4 [[0x450960cf, 0xbf767343, 0xbf430eaa, 0xbf27b58e], [0x443f1765, 0xbf6d2221, 0xbf77af96, 0xbe8e9161], [0x4403c6e2, 0xbfbacee2, 0xbfb99c4a, 0xbfcaccb6]] [[], [], []] [[0x3f800000], [0x3f800000], [0x3f800000]]
  | 14 => mkDqDefault 5 [[0x450960cf, 0xbf767343, 0xbf430eaa, 0xbf27b58e], [0x443f1765, 0xbf6d2221, 0xbf77af96, 0xbe8e9161], [0x4403c6e2, 0xbfbacee2, 0xbfb99c4a, 0xbfcaccb6]] [[0x45098000, 0x0, 0x0, 0x0], [0x43c40000, 0x0, 0x0, 0x0], [0x42e00000, 0xbe800000, 0xbe800000, 0xbf000000]] [[0x45400000, 0x45400000, 0x43800000, 0x43800000, 0x43800000, 0x43cf0000], [0x44800000, 0x44800000, 0x42480000, 0x42480000, 0x42480000, 0x42680000], [0x43c00000, 0x43c00000, 0x41400000, 0x41400000, 0x41400000, 0x41b00000, 0xbe800000, 0xbe800000, 0xbe800000]]
  | 18 => mkDqDefault 0 [[0x46bb3c55, 0xbf833333, 0xbf47ae14, 0xbf266e44, 0xbe42fc58, 0xbe5530cc, 0xbed795b3, 0xbea798e8], [0x4602f0c4, 0xbe9bbf8e, 0xbeba02ef, 0xbeb694c6, 0xbeb04911, 0xbeac8abb, 0xbe9a86aa, 0xbe8be314], [0x458c6831, 0xbf99999a, 0xbf99999a, 0xbf4ccccd, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | 20 => mkDqDefault 0 [[0x466ffb98, 0xbf833333, 0xbf47ae14, 0xbf266e44, 0xbe42fc58, 0xbe5530cc, 0xbed795b3, 0xbea798e8], [0x45aeeae2, 0xbe9bbf8e, 0xbeba02ef, 0xbeb694c6, 0xbeb04911, 0xbeac8abb, 0xbe9a86aa, 0xbe8be314], [0x45367f63, 0xbf99999a, 0xbf99999a, 0xbf4ccccd, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | 21 => mkDqDefault 0 [[0x473b3c55, 0xbf833333, 0xbf47ae14, 0xbf266e44, 0xbe42fc58, 0xbe5530cc, 0xbed795b3, 0xbea798e8], [0x4682f0c4, 0xbe9bbf8e, 0xbeba02ef, 0xbeb694c6, 0xbeb04911, 0xbeac8abb, 0xbe9a86aa, 0xbe8be314], [0x460c6831, 0xbf99999a, 0xbf99999a, 0xbf4ccccd, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | 23 => mkDqDefault 0 [[0x46effb98, 0xbf833333, 0xbf47ae14, 0xbf266e44, 0xbe42fc58, 0xbe5530cc, 0xbed795b3, 0xbea798e8], [0x462eeae2, 0xbe9bbf8e, 0xbeba02ef, 0xbeb694c6, 0xbeb04911, 0xbeac8abb, 0xbe9a86aa, 0xbe8be314], [0x45b67f63, 0xbf99999a, 0xbf99999a, 0xbf4ccccd, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | 24 => mkDqDefault 0 [[0x47bb3c55, 0xbf833333, 0xbf47ae14, 0xbf266e44, 0xbe42fc58, 0xbe5530cc, 0xbed795b3, 0xbea798e8], [0x4702f0c4, 0xbe9bbf8e, 0xbeba02ef, 0xbeb694c6, 0xbeb04911, 0xbeac8abb, 0xbe9a86aa, 0xbe8be314], [0x468c6831, 0xbf99999a, 0xbf99999a, 0xbf4ccccd, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | 26 => mkDqDefault 0 [[0x476ffb98, 0xbf833333, 0xbf47ae14, 0xbf266e44, 0xbe42fc58, 0xbe5530cc, 0xbed795b3, 0xbea798e8], [0x46bd22e2, 0xbe9bbf8e, 0xbeba02ef, 0xbeb694c6, 0xbeb04911, 0xbeac8abb, 0xbe9a86aa, 0xbe8be314], [0x464acf63, 0xbf99999a, 0xbf99999a, 0xbf4ccccd, 0xbf333333, 0xbf333333, 0xbecccccd, 0xbf000000]] [[], [], []] [[], [], []]
  | _ => mkDqDefault 0 [] [] []

theorem dqDefault_modes :
    (dqSlotTransforms.map fun tr => (dqDefault tr).mode) =
      [0, 1, 2, 3, 0, 0, 0, 0, 0, 4, 5, 0, 0, 0, 0, 0, 0] := by decide

/-! ## Dequant matrix materialization bits (mode 1 layout + transpose) -/

/-- Binary32 reciprocal of an exact power of two (mantissa zero, normal
    exponent), keeping the sign. Returns `none` for zero/denormal/NaN/inf. -/
def f32InvPow2 (bits : Nat) : Option Nat :=
  let s := bits / 2 ^ 31
  let e := (bits / 2 ^ 23) % 2 ^ 8
  let m := bits % 2 ^ 23
  if m == 0 && e != 0 && e != 255 then
    some (s * 2 ^ 31 + (254 - e) * 2 ^ 23)
  else none

/-- `dq_into_channel` mode-1 layout before the final reciprocal: every entry is
    `fixed[0]`, with the corner entries replaced by `1.0f`, `fixed[1]`
    (positions 1 and 8) and `fixed[2]` (position 9). -/
def mode1LayoutBits (fixed : List Nat) : List Nat :=
  let v := fixed.getD 0 0
  (List.range 64).map fun i =>
    if i == 0 then 0x3f800000
    else if i == 1 || i == 8 then fixed.getD 1 0
    else if i == 9 then fixed.getD 2 0
    else v

/-- Mode-1 reciprocal dequant matrix bits (exact when every laid-out value is a
    power of two). -/
def mode1MatrixBits (fixed : List Nat) : List Nat :=
  (mode1LayoutBits fixed).map fun b =>
    match f32InvPow2 b with
    | some x => x
    | none => 0

/-- Transposed matrix index used by `nj_dequant_matrices_ensure`. -/
def transposeIndex (i mw mh : Nat) : Nat := (i % mh) * mw + i / mh

/-- Transposed matrix bits (row-major `mw × mh` to `mh × mw`). -/
def transposeBits (mw mh : Nat) (mat : List Nat) : List Nat :=
  (List.range (mw * mh)).map fun i => mat.getD (transposeIndex i mw mh) 0

/-- `nj_dequant_matrices_read` for `all_default`, mode 0 defaults and modes
    1..6. Modular raw matrices (mode 7) and their immediate matrix
    materialization remain opaque and return `none`. -/
def dequantMatricesRead (global : Option MaConfig) (numLfGroups : Nat)
    (b : Bytes) (pos0 : Nat) :
    Option (List DqEncoding × Nat) := Id.run do
  let (allDefault, p1, e1) := readBitsC b pos0 false 1
  if allDefault == 1 then
    return some (dqSlotTransforms.map dqDefault, p1)
  let mut pos := p1
  let mut err := e1
  let mut encs : List DqEncoding := []
  for slot in [0:17] do
    let tr := dqSlotTransforms.getD slot 0
    let midx := ((trMatrixIndex tr).getD 0)
    let (mode, p2, e2) := readBitsC b pos err 3
    pos := p2
    err := e2
    let allowedMidx := midx == 0 || midx == 1 || midx == 2 ||
      midx == 3 || midx == 9 || midx == 10
    if mode >= 1 && mode <= 5 && !allowedMidx then return none
    let (mw, mh) := (trMatrixDims.getD midx (8, 8))
    let (enc, p3, e3) ← if mode == 0 then
        pure (dqDefault tr, p2, e2)
      else match parseDqSlotC global numLfGroups slot mw mh mode b pos err with
      | some v => pure v
      | none => return none
    pos := p3
    err := e3
    encs := encs ++ [enc]
  return some (encs, pos)

theorem f32InvPow2_one : f32InvPow2 0x3f800000 = some 0x3f800000 := by decide
theorem f32InvPow2_two : f32InvPow2 0x40000000 = some 0x3f000000 := by decide
theorem f32InvPow2_four : f32InvPow2 0x40800000 = some 0x3e800000 := by decide

theorem mode1MatrixBits_length (fixed : List Nat) :
    (mode1MatrixBits fixed).length = 64 := by
  simp [mode1MatrixBits, mode1LayoutBits]

theorem transposeIndex_lt (i mw mh : Nat) (hmh : 0 < mh) (hi : i < mw * mh) :
    transposeIndex i mw mh < mw * mh := by
  unfold transposeIndex
  have hx : i % mh < mh := Nat.mod_lt _ hmh
  have hy : i / mh < mw := (Nat.div_lt_iff_lt_mul hmh).mpr (by simpa [Nat.mul_comm] using hi)
  calc (i % mh) * mw + i / mh < ((i % mh) + 1) * mw := by
        rw [Nat.add_mul, Nat.one_mul]
        omega
    _ ≤ mh * mw := Nat.mul_le_mul_right _ (by omega)
    _ = mw * mh := Nat.mul_comm _ _

theorem transposeIndex_involutive (i mw mh : Nat) (hmw : 0 < mw) (hmh : 0 < mh)
    (hi : i < mw * mh) :
    transposeIndex (transposeIndex i mw mh) mh mw = i := by
  unfold transposeIndex
  have hx : i % mh < mh := Nat.mod_lt _ hmh
  have hy : i / mh < mw := (Nat.div_lt_iff_lt_mul hmh).mpr (by simpa [Nat.mul_comm] using hi)
  have hmod : ((i % mh) * mw + i / mh) % mw = i / mh := by
    rw [Nat.add_comm, Nat.mul_comm (i % mh) mw, Nat.add_mul_mod_self_left]
    exact Nat.mod_eq_of_lt hy
  have hdiv : ((i % mh) * mw + i / mh) / mw = i % mh := by
    rw [Nat.add_comm, Nat.mul_comm (i % mh) mw, Nat.add_mul_div_left _ _ hmw]
    rw [Nat.div_eq_of_lt hy]
    exact Nat.zero_add _
  rw [hmod, hdiv]
  rw [Nat.mul_comm]
  exact Nat.div_add_mod i mh

/-- One mode-2 band assignment: band `i` writes `fixed[i]` into the symmetric
    `dim × dim` square of the 8×8 grid (`dq_into_channel` mode 2). -/
def mode2Assign (fixed : List Nat) (out : Array Nat) (i : Nat) : Array Nat :=
  let shift := i / 2
  let dim := 2 ^ shift
  let val := fixed.getD i 0
  if i % 2 == 0 then
    (List.range dim).foldl (fun out y =>
      (List.range dim).foldl (fun out x =>
        (out.set! (y * 8 + (dim + x)) val).set! ((dim + x) * 8 + y) val) out) out
  else
    (List.range dim).foldl (fun out y =>
      (List.range dim).foldl (fun out x =>
        out.set! ((dim + y) * 8 + (dim + x)) val) out) out

/-- `dq_into_channel` mode-2 layout (DCT2) before the final reciprocal. -/
def mode2LayoutBits (fixed : List Nat) : List Nat :=
  ((List.range 6).foldl (mode2Assign fixed)
    ((Array.replicate 64 0).set! 0 0x3f800000)).toList

def mode2MatrixBits (fixed : List Nat) : List Nat :=
  (mode2LayoutBits fixed).map fun b =>
    match f32InvPow2 b with
    | some x => x
    | none => 0

private theorem foldl_size_of_preserves {f : Array Nat → Nat → Array Nat}
    (hf : ∀ a x, (f a x).size = a.size) :
    ∀ (l : List Nat) (a : Array Nat), (l.foldl f a).size = a.size
  | [], a => rfl
  | x :: xs, a => by
      rw [List.foldl_cons, foldl_size_of_preserves hf xs (f a x), hf]

private theorem set_size (a : Array Nat) (i v : Nat) : (a.set! i v).size = a.size :=
  Array.size_set! a i v

theorem mode2Assign_size (fixed : List Nat) (out : Array Nat) (i : Nat) :
    (mode2Assign fixed out i).size = out.size := by
  unfold mode2Assign
  split
  · exact foldl_size_of_preserves
      (fun a x => by
        exact foldl_size_of_preserves (fun a x => by rw [set_size, set_size]) (List.range _) a)
      (List.range _) out
  · exact foldl_size_of_preserves
      (fun a x => by
        exact foldl_size_of_preserves (fun a x => by rw [set_size]) (List.range _) a)
      (List.range _) out

theorem mode2LayoutBits_length (fixed : List Nat) :
    (mode2LayoutBits fixed).length = 64 := by
  have h := foldl_size_of_preserves (f := mode2Assign fixed)
    (fun a x => mode2Assign_size fixed a x) (List.range 6)
    ((Array.replicate 64 0).set! 0 0x3f800000)
  simp only [Array.set!_eq_setIfInBounds, Array.size_setIfInBounds, Array.size_replicate] at h
  simp [mode2LayoutBits, h]

/-- Exact binary32 bits of an integer with `|n| < 2^24` (denormal-free). -/
def f32OfSmallInt (n : Int) : Nat :=
  let a := n.natAbs
  if a = 0 then 0 else
    let k := a.log2
    let e := 127 + k
    let m := (a - 2 ^ k) * 2 ^ (23 - k)
    (if n < 0 then 2 ^ 31 else 0) + e * 2 ^ 23 + m

/-- Exact binary32 product `r * d` where `d` is a signed power of two
    (binary32 bits with zero mantissa and normal exponent) and `|r| < 2^24`. -/
def f32MulPow2 (denBits : Nat) (r : Int) : Option Nat :=
  let ds : Nat := denBits / 2 ^ 31
  let de : Nat := (denBits / 2 ^ 23) % 2 ^ 8
  let dm : Nat := denBits % 2 ^ 23
  if dm != 0 || de == 0 || de == 255 then none
  else
    let a := r.natAbs
    if a = 0 then some 0
    else
      let k := a.log2
      let ex : Int := (127 : Int) + (k : Int) + ((de : Int) - 127)
      if ex < 1 || 254 < ex then none
      else
        let m := (a - 2 ^ k) * 2 ^ (23 - k)
        let sg : Nat := if (r < 0) == (ds == 0) then 2 ^ 31 else 0
        some (sg + ex.toNat * 2 ^ 23 + m)

/-- Mode-7 materialized matrix bits: raw int32 samples times a signed
    power-of-two denominator. -/
def mode7MatrixBits (raw : List Int) (denBits : Nat) : Option (List Nat) :=
  raw.mapM (f32MulPow2 denBits)

theorem f32OfSmallInt_one : f32OfSmallInt 1 = 0x3f800000 := by decide
theorem f32OfSmallInt_two : f32OfSmallInt 2 = 0x40000000 := by decide
theorem f32OfSmallInt_three : f32OfSmallInt 3 = 0x40400000 := by decide
theorem f32OfSmallInt_neg_one : f32OfSmallInt (-1) = 0xbf800000 := by decide
theorem f32OfSmallInt_zero : f32OfSmallInt 0 = 0 := by decide

theorem f32MulPow2_one_one : f32MulPow2 0x3f800000 1 = some 0x3f800000 := by decide
theorem f32MulPow2_neg_one : f32MulPow2 0xbf800000 (-1) = some 0x3f800000 := by decide
theorem f32MulPow2_two_three : f32MulPow2 0x40000000 3 = some 0x40c00000 := by decide
theorem f32MulPow2_half_three : f32MulPow2 0x3f000000 3 = some 0x3fc00000 := by decide
theorem f32MulPow2_neg_two_three : f32MulPow2 0xc0000000 (-3) = some 0x40c00000 := by decide

def hfPresetBits (numHfPresets : Nat) : Nat :=
  bitlen (if 1 < numHfPresets then numHfPresets - 1 else 0)

theorem hfPresetBits_one : hfPresetBits 1 = 0 := by decide
theorem hfPresetBits_two : hfPresetBits 2 = 1 := by decide
theorem hfPresetBits_three : hfPresetBits 3 = 2 := by decide
theorem hfPresetBits_four : hfPresetBits 4 = 2 := by decide
theorem hfPresetBits_five : hfPresetBits 5 = 3 := by decide
theorem hfPresetBits_nine : hfPresetBits 9 = 4 := by decide

def hfCoeffPrologue (numHfPresets numBlockClusters numDist : Nat)
    (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  match readBits b pos (hfPresetBits numHfPresets) with
  | none => none
  | some (hfp, p1) =>
      if hfp >= numHfPresets then none
      else
        let ctxSize := 495 * numBlockClusters
        let clusterBase := ctxSize * hfp
        if clusterBase + ctxSize > numDist then none
        else some (hfp, p1)

theorem hfCoeffPrologue_bounds (numHfPresets numBlockClusters numDist : Nat)
    (b : Bytes) (pos hfp p : Nat)
    (h : hfCoeffPrologue numHfPresets numBlockClusters numDist b pos = some (hfp, p)) :
    hfp < numHfPresets ∧ 495 * numBlockClusters * (hfp + 1) ≤ numDist ∧
      p = pos + hfPresetBits numHfPresets := by
  unfold hfCoeffPrologue at h
  dsimp only at h
  split at h
  · simp at h
  · rename_i v p0 hread
    split at h
    · simp at h
    · rename_i hlt
      split at h
      · simp at h
      · rename_i hle
        obtain ⟨rfl, rfl⟩ := h
        refine ⟨by omega, ?_, ?_⟩
        · have hle' : 495 * numBlockClusters * hfp + 495 * numBlockClusters ≤ numDist := by
            omega
          calc 495 * numBlockClusters * (hfp + 1)
              = 495 * numBlockClusters * hfp + 495 * numBlockClusters := by
                rw [Nat.mul_succ]
            _ ≤ numDist := hle'
        · exact readBits_pos b pos (hfPresetBits numHfPresets) hfp p hread

/-- `coeff_freq_context`: frequency context per coefficient index. -/
def coeffFreqContext : List Nat := [
      0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 15, 16, 16, 17, 17, 18, 18, 19, 19,
      20, 20, 21, 21, 22, 22, 23, 23, 23, 23, 24, 24, 24, 24, 25, 25, 25, 25, 26, 26, 26, 26,
      27, 27, 27, 27, 28, 28, 28, 28, 29, 29, 29, 29, 30, 30, 30, 30]

/-- `coeff_num_nonzero_context`: nonzero-count context per coefficient index. -/
def coeffNumNonzeroContext : List Nat := [
      0, 31, 62, 62, 93, 93, 93, 93, 123, 123, 123, 123, 152, 152, 152, 152, 152, 152, 152, 152,
      180, 180, 180, 180, 180, 180, 180, 180, 180, 180, 180, 180, 206, 206, 206, 206, 206, 206,
      206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206, 206,
      206, 206, 206, 206, 206, 206, 206]

/-- Coefficient context `(num_nonzero_ctx + freq_ctx) * 2 + is_prev_nonzero`,
    rejected by the decoder when `≥ 458`. -/
def coeffContext (nzi fi prev : Nat) : Nat :=
  ((coeffNumNonzeroContext.getD nzi 0) + (coeffFreqContext.getD fi 0)) * 2 + prev

theorem coeffFreqContext_length : coeffFreqContext.length = 63 := by decide
theorem coeffNumNonzeroContext_length : coeffNumNonzeroContext.length = 63 := by decide

theorem coeffFreqContext_le (x : Nat) (hx : x ∈ coeffFreqContext) : x ≤ 30 := by
  have h : coeffFreqContext.all (· ≤ 30) = true := by decide
  exact of_decide_eq_true ((List.all_eq_true.mp h) x hx)

theorem coeffNumNonzeroContext_le (x : Nat) (hx : x ∈ coeffNumNonzeroContext) : x ≤ 206 := by
  have h : coeffNumNonzeroContext.all (· ≤ 206) = true := by decide
  exact of_decide_eq_true ((List.all_eq_true.mp h) x hx)

theorem coeffNumNonzeroContext_le_31 (x : Nat) (hx : x ∈ coeffNumNonzeroContext.take 32) :
    x ≤ 180 := by
  have h : (coeffNumNonzeroContext.take 32).all (· ≤ 180) = true := by decide
  exact of_decide_eq_true ((List.all_eq_true.mp h) x hx)

private theorem getD_mem (l : List Nat) (i : Nat) (d : Nat) (hi : i < l.length) :
    l.getD i d ∈ l := by
  rw [List.getD_eq_getElem?_getD]
  simp [List.getElem?_eq_getElem hi]

private theorem getD_mem_take (l : List Nat) (i : Nat) (d : Nat) (hi : i < (l.take n).length) :
    l.getD i d ∈ l.take n := by
  have hlen : l.getD i d = (l.take n).getD i d := by
    rw [List.getD_eq_getElem?_getD, List.getD_eq_getElem?_getD]
    rw [List.getElem?_take_of_lt (by
      have := hi
      rw [List.length_take] at this
      omega)]
  rw [hlen]
  exact getD_mem (l.take n) i d hi

theorem coeffContext_le (nzi fi prev : Nat) (hn : nzi < 63) (hf : fi < 63) (hp : prev ≤ 1) :
    coeffContext nzi fi prev ≤ 473 := by
  unfold coeffContext
  have h1 : coeffNumNonzeroContext.getD nzi 0 ≤ 206 :=
    coeffNumNonzeroContext_le _ (getD_mem _ nzi 0 (by rw [coeffNumNonzeroContext_length]; exact hn))
  have h2 : coeffFreqContext.getD fi 0 ≤ 30 :=
    coeffFreqContext_le _ (getD_mem _ fi 0 (by rw [coeffFreqContext_length]; exact hf))
  omega

theorem coeffContext_lt_458_of_nzi_le_31 (nzi fi prev : Nat) (hn : nzi ≤ 31) (hf : fi < 63)
    (hp : prev ≤ 1) :
    coeffContext nzi fi prev < 458 := by
  unfold coeffContext
  have h1 : coeffNumNonzeroContext.getD nzi 0 ≤ 180 :=
    coeffNumNonzeroContext_le_31 _ (getD_mem_take _ nzi 0 (by
      rw [List.length_take]
      have : coeffNumNonzeroContext.length = 63 := coeffNumNonzeroContext_length
      omega))
  have h2 : coeffFreqContext.getD fi 0 ≤ 30 :=
    coeffFreqContext_le _ (getD_mem _ fi 0 (by rw [coeffFreqContext_length]; exact hf))
  omega

theorem coeffContext_62_62_1 : coeffContext 62 62 1 = 473 := by decide

theorem unpackSigned_zero : unpackSigned 0 = 0 := by decide
theorem unpackSigned_one : unpackSigned 1 = -1 := by decide
theorem unpackSigned_two : unpackSigned 2 = 1 := by decide
theorem unpackSigned_three : unpackSigned 3 = -2 := by decide

theorem unpackSigned_even (k : Nat) (hk : 2 * k < 2 ^ 32) :
    unpackSigned (2 * k) = (k : Int) := by
  unfold unpackSigned
  have h : 2 * k % 2 ^ 32 = 2 * k := Nat.mod_eq_of_lt hk
  rw [h]
  simp

theorem unpackSigned_odd (k : Nat) (hk : 2 * k + 1 < 2 ^ 32) :
    unpackSigned (2 * k + 1) = -((k : Int) + 1) := by
  unfold unpackSigned
  have h : (2 * k + 1) % 2 ^ 32 = 2 * k + 1 := Nat.mod_eq_of_lt hk
  rw [h]
  have hodd : (2 * k + 1) % 2 = 1 := by omega
  simp [hodd]
  omega

theorem unpackSigned_eq_zero_iff (u : Nat) (hu : u < 2 ^ 32) :
    unpackSigned u = 0 ↔ u = 0 := by
  constructor
  · intro h
    rcases Nat.mod_two_eq_zero_or_one u with hp | hp
    · have hu2 : 2 * (u / 2) = u := by omega
      rw [← hu2, unpackSigned_even (u / 2) (by omega)] at h
      omega
    · have hu2 : 2 * (u / 2) + 1 = u := by omega
      rw [← hu2, unpackSigned_odd (u / 2) (by omega)] at h
      omega
  · intro h
    subst h
    exact unpackSigned_zero

theorem unpackSigned_pos_iff (u : Nat) (hu : u < 2 ^ 32) :
    0 < unpackSigned u ↔ u % 2 = 0 ∧ u ≠ 0 := by
  constructor
  · intro h
    rcases Nat.mod_two_eq_zero_or_one u with hp | hp
    · exact ⟨hp, by rintro rfl; rw [unpackSigned_zero] at h; omega⟩
    · have hu2 : 2 * (u / 2) + 1 = u := by omega
      rw [← hu2, unpackSigned_odd (u / 2) (by omega)] at h
      omega
  · rintro ⟨hpar, hne⟩
    have hu2 : 2 * (u / 2) = u := by omega
    rw [← hu2, unpackSigned_even (u / 2) (by omega)]
    omega

/-- Signed int32 interpretation of a `uint32` bit pattern. -/
def wrapI32 (z : Int) : Int :=
  if z % 4294967296 < 2147483648 then z % 4294967296 else z % 4294967296 - 4294967296

/-- `NJ_COEFF_ADD`: coefficients accumulate with unsigned wraparound. -/
def coeffAdd (a v : Int) : Int := wrapI32 (a + v)

theorem wrapI32_range (z : Int) : -2147483648 ≤ wrapI32 z ∧ wrapI32 z < 2147483648 := by
  unfold wrapI32
  split
  · constructor <;> omega
  · have h1 := Int.emod_nonneg z (by decide : (4294967296 : Int) ≠ 0)
    have h2 := Int.emod_lt_of_pos z (by decide : (0 : Int) < 4294967296)
    constructor <;> omega

theorem wrapI32_mod (z : Int) : wrapI32 z % 4294967296 = z % 4294967296 := by
  unfold wrapI32
  split <;> omega

theorem emod_eq_of_bounds (a : Int) (ha : -2147483648 ≤ a ∧ a < 2147483648) :
    a % 4294967296 = if 0 ≤ a then a else a + 4294967296 := by
  split
  · exact Int.emod_eq_of_lt (by omega) (by omega)
  · have h1 : (a + 4294967296) % 4294967296 = a + 4294967296 :=
      Int.emod_eq_of_lt (by omega) (by omega)
    have h2 : (a + 4294967296) % 4294967296 = a % 4294967296 := by
      rw [Int.add_emod, Int.emod_self, Int.add_zero, Int.emod_emod]
    omega

theorem wrapI32_eq_self (a : Int) (ha : -2147483648 ≤ a ∧ a < 2147483648) :
    wrapI32 a = a := by
  unfold wrapI32
  rw [emod_eq_of_bounds a ha]
  split
  · omega
  · omega

theorem wrapI32_idem (z : Int) : wrapI32 (wrapI32 z) = wrapI32 z :=
  wrapI32_eq_self _ (wrapI32_range z)

theorem wrapI32_congr {a b : Int} (h : a % 4294967296 = b % 4294967296) :
    wrapI32 a = wrapI32 b := by
  unfold wrapI32
  rw [h]

theorem wrapI32_add (x y : Int) : wrapI32 (wrapI32 x + y) = wrapI32 (x + y) := by
  apply wrapI32_congr
  rw [Int.add_emod, wrapI32_mod, ← Int.add_emod]

theorem wrapI32_add' (x y : Int) : wrapI32 (x + wrapI32 y) = wrapI32 (x + y) := by
  rw [Int.add_comm x, wrapI32_add, Int.add_comm]

theorem coeffAdd_comm (a b : Int) : coeffAdd a b = coeffAdd b a := by
  unfold coeffAdd
  rw [Int.add_comm]

theorem coeffAdd_assoc (a b c : Int) :
    coeffAdd (coeffAdd a b) c = coeffAdd a (coeffAdd b c) := by
  unfold coeffAdd
  rw [wrapI32_add, Int.add_assoc, ← wrapI32_add']

theorem coeffAdd_zero (a : Int) (ha : -2147483648 ≤ a ∧ a < 2147483648) :
    coeffAdd a 0 = a := by
  unfold coeffAdd
  rw [Int.add_zero, wrapI32_eq_self a ha]

/-! ## Port of the nanojpxl double-precision math helpers -/

def njSqrt (x : Float) : Float :=
  if !(x > 0) then 0
  else
    let u := x.toBits
    let v0 := Float.ofBits ((u >>> 1) + (1023 : UInt64) <<< 51)
    (List.range 5).foldl (fun v _ => 0.5 * (v + x / v)) v0

def njSqrtF (x : Float32) : Float32 := Float.toFloat32 (njSqrt x.toFloat)

/-- `nj_log2` of a positive finite double. -/
def njLog2 (x : Float) : Float :=
  let u := x.toBits
  let e : Int := (u >>> 52).toNat - 1023
  let m0 := Float.ofBits ((u &&& 0x000fffffffffffff) ||| 0x3ff0000000000000)
  let (m, e) := if m0 > 1.4142135623730951 then (m0 * 0.5, e + 1) else (m0, e)
  let t := (m - 1) / (m + 1)
  let t2 := t * t
  let (sum, _) := (List.range 10).foldl (fun (sum, term) k =>
    let kk := 2 * k + 1
    (sum + term / Float.ofNat kk, term * t2)) (0, t)
  Float.ofInt e + 2 * sum * 1.4426950408889634

/-- `nj_exp2`. -/
def njExp2 (x0 : Float) : Float :=
  let x := if x0 > 1023 then 1023 else x0
  if !(x > -1022) then 0
  else
    let nf := if x < 0 then (x - 0.5).floor else (x + 0.5).floor
    let n : Int := if nf < 0 then -((((-nf).toUInt64).toNat : Int)) else (((nf.toUInt64).toNat : Int))
    let f := (x - Float.ofInt n) * 0.6931471805599453
    let (sum, _) := (List.range 13).foldl (fun (sum, term) k =>
      let kk := k + 1
      let term := term * f / Float.ofNat kk
      (sum + term, term)) (1, 1)
    let scale := Float.ofBits ((UInt64.ofNat (n + 1023).toNat) <<< 52)
    sum * scale

def njPowF (x : Float32) (y : Float32) : Float32 :=
  if y.toFloat == 0 then 1
  else if !(x.toFloat > 0) then 0
  else Float.toFloat32 (njExp2 (y.toFloat * njLog2 x.toFloat))


/-- `dq_mult`: expand the DCT parameter into a multiplicative band factor. -/
def dqMult (x : Float32) : Float32 :=
  if x > 0.0 then 1.0 + x else 1.0 / (1.0 - x)

/-- `dq_interpolate`: log-linear interpolation between adjacent bands. -/
def dqInterpolate (pos maxV : Float32) (bands : Array Float32) (len : Nat) : Float32 :=
  if len == 1 then bands.getD 0 0
  else
    let scaledPos := pos * Float32.ofNat (len - 1) / maxV
    let idx :=
      let k := ((List.range len).filter (fun k => Float32.ofNat k ≤ scaledPos)).length
      let k := if k == 0 then 0 else k - 1
      min k (len - 2)
    let frac := scaledPos - Float32.ofNat idx
    let a := bands.getD idx 0
    let b := bands.getD (idx + 1) 0
    a * njPowF (b / a) frac

/-- `dct_quant_weights`: band construction (rejecting non-positive bands) and
    the radial interpolation over a `width × height` grid. -/
def dctQuantWeights (params : Array Float32) (width height : Nat) :
    Option (Array Float32) :=
  let n := params.size
  if n == 0 then none else
  let bands := ((List.range n).foldl (fun bands i =>
      if i == 0 then bands.set! 0 (params.getD 0 0)
      else bands.set! i (bands.getD (i - 1) 0 * dqMult (params.getD i 0)))
    (Array.replicate n 0))
  if !(bands.all (fun v => v > 0.0)) then none else
  some ((List.range height).foldl (fun out y =>
    (List.range width).foldl (fun out x =>
      let dx := Float32.ofNat x / Float32.ofNat (width - 1)
      let dy := Float32.ofNat y / Float32.ofNat (height - 1)
      let distance := njSqrtF (dx * dx + dy * dy)
      out.set! (y * width + x)
        (dqInterpolate distance (1.4142135623730951 + 0.000001) bands n)) out)
    (Array.replicate (width * height) 0))

/-- Mode-0 matrix bits: DCT weights plus the final reciprocal. -/
def mode0MatrixBits (params : Array Float32) (width height : Nat) : Option (List Nat) :=
  (dctQuantWeights params width height).map fun ws =>
    ws.toList.map fun w => (Float32.toBits (1.0 / w)).toNat

theorem dqInterpolate_len_one (pos maxV : Float32) (bands : Array Float32) :
    dqInterpolate pos maxV bands 1 = bands.getD 0 0 := by
  simp [dqInterpolate]

/-- Mode-3 (DCT4) matrix bits: 4×4 weights replicated into 2×2 tiles, then the
    corner entries divided by the fixed values, then the reciprocal. -/
def mode3MatrixBits (fixed params : Array Float32) : Option (List Nat) :=
  (dctQuantWeights params 4 4).map fun ws =>
    let out := (List.range 4).foldl (fun out y =>
      (List.range 4).foldl (fun out x =>
        let v := ws.getD (y * 4 + x) 0
        ((out.set! (y * 16 + x * 2) v).set! (y * 16 + x * 2 + 1) v
          |>.set! ((y * 2 + 1) * 8 + x * 2) v)
          |>.set! ((y * 2 + 1) * 8 + x * 2 + 1) v) out)
      (Array.replicate 64 0)
    let f0 := fixed.getD 0 0
    let f1 := fixed.getD 1 0
    let out := ((out.set! 1 (out.getD 1 0 / f0)).set! 8 (out.getD 8 0 / f0))
      |>.set! 9 (out.getD 9 0 / f1)
    out.toList.map fun v => (Float32.toBits (1.0 / v)).toNat

/-- Mode-4 (DCT4X8) matrix bits: 8×4 weights with duplicated rows, entry 8
    divided by the fixed value, then the reciprocal. -/
def mode4MatrixBits (fixed params : Array Float32) : Option (List Nat) :=
  (dctQuantWeights params 8 4).map fun ws =>
    let out := (List.range 4).foldl (fun out y =>
      (List.range 8).foldl (fun out x =>
        (out.set! ((y * 2) * 8 + x) (ws.getD (y * 8 + x) 0))
          |>.set! ((y * 2 + 1) * 8 + x) (ws.getD (y * 8 + x) 0)) out)
      (Array.replicate 64 0)
    let out := out.set! 8 (out.getD 8 0 / fixed.getD 0 0)
    out.toList.map fun v => (Float32.toBits (1.0 / v)).toNat

def afvFreqs : Array Float32 := #[0.0, 0.0, 0.8517779, 5.3777843, 0.0, 0.0, 4.734748, 5.4492455, 1.659827, 4.0, 7.275749, 10.423227, 2.6629324, 7.6306577, 8.962389, 12.971662]

/-- Mode-5 (AFV) matrix bits before/after the reciprocal. -/
def mode5MatrixBits (fixed : Array Float32) (dctParams dct4Params : Array Float32) :
    Option (List Nat) :=
  match dctQuantWeights dctParams 8 4, dctQuantWeights dct4Params 4 4 with
  | some w48, some w44 =>
      let bands := (List.range 4).foldl (fun bands i =>
          if i == 0 then bands.set! 0 (fixed.getD 5 0)
          else bands.set! i (bands.getD (i - 1) 0 * dqMult (fixed.getD (5 + i) 0)))
        (Array.replicate 4 0)
      let out := (List.range 4).foldl (fun out y =>
        (List.range 4).foldl (fun out x =>
          let v :=
            if x == 0 && y == 0 then 1.0
            else if x == 0 && y == 1 then fixed.getD 2 0
            else if x == 1 && y == 0 then fixed.getD 3 0
            else if x == 1 && y == 1 then fixed.getD 4 0
            else
              dqInterpolate (afvFreqs.getD (y * 4 + x) 0 - afvFreqs.getD 2 0)
                (afvFreqs.getD 15 0 - afvFreqs.getD 2 0 + 0.000001) bands 4
          out.set! (16 * y + 2 * x) v) out) (Array.replicate 64 0)
      let out := (List.range 4).foldl (fun out y =>
        let row0 := y * 16
        let row1 := row0 + 8
        let out := (List.range 8).foldl (fun out x =>
          out.set! (row1 + x) (if y == 0 && x == 0 then fixed.getD 0 0 else w48.getD (y * 8 + x) 0)) out
        (List.range 4).foldl (fun out x =>
          out.set! (row0 + x * 2 + 1) (if y == 0 && x == 0 then fixed.getD 1 0 else w44.getD (y * 4 + x) 0)) out) out
      some (out.toList.map fun v => (Float32.toBits (1.0 / v)).toNat)
  | _, _ => none


end Exr.JxlVarDct

