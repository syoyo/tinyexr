/-
  TinyEXR - verified JPEG XL lossy pipeline kernel models.

  Starts with `nj_copy_lf_dequant`, which scales the integer LF image into the
  float coefficient plane using a binary64-computed scale.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlCfl
import Exr.JxlDctFwd
import Exr.JxlImageHeader

namespace Exr.JxlLossy

open Exr Exr.JxlBits Exr.JxlModular Exr.JxlImageHeader Exr.JxlDct Exr.JxlDctFwd Exr.JxlVarDct Exr.JxlDequant Exr.JxlCfl

/-- `nj_copy_lf_dequant` in Lean: the scale is computed in binary64 and cast
    to binary32, then each integer LF sample is scaled in binary32. -/
def copyLfDequant (dst0 : Array Float32) (dstride : Nat)
    (src : Array Int) (sw sh sstride : Nat)
    (globalScale quantLf : Nat) (mLf : Float32) (extraPrecision : Nat) :
    Array Float32 :=
  let precisionScale : Nat := 1 <<< (9 - extraPrecision)
  let scaleInv : Float := Float.ofNat globalScale * Float.ofNat quantLf
  let scale : Float32 :=
    Float.toFloat32 (mLf.toFloat * Float.ofNat precisionScale / scaleInv)
  (List.range sh).foldl (fun dst y =>
    (List.range sw).foldl (fun dst x =>
      dst.set! (y * dstride + x)
        (Float32.ofInt (src.getD (y * sstride + x) 0) * scale)) dst) dst0

/-- `lf` scale factors: binary64 computation of `512*m_lf/(global_scale*quant_lf)`
    cast to binary32. -/
def lfScale (mLf : Array Float32) (globalScale quantLf : Nat) : Array Float32 :=
  let scaleInv : Float := Float.ofNat globalScale * Float.ofNat quantLf
  mLf.map fun v => Float.toFloat32 (512.0 * v.toFloat / scaleInv)

/-- One row of the smoothing buffer update: the up+down sums and the fresh
    `next_up` row, then the ring-role swap. -/
def smoothRowBuf (buf0 : Array Float32) (plane : Array (Array Float32))
    (width stride y : Nat) (up nextUp : Array Nat) :
    Array Float32 × Array Nat × Array Nat :=
  (List.range 3).foldl (fun (buf, up, nextUp) c =>
    let pc := plane.getD c #[]
    let ud := width * (3 * c + 2)
    let buf := (List.range width).foldl (fun buf x =>
      buf.set! (ud + x) (buf.getD (up.getD c 0 + x) 0 +
        pc.getD ((y + 2) * stride + x) 0)) buf
    let buf := (List.range width).foldl (fun buf x =>
      buf.set! (nextUp.getD c 0 + x) (pc.getD ((y + 1) * stride + x) 0)) buf
    (buf, up.set! c (nextUp.getD c 0), nextUp.set! c (up.getD c 0)))
    (buf0, up, nextUp)

/-- The interior x loop of one row. -/
def smoothRowX (plane0 : Array (Array Float32)) (buf : Array Float32)
    (lf : Array Float32) (width stride y : Nat) (prev0 : Array Float32) :
    Array (Array Float32) :=
  ((List.range (width - 2)).foldl (fun (plane, prev) x0 =>
    let x := x0 + 1
    let row := (y + 1) * stride
    let (gap, self, wa) := (List.range 3).foldl (fun (gap, self, wa) c =>
      let pc := plane.getD c #[]
      let side := prev.getD c 0 + pc.getD (row + x + 1) 0 +
        buf.getD (width * (3 * c + 2) + x) 0
      let diag := buf.getD (width * (3 * c + 2) + x - 1) 0 +
        buf.getD (width * (3 * c + 2) + x + 1) 0
      let selfc := pc.getD (row + x) 0
      let wac := selfc * 0.052262735 + side * 0.2034514 + diag * 0.03348292
      let gapT := (wac - selfc).abs / lf.getD c 0
      ((if gapT > gap then gapT else gap), self.set! c selfc, wa.set! c wac))
      (0.5, Array.replicate 3 0, Array.replicate 3 0)
    let gs0 : Float32 := 3.0 - 4.0 * gap
    let gapScale : Float32 := if gs0 < 0.0 then 0.0 else gs0
    (List.range 3).foldl (fun (plane, prev) c =>
      let pc := plane.getD c #[]
      let selfc := self.getD c 0
      (plane.set! c (pc.set! (row + x)
          ((wa.getD c 0 - selfc) * gapScale + selfc)),
        prev.set! c selfc)) (plane, prev)) (plane0, prev0)).1

/-- `nj_adaptive_lf_smoothing` in binary32. -/
def adaptiveLfSmoothing (plane0 : Array (Array Float32)) (width height stride : Nat)
    (mLf : Array Float32) (globalScale quantLf : Nat) : Option (Array (Array Float32)) :=
  if width ≤ 2 || height ≤ 2 then some plane0
  else
    let lf := lfScale mLf globalScale quantLf
    let buf0 : Array Float32 := Array.replicate (width * 9) 0
    let buf1 := (List.range 3).foldl (fun buf c =>
      (List.range width).foldl (fun buf x =>
        buf.set! (width * (3 * c) + x) ((plane0.getD c #[]).getD x 0)) buf) buf0
    let up0 : Array Nat := #[width * 0, width * 3, width * 6]
    let nextUp0 : Array Nat := #[width * 1, width * 4, width * 7]
    ((List.range (height - 2)).foldl (fun (plane, buf, up, nextUp) y =>
      let (buf, up, nextUp) := smoothRowBuf buf plane width stride y up nextUp
      let prev0 : Array Float32 :=
        (List.range 3).foldl (fun prev c =>
          prev.set! c ((plane.getD c #[]).getD ((y + 1) * stride) 0)) (Array.replicate 3 0)
      (smoothRowX plane buf lf width stride y prev0, buf, up, nextUp))
      (plane0, buf1, up0, nextUp0)).1

private def chan0 : Array Float32 := #[]

private def chanN : Array Nat := #[]

/-- Inputs of `finish_blocks`: the frame's planes plus the dequant matrices,
    quantizer, CFL factors and quant-bias parameters. -/
structure FinishBlocksInput where
  bw : Nat
  bh : Nat
  ps : Nat
  cflW : Nat
  cflH : Nat
  blockInfo : Array Exr.JxlHfCoeff.HfBlockInfo
  coeff : Array (Array Nat)
  lf : Array (Array Float32)
  xFromY : Array Int
  bFromY : Array Int
  baseCorrX : Float32
  baseCorrB : Float32
  colourFactor : Nat
  dmMatrix : Array (Array (Array Float32))
  dmMatrixTr : Array (Array (Array Float32))
  quantGlobalScale : Nat
  quantLf : Nat
  qmScale : Array Float32
  quantBias : Array Float32
  quantBiasNum : Float32

def writeBack {α : Type} [Inhabited α] (arr sub : Array α) (off : Nat) : Array α :=
  (List.range sub.size).foldl (fun a i => a.set! (off + i) (sub.getD i default)) arr

theorem writeBack_size {α : Type} [Inhabited α] (arr sub : Array α) (off : Nat) :
    (writeBack arr sub off).size = arr.size := by
  unfold writeBack
  rw [foldl_size _ (fun a x => by rw [Array.size_set!])]

/-- `finish_blocks`: dequantise every nonzero block/channel, undo
    chroma-from-luma, then fill each varblock's LF corner and inverse
    transform it. -/
def finishBlocks (p : FinishBlocksInput) : Array (Array Nat) :=
  let coeff := (List.range 3).foldl (fun coeff c =>
    (List.range p.bh).foldl (fun coeff byy =>
      (List.range p.bw).foldl (fun coeff bx =>
        let bi := p.blockInfo.getD (byy * p.bw + bx)
          { dctSelect := 255, hfMul := 0, hfNonzeroMask := 0 }
        if bi.dctSelect >= trSize.length then coeff
        else if bi.hfNonzeroMask &&& (1 <<< c) == 0 then coeff
        else
          let (bw8, bh8) := (trSelectSize bi.dctSelect).getD (1, 1)
          let off := (byy * 8) * p.ps + bx * 8
          let n := (bh8 * 8 - 1) * p.ps + bw8 * 8
          let ch := coeff.getD c chanN
          let sub := ch.extract off (off + n)
          let slot := (trMatrixIndex bi.dctSelect).getD 0
          let mat :=
            if (trNeedTranspose bi.dctSelect).getD false then
              (p.dmMatrixTr.getD slot #[]).getD c chan0
            else (p.dmMatrix.getD slot #[]).getD c chan0
          let resBits := dequantVarblock sub
            p.ps bi.dctSelect bi.hfMul.toNat p.quantGlobalScale mat
            (p.qmScale.getD c 0) (p.quantBias.getD c 0) p.quantBiasNum
          coeff.set! c (writeBack ch resBits off)) coeff) coeff) p.coeff
  let coeffF := coeff.map fun ch => ch.map fun u => Float32.ofBits (UInt32.ofNat u)
  let coeffF := cflHf coeffF p.ps (p.bw * 8) (p.bh * 8) p.xFromY p.bFromY p.cflW
    p.baseCorrX p.baseCorrB p.colourFactor false
  let coeff := coeffF.map fun ch => ch.map fun v => (Float32.toBits v).toNat
  (List.range 3).foldl (fun coeff c =>
    (List.range p.bh).foldl (fun coeff byy =>
      (List.range p.bw).foldl (fun coeff bx =>
        let bi := p.blockInfo.getD (byy * p.bw + bx)
          { dctSelect := 255, hfMul := 0, hfNonzeroMask := 0 }
        if bi.dctSelect >= trSize.length then coeff
        else
          let (bw8, bh8) := (trSelectSize bi.dctSelect).getD (1, 1)
          let off := (byy * 8) * p.ps + bx * 8
          let n := (bh8 * 8 - 1) * p.ps + bw8 * 8
          let ch := coeff.getD c chanN
          let blkF := (ch.extract off (off + n)).map
            (fun u => Float32.ofBits (UInt32.ofNat u))
          let blk := fillVarblockLf blkF p.ps bi.dctSelect
            (p.lf.getD c #[]) p.bw bx byy
          let blk :=
            if bi.hfNonzeroMask &&& ((1 <<< c) ||| (1 <<< 1)) == 0 then
              transformVarblockLfOnly blk p.ps bi.dctSelect
            else transformVarblock blk p.ps bi.dctSelect
          coeff.set! c (writeBack ch (blk.map fun v => (Float32.toBits v).toNat) off)) coeff) coeff) coeff

/-- `NJ_EPF_INV_SIGMA_NUM` as a binary32 constant. -/
def epfInvSigmaNum : Float32 := 6.6 * (0.70710678118654752 - 1.0)

/-- `merge_hf_meta`: copy one LF group's block info and sigma (converted to
    inverse sigma) into the frame planes, and its CFL factors. -/
def mergeHfMeta (vBw vBh vCflW vCflH : Nat)
    (vBi : Array Exr.JxlHfCoeff.HfBlockInfo) (vSig : Array Float32)
    (vX vB : Array Int)
    (mBw mBh mCflW mCflH : Nat) (mBi : Array Exr.JxlHfCoeff.HfBlockInfo)
    (mSig : Array Float32) (mX mB : Array Int) (bx0 by0 : Nat) :
    Array Exr.JxlHfCoeff.HfBlockInfo × Array Float32 × Array Int × Array Int :=
  let dflt : Exr.JxlHfCoeff.HfBlockInfo :=
    { dctSelect := 0, hfMul := 0, hfNonzeroMask := 0 }
  let (vBi, vSig) := (List.range mBh).foldl (fun (vBi, vSig) y =>
    if by0 + y < vBh then
      (List.range mBw).foldl (fun (vBi, vSig) x =>
        if bx0 + x < vBw then
          let to := (by0 + y) * vBw + bx0 + x
          let sigma := mSig.getD (y * mBw + x) 0
          (vBi.set! to (mBi.getD (y * mBw + x) dflt),
            vSig.set! to (if sigma >= 0.3 then epfInvSigmaNum / sigma else 0.0))
        else (vBi, vSig)) (vBi, vSig)
    else (vBi, vSig)) (vBi, vSig)
  let (vX, vB) := (List.range mCflH).foldl (fun (vX, vB) y =>
    if by0 / 8 + y < vCflH then
      (List.range mCflW).foldl (fun (vX, vB) x =>
        if bx0 / 8 + x < vCflW then
          let to := (by0 / 8 + y) * vCflW + bx0 / 8 + x
          (vX.set! to (mX.getD (y * mCflW + x) 0),
            vB.set! to (mB.getD (y * mCflW + x) 0))
        else (vX, vB)) (vX, vB)
    else (vX, vB)) (vX, vB)
  (vBi, vSig, vX, vB)

/-- `read_lf`: decode one LF group's three modular channels (stream order
    Y, X, B), dequantise them into the LF float planes and store the quantised
    values. -/
def readLf (global : Option Exr.JxlMaTree.MaConfig) (index w h bx0 by0 vBw : Nat)
    (quantGlobal quantLf : Nat) (mLf : Array Float32)
    (lf0 : Array (Array Float32)) (lfq0 : Array (Array Int))
    (b : Bytes) (pos0 : Nat) :
    Option (Array (Array Float32) × Array (Array Int) × Nat) := do
  let (extra, p1) ← match readBits b pos0 2 with
    | some v => pure v
    | none => none
  let chansIn : Array Exr.JxlProps.Channel :=
    #[{ data := Array.replicate (w * h) 0, stride := w, w := w, h := h },
      { data := Array.replicate (w * h) 0, stride := w, w := w, h := h },
      { data := Array.replicate (w * h) 0, stride := w, w := w, h := h }]
  let (chans, pos2) ← match Exr.JxlPlain.decodePlain global (1 + index) chansIn b p1 with
    | .ok chs _ st => pure (chs, st)
    | _ => none
  let mut lf := lf0
  let mut lfq := lfq0
  for i in [0:3] do
    let src := chans.getD ([1, 0, 2].getD i 0) { data := #[], stride := 0, w := 0, h := 0 }
    let srcData := src.data
    let off := by0 * vBw + bx0
    let sub := (lf.getD i chan0).extract off (off + ((h - 1) * vBw + w))
    let res := copyLfDequant sub vBw srcData w h w quantGlobal quantLf (mLf.getD i 0) extra
    lf := lf.set! i (writeBack (lf.getD i chan0) res off)
    let mut q := lfq.getD i #[]
    for y in [0:h] do
      for x in [0:w] do
        q := q.set! ((by0 + y) * vBw + bx0 + x) (srcData.getD (y * w + x) 0)
    lfq := lfq.set! i q
  return (lf, lfq, pos2)

/-- `write_output`: XYB coefficients to linear sRGB (or luminance for a gray
    image) with the opsin inverse matrix. -/
def writeOutput (coeff : Array (Array Float32)) (w h ps stride channels : Nat)
    (intensityTarget : Float32) (opsinInv opsinBias : Array Float32) :
    Array Float32 :=
  let scale := 255.0 / intensityTarget
  let cbrtBias := opsinBias.map Float32.cbrt
  (List.range h).foldl (fun dst y =>
    (List.range w).foldl (fun dst x =>
      let px := (coeff.getD 0 #[]).getD (y * ps + x) 0
      let py := (coeff.getD 1 #[]).getD (y * ps + x) 0
      let pb := (coeff.getD 2 #[]).getD (y * ps + x) 0
      let gl := py + px - cbrtBias.getD 0 0
      let gm := py - px - cbrtBias.getD 1 0
      let gs := pb - cbrtBias.getD 2 0
      let l := (gl * gl * gl + opsinBias.getD 0 0) * scale
      let mm := (gm * gm * gm + opsinBias.getD 1 0) * scale
      let sc := (gs * gs * gs + opsinBias.getD 2 0) * scale
      let r := opsinInv.getD 0 0 * l + opsinInv.getD 1 0 * mm + opsinInv.getD 2 0 * sc
      let g := opsinInv.getD 3 0 * l + opsinInv.getD 4 0 * mm + opsinInv.getD 5 0 * sc
      let bb := opsinInv.getD 6 0 * l + opsinInv.getD 7 0 * mm + opsinInv.getD 8 0 * sc
      if channels == 1 then
        dst.set! (y * stride + x) (0.2126 * r + 0.7152 * g + 0.0722 * bb)
      else
        ((dst.set! (y * stride + 3 * x) r).set! (y * stride + 3 * x + 1) g)
          |>.set! (y * stride + 3 * x + 2) bb)
    dst) (Array.replicate (stride * h) 0)

/-- Decoded `image_info` (floats kept as binary32 bit patterns). -/
structure LossyImageInfo where
  channels : Nat
  intensityTargetBits : Nat
  opsinInvBits : List Nat
  opsinBiasBits : List Nat
  quantBiasBits : List Nat
  quantBiasNumBits : Nat
  deriving Repr, DecidableEq

/-- Result of the lossy header readers: parsed value, unsupported, or corrupt. -/
inductive HeaderResult (α : Type) where
  | ok (v : α)
  | unsupported
  | corrupt
  deriving Repr

def skipCustomXyC (b : Bytes) (pos : Nat) (err : Bool) : Nat × Bool :=
  (List.range 2).foldl (fun (pos, err) _ =>
    let (_, q, f) := readU32C b pos err 0 19 524288 19 1048576 20 2097152 21
    (q, f)) (pos, err)

/-- `read_colour` (lossy path): returns the channel count and the new position. -/
def readColourC (b : Bytes) (pos0 : Nat) (err0 : Bool) : HeaderResult (Nat × Nat) :=
  let (srgb, p1, e1) := readBitsC b pos0 err0 1
  if srgb == 1 then .ok (3, p1)
  else
    let (icc, p2, e2) := readBitsC b p1 e1 1
    if icc != 0 then .unsupported
    else
      let (space, p3, e3) := readEnumC b p2 e2
      if space > 1 then .unsupported
      else
        let (white, p4, e4) := readEnumC b p3 e3
        let (p5, e5) := if white == 2 then skipCustomXyC b p4 e4 else (p4, e4)
        let (prim, p6, e6) := if space == 0 then readEnumC b p5 e5 else (1, p5, e5)
        if white != 1 || prim != 1 then .unsupported
        else
          let (hasTf, p7, e7) := readBitsC b p6 e6 1
          let (_, p8, e8) := if hasTf == 1 then
              let (z, q, f) := readBitsC b p7 e7 24
              (z, q, f)
            else readEnumC b p7 e7
          let (_, p9, _) := readEnumC b p8 e8
          .ok (if space == 1 then 1 else 3, p9)

def f32bits (x : Float32) : Nat := (Float32.toBits x).toNat

instance : Monad HeaderResult where
  pure := HeaderResult.ok
  bind r f := match r with
    | .ok v => f v
    | .unsupported => .unsupported
    | .corrupt => .corrupt

def defaultLossyInfo : LossyImageInfo :=
  { channels := 3, intensityTargetBits := f32bits 255.0,
    opsinInvBits := [f32bits 11.031566901960783, f32bits (-9.866943921568629),
      f32bits (-0.16462299647058826), f32bits (-3.254147380392157),
      f32bits 4.418770392156863, f32bits (-0.16462299647058826),
      f32bits (-3.6588512862745097), f32bits 2.7129230470588235,
      f32bits 1.9459282392156863],
    opsinBiasBits := [f32bits (-0.0037930732552754493),
      f32bits (-0.0037930732552754493), f32bits (-0.0037930732552754493)],
    quantBiasBits := [f32bits (1.0 - 0.05465007330715401),
      f32bits (1.0 - 0.07005449891748593), f32bits (1.0 - 0.049935103337343655)],
    quantBiasNumBits := f32bits 0.145 }

def readF16s (b : Bytes) (pos : Nat) (err : Bool) (n : Nat) : List Nat × Nat × Bool :=
  (List.range n).foldl (fun (acc, pos, err) _ =>
    let (v, q, f) := readBitsC b pos err 16
    (acc ++ [v], q, f)) ([], pos, err)

def readMetaBlock (b : Bytes) (pos : Nat) (err : Bool) (info0 : LossyImageInfo) :
    HeaderResult (LossyImageInfo × Nat × Bool) := do
  let (extraFields, p1, e1) := readBitsC b pos err 1
  let (p1, e1) ←
    if extraFields == 1 then
      let (orient, q1, f1) := readBitsC b p1 e1 3
      if orient != 0 then (.unsupported : HeaderResult (Nat × Bool))
      else
        let (intr, q2, f2) := readBitsC b q1 f1 1
        if intr != 0 then .unsupported
        else
          let (prev, q3, f3) := readBitsC b q2 f2 1
          if prev != 0 then .unsupported
          else
            let (anim, q4, f4) := readBitsC b q3 f3 1
            if anim != 0 then .unsupported
            else pure (q4, f4)
    else pure (p1, e1)
  let (isFloat, p2, e2) := readBitsC b p1 e1 1
  let (p3, e3) ←
    if isFloat == 1 then
      let (_, q1, f1) := readU32C b p2 e2 32 0 16 0 24 0 1 6
      let (_, q2, f2) := readBitsC b q1 f1 4
      pure (q2, f2)
    else
      let (_, q1, f1) := readU32C b p2 e2 8 0 10 0 12 0 1 6
      pure (q1, f1)
  let (_, p4, e4) := readBitsC b p3 e3 1
  let (_, p5, e5) := readU32C b p4 e4 0 0 1 0 2 4 1 12
  let (xyb, p6, e6) := readBitsC b p5 e5 1
  if xyb != 1 then (.unsupported : HeaderResult (LossyImageInfo × Nat × Bool))
  else
    match readColourC b p6 e6 with
    | .ok (ch, p7) =>
        let info := { info0 with channels := ch }
        let (info, p8, e8) ←
          if extraFields == 1 then
            let (toneMap, q1, f1) := readBitsC b p7 e6 1
            if toneMap == 0 then
              let (it, q2, f2) := readBitsC b q1 f1 16
              let (_, q3, f3) := readBitsC b q2 f2 16
              let (_, q4, f4) := readBitsC b q3 f3 1
              let (_, q5, f5) := readBitsC b q4 f4 16
              pure ({ info with intensityTargetBits := it }, q5, f5)
            else pure (info, q1, f1)
          else pure (info, p7, e6)
        let (p9, e9) := readExtensionsC b p8 e8
        pure (info, p9, e9)
    | .unsupported => .unsupported
    | .corrupt => .corrupt

def readLossyImageHeader (b : Bytes) (pos0 : Nat) :
    HeaderResult (LossyImageInfo × Nat) := do
  let (magic, p1, e1) := readBitsC b pos0 false 16
  if magic != 0x0aff then (.corrupt : HeaderResult (LossyImageInfo × Nat))
  else
    let (w, h, p2, e2) := readSizeC b p1 e1
    if e2 || w == 0 || h == 0 then .corrupt
    else
      let (defMeta, p3, e3) := readBitsC b p2 e2 1
      let (info, p4, e4) ←
        if defMeta == 0 then readMetaBlock b p3 e3 defaultLossyInfo
        else pure (defaultLossyInfo, p3, e3)
      let (custom, p5, e5) := readBitsC b p4 e4 1
      if custom != 0 then
        if e5 then .corrupt else pure (info, p5)
      else
        let (hasOverride, p6, e6) := readBitsC b p5 e5 1
        let (info, p7, e7) ←
          if hasOverride == 0 then
            let (vals, q, f) := readF16s b p6 e6 16
            pure ({ info with
              opsinInvBits := vals.take 9,
              opsinBiasBits := (vals.drop 9).take 3,
              quantBiasBits := (vals.drop 12).take 3,
              quantBiasNumBits := vals.getD 15 0 }, q, f)
          else pure (info, p6, e6)
        let (mask, p8, e8) := readBitsC b p7 e7 3
        let (p9, e9) :=
          if (mask &&& 1) != 0 then
            let (_, q, f) := readF16s b p8 e8 15
            (q, f)
          else (p8, e8)
        let (p10, e10) :=
          if (mask &&& 2) != 0 then
            let (_, q, f) := readF16s b p9 e9 55
            (q, f)
          else (p9, e9)
        let (p11, e11) :=
          if (mask &&& 4) != 0 then
            let (_, q, f) := readF16s b p10 e10 210
            (q, f)
          else (p10, e10)
        if e11 || info.intensityTargetBits == 0 || 2 ^ 31 ≤ info.intensityTargetBits then
          .corrupt
        else pure (info, p11)

structure GabParams where
  enabled : Bool
  weights : List Nat
  deriving Repr

structure EpfFrame where
  enabled : Bool
  iters : Nat
  sharpLutBits : List Nat
  channelScaleBits : List Nat
  quantMulBits : Nat
  pass0Bits : Nat
  pass2Bits : Nat
  borderBits : Nat
  deriving Repr

structure FrameHeaderData where
  numPasses : Nat
  shift : List Nat
  xQmScale : Nat
  bQmScale : Nat
  skipSmoothing : Bool
  gab : GabParams
  epf : EpfFrame
  deriving Repr

def defaultGab : GabParams :=
  { enabled := true, weights := [f32bits 0.115169525, f32bits 0.061248592,
      f32bits 0.115169525, f32bits 0.061248592, f32bits 0.115169525,
      f32bits 0.061248592] }

def defaultEpf : EpfFrame :=
  { enabled := true, iters := 2,
    sharpLutBits := (List.range 8).map fun i => f32bits (Float32.ofNat i / 7.0),
    channelScaleBits := [f32bits 40.0, f32bits 5.0, f32bits 3.5],
    quantMulBits := f32bits 0.46, pass0Bits := f32bits 0.9,
    pass2Bits := f32bits 6.5, borderBits := f32bits (2.0 / 3.0) }

def defaultFrame : FrameHeaderData :=
  { numPasses := 1, shift := [], xQmScale := 3, bQmScale := 2,
    skipSmoothing := false, gab := defaultGab, epf := defaultEpf }

def readFiltersC (b : Bytes) (pos : Nat) (err : Bool) (fh0 : FrameHeaderData) :
    FrameHeaderData × Nat × Bool :=
  let (gabEn, p1, e1) := readBitsC b pos err 1
  let fh := { fh0 with gab := { fh0.gab with enabled := gabEn == 1 } }
  let (fh, p2, e2) :=
    if gabEn == 1 then
      let (custom, q1, f1) := readBitsC b p1 e1 1
      if custom == 1 then
        let (vals, q2, f2) := readF16s b q1 f1 6
        ({ fh with gab := { fh.gab with weights := vals } }, q2, f2)
      else (fh, q1, f1)
    else (fh, p1, e1)
  let (iters, p3, e3) := readBitsC b p2 e2 2
  let fh := { fh with epf := { fh.epf with iters := iters, enabled := iters != 0 } }
  if iters == 0 then (fh, p3, e3)
  else
    let (hasSharp, p4, e4) := readBitsC b p3 e3 1
    let (fh, p5, e5) :=
      if hasSharp == 1 then
        let (vals, q, f) := readF16s b p4 e4 8
        ({ fh with epf := { fh.epf with sharpLutBits := vals } }, q, f)
      else (fh, p4, e4)
    let (hasChan, p6, e6) := readBitsC b p5 e5 1
    let (fh, p7, e7) :=
      if hasChan == 1 then
        let (vals, q1, f1) := readF16s b p6 e6 3
        let (_, q2, f2) := readBitsC b q1 f1 32
        ({ fh with epf := { fh.epf with channelScaleBits := vals } }, q2, f2)
      else (fh, p6, e6)
    let (hasQ, p8, e8) := readBitsC b p7 e7 1
    if hasQ == 1 then
      let (vals, q, f) := readF16s b p8 e8 4
      ({ fh with epf := { fh.epf with quantMulBits := vals.getD 0 0, pass0Bits := vals.getD 1 0, pass2Bits := vals.getD 2 0, borderBits := vals.getD 3 0 } }, q, f)
    else (fh, p8, e8)

def readPassesC (b : Bytes) (npass : Nat) (pos : Nat) (err : Bool) :
    HeaderResult (List Nat × Nat × Bool) := do
  if npass == 1 then pure ([], pos, err)
  else
    let (numDs, p1, e1) := readU32C b pos err 0 0 1 0 2 0 3 1
    if 4 < numDs then (.corrupt : HeaderResult (List Nat × Nat × Bool))
    else
      let (shifts, p2, e2) := ((List.range (npass - 1)).foldl (fun (acc, p, e) _ =>
        let (v, q, f) := readBitsC b p e 2
        (acc ++ [v], q, f)) ([], p1, e1))
      let (p3, e3) := ((List.range numDs).foldl (fun (p, e) _ =>
        let (_, q, f) := readU32C b p e 1 0 2 0 4 0 8 0
        (q, f)) (p2, e2))
      let (p4, e4) := ((List.range numDs).foldl (fun (p, e) _ =>
        let (_, q, f) := readU32C b p e 0 0 1 0 2 0 0 3
        (q, f)) (p3, e3))
      pure (shifts, p4, e4)

def readLossyFrameHeader (b : Bytes) (pos0 : Nat) :
    HeaderResult (FrameHeaderData × Nat) := do
  let (allDefault, p1, e1) := readBitsC b pos0 false 1
  if allDefault == 1 then
    if e1 then (.corrupt : HeaderResult (FrameHeaderData × Nat))
    else pure (defaultFrame, p1)
  else
    let (kind, p2, _) := readBitsC b p1 e1 2
    if kind != 0 then (.unsupported : HeaderResult (FrameHeaderData × Nat))
    else
      let (isVarDct, p3, e3) := readBitsC b p2 false 1
      if isVarDct != 0 then .unsupported
      else
        let (flags, p4, e4) := readU64C b p3 e3
        if (flags &&& 0xFFFFFFFFFFFFFF7F) != 0 then .unsupported
        else
          let (up, p5, e5) := readU32C b p4 e4 1 0 2 0 4 0 8 0
          if up != 1 then .unsupported
          else
            let (xq, p6, e6) := readBitsC b p5 e5 3
            let (bq, p7, e7) := readBitsC b p6 e6 3
            let (npass, p8, e8) := readU32C b p7 e7 1 0 2 0 3 0 4 3
            if npass == 0 || 11 < npass then .corrupt
            else
              let (shifts, p9, e9) ← readPassesC b npass p8 e8
              let (crop, q1, f1) := readBitsC b p9 e9 1
              if crop != 0 then .unsupported
              else
                let (replace, q2, f2) := readU32C b q1 f1 0 0 1 0 2 0 3 2
                if replace != 0 then .unsupported
                else
                  let (only, q3, f3) := readBitsC b q2 f2 1
                  if only != 1 then .unsupported
                  else
                    let (name, q4, f4) := readU32C b q3 f3 0 0 0 4 16 5 48 10
                    let q5 := q4 + name * 8
                    let (filters, q6, f6) :=
                      let (hasFilters, r1, g1) := readBitsC b q5 f4 1
                      if hasFilters == 0 then
                        let (fh, r2, g2) := readFiltersC b r1 g1 defaultFrame
                        let (r3, g3) := readExtensionsC b r2 g2
                        (some fh, r3, g3)
                      else (none, r1, g1)
                    let (r4, g4) := readExtensionsC b q6 f6
                    let fh := filters.getD defaultFrame
                    if g4 then .corrupt
                    else
                      pure ({ fh with xQmScale := xq, bQmScale := bq, numPasses := npass, shift := shifts, skipSmoothing := (flags &&& 0x80) != 0 }, r4)

end Exr.JxlLossy
