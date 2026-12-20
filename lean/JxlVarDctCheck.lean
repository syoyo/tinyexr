/-
  TinyEXR - JPEG XL VarDCT header/descriptor differential checker
  (C vs Lean).  Reads records produced by test/v3/jxl_vardct_vectors.c.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlVarDct
import Exr.JxlHfCoeff
import Exr.JxlDct
import Exr.JxlDctFwd
import Exr.JxlEpf
import Exr.JxlGabor
import Exr.JxlFrame
import Exr.JxlDequant
import Exr.JxlCfl
import Exr.JxlLossy
import Exr.JxlToc

open Exr Exr.JxlBits Exr.JxlVarDct

def fields (s : String) : List String :=
  (s.splitOn " ").filter (· != "")

def hexDigit (c : Char) : Option Nat :=
  if '0' ≤ c && c ≤ '9' then some (c.toNat - '0'.toNat)
  else if 'a' ≤ c && c ≤ 'f' then some (c.toNat - 'a'.toNat + 10)
  else if 'A' ≤ c && c ≤ 'F' then some (c.toNat - 'A'.toNat + 10)
  else none

def parseHexList : List Char → Option (List Nat)
  | [] => some []
  | c :: rest => do
      let x ← hexDigit c
      let tl ← parseHexList rest
      pure (x :: tl)

def parseBytes (s : String) : Option Bytes :=
  if s == "-" then some ByteArray.empty
  else do
    let ds ← parseHexList s.toList
    if ds.length % 2 != 0 then none else
    let rec pairs : List Nat → Option (List UInt8)
      | [] => some []
      | a :: b :: rest => do
          let tl ← pairs rest
          pure ((a * 16 + b).toUInt8 :: tl)
      | _ => none
    let bs ← pairs ds
    pure (ByteArray.mk (Array.mk bs))

def byteAt (bs : Bytes) (i : Nat) : Nat := (bs.data.getD i 0).toNat

def decU32At (bs : Bytes) (off : Nat) : Nat :=
  byteAt bs off + 256 * byteAt bs (off + 1) +
  65536 * byteAt bs (off + 2) + 16777216 * byteAt bs (off + 3)

def decI32At (bs : Bytes) (off : Nat) : Int :=
  let u := decU32At bs off
  if u ≥ 2147483648 then (u : Int) - 4294967296 else (u : Int)

def decU64At (bs : Bytes) (off : Nat) : Nat :=
  decU32At bs off + 4294967296 * decU32At bs (off + 4)

def orderHash (pairs : List (Nat × Nat)) : Nat :=
  pairs.foldl (fun h p =>
    let h1 := (h * 16777619 + p.1) % 4294967296
    (h1 * 16777619 + p.2) % 4294967296) 2166136261

def parseNumList (xs : List String) : Option (List Nat) :=
  xs.mapM (·.toNat?)

def checkT (args : List String) : Bool :=
  match parseNumList args with
  | some [tr, bw, bh, midx, ord, mw, mh, trans] =>
      trSelectSize tr == some (bw, bh) &&
      trMatrixIndex tr == some midx &&
      trOrderId tr == some ord &&
      trMatrixSize tr == some (mw, mh) &&
      trNeedTranspose tr == some (trans == 1)
  | _ => false

def checkO (args : List String) : Bool :=
  match args with
  | idS :: nS :: hashS :: rest =>
      match idS.toNat?, nS.toNat?, hashS.toNat?, parseNumList rest with
      | some id, some n, some hash, some samples =>
          if samples.length != 16 then false else
          match naturalOrder id with
          | none => false
          | some pairs =>
              let expected :=
                [pairs.getD 0 (0,0), pairs.getD 1 (0,0),
                 pairs.getD 2 (0,0), pairs.getD 3 (0,0),
                 pairs.getD (n - 4) (0,0), pairs.getD (n - 3) (0,0),
                 pairs.getD (n - 2) (0,0), pairs.getD (n - 1) (0,0)]
              let actual :=
                (List.range 8).map fun i =>
                  (samples.getD (2*i) 0, samples.getD (2*i+1) 0)
              pairs.length == n && orderHash pairs == hash &&
              expected == actual
      | _, _, _, _ => false
  | _ => false

def checkQ (args : List String) : Bool :=
  match args with
  | hex :: gsS :: qlS :: posS :: errS :: [] =>
      match parseBytes hex, gsS.toNat?, qlS.toNat?, posS.toNat?, errS.toNat? with
      | some b, some gs, some ql, some posExp, some errExp =>
          let (q, p, e) := quantizerReadC b 0 false
          q.globalScale == gs && q.quantLf == ql && p == posExp &&
          e == (errExp != 0)
      | _, _, _, _, _ => false
  | _ => false

def checkC (args : List String) : Bool :=
  match args with
  | hex :: cfS :: bxS :: bbS :: xfS :: bfS :: posS :: errS :: [] =>
      match parseBytes hex, cfS.toNat?, bxS.toNat?, bbS.toNat?,
            xfS.toNat?, bfS.toNat?, posS.toNat?, errS.toNat? with
      | some b, some cf, some bx, some bb, some xf, some bf, some posExp,
        some errExp =>
          let (c, p, e) := lfChanCorrReadC b 0 false
          c.colourFactor == cf && c.baseCorrXBits == bx &&
          c.baseCorrBBits == bb && c.xFactorLf == xf &&
          c.bFactorLf == bf && p == posExp && e == (errExp != 0)
      | _, _, _, _, _, _, _, _ => false
  | _ => false

def checkH (args : List String) : Bool :=
  match args with
  | hex :: statusS :: metaHex :: mapHex :: [] =>
      match parseBytes hex, statusS.toNat?, parseBytes metaHex,
            parseBytes mapHex with
      | some sb, some status, some metaB, some mapB =>
          match hfBlockCtxRead sb 0 with
          | none => status != 0
          | some (ctx, p) =>
              if status != 0 then false
              else if metaB.data.size != 284 then false
              else
                let bitsRead := decU64At metaB 0
                let nlf0 := decU32At metaB 8
                let nlf1 := decU32At metaB 12
                let nlf2 := decU32At metaB 16
                let nqf := decU32At metaB 20
                let nc := decU32At metaB 24
                let lfOk := (List.range 3).all fun c =>
                  let row := ctx.lfThresholds.getD c []
                  (List.range 16).all fun i =>
                    let off := 28 + (c * 16 + i) * 4
                    row.getD i 0 == decI32At metaB off
                let qfOk := (List.range 16).all fun i =>
                  let off := 220 + i * 4
                  ctx.qfThresholds.getD i 0 == decU32At metaB off
                let mapActual := mapB.data.toList.map (fun v => v.toNat)
                bitsRead == p && ctx.nlf == [nlf0, nlf1, nlf2] &&
                ctx.nqf == nqf && ctx.numBlockClusters == nc &&
                lfOk && qfOk && ctx.map == mapActual
      | _, _, _, _ => false
  | _ => false

def checkP (args : List String) : Bool :=
  match args with
  | hex :: presetsS :: ncS :: usedS :: statusS :: bitsS :: rest =>
      match parseBytes hex, presetsS.toNat?, ncS.toNat?, usedS.toNat?,
            statusS.toNat?, bitsS.toNat? with
      | some sb, some presets, some nc, some _used, some status, some bitsExp =>
          match hfPassRead sb 0 presets nc with
          | none => status != 0
          | some (hp, p) =>
              if status != 0 then false
              else if rest.length < 12 then false
              else
                match parseNumList rest with
                | none => false
                | some nums =>
                    if nums.length < 12 then false
                    else
                      let numDist := nums.getD 0 0
                      let numClusters := nums.getD 1 0
                      let usePrefix := nums.getD 2 0
                      let lz77 := nums.getD 3 0
                      let minSym := nums.getD 4 0
                      let minLen := nums.getD 5 0
                      let splitExp := nums.getD 6 0
                      let split := nums.getD 7 0
                      let msb := nums.getD 8 0
                      let lsb := nums.getD 9 0
                      let cluster0 := nums.getD 10 0
                      let nact := nums.getD 11 0
                      if nums.length != 12 + 8 * nact then false
                      else
                        match hp.dist with
                        | none => false
                        | some hdr =>
                            let cfg := hdr.configs.getD 0
                              { splitExponent := 0, split := 0,
                                msbInToken := 0, lsbInToken := 0 }
                            let metaOk :=
                              p == bitsExp && hdr.numDist == numDist &&
                              hdr.numClusters == numClusters &&
                              hdr.usePrefix == (usePrefix != 0) &&
                              hdr.lz77Enabled == (lz77 != 0) &&
                              hdr.minSymbol == minSym &&
                              hdr.minLength == minLen &&
                              cfg.splitExponent == splitExp &&
                              cfg.split == split && cfg.msbInToken == msb &&
                              cfg.lsbInToken == lsb &&
                              hdr.clusters.getD 0 0 == cluster0
                            let ordersOk := hp.orders.length == nact &&
                              (List.range nact).all fun i =>
                                let base := 12 + 8 * i
                                let idx := nums.getD base 0
                                let c := nums.getD (base + 1) 0
                                let size := nums.getD (base + 2) 0
                                let hash := nums.getD (base + 3) 0
                                let x0 := nums.getD (base + 4) 0
                                let y0 := nums.getD (base + 5) 0
                                let xl := nums.getD (base + 6) 0
                                let yl := nums.getD (base + 7) 0
                                match hp.orders.getD i (0, 0, []) with
                                | (midx, mc, ord) =>
                                    midx == idx && mc == c && ord.length == size &&
                                    orderHash ord == hash &&
                                    ord.getD 0 (0, 0) == (x0, y0) &&
                                    ord.getD (size - 1) (0, 0) == (xl, yl)
                            metaOk && ordersOk
      | _, _, _, _, _, _ => false
  | _ => false

def checkM (args : List String) : Bool :=
  match args with
  | hex :: nlfS :: lfidxS :: lfwS :: lfhS :: up0S :: up1S :: up2S ::
      statusS :: tail =>
      match parseBytes hex, nlfS.toNat?, lfidxS.toNat?, lfwS.toNat?,
            lfhS.toNat?, up0S.toNat?, up1S.toNat?, up2S.toNat?,
            statusS.toNat? with
      | some sb, some nlf, some lfidx, some lfw, some lfh, some up0, some up1,
        some up2, some status =>
          match hfMetaRead none nlf lfidx lfw lfh [up0, up1, up2] sb 0 with
          | none => status != 0
          | some (hmInfo, p) =>
              if status != 0 then false
              else
                match tail with
                | [bitsS, metaHex] =>
                    match bitsS.toNat?, parseBytes metaHex with
                    | some bitsExp, some mb =>
                        if mb.data.size < 24 then false else
                        let bitsRead := decU64At mb 0
                        let cflW := decU32At mb 8
                        let cflH := decU32At mb 12
                        let bw := decU32At mb 16
                        let bh := decU32At mb 20
                        let expectedSize := 24 + 4 * cflW * cflH * 2 + 8 * bw * bh
                        if mb.data.size != expectedSize then false else
                        let xyN := cflW * cflH
                        let xStart := 24
                        let bStart := xStart + 4 * xyN
                        let blkStart := bStart + 4 * xyN
                        let xOk := (List.range xyN).all fun i =>
                          hmInfo.xFromY.getD i 0 == decI32At mb (xStart + 4 * i)
                        let bOk := (List.range xyN).all fun i =>
                          hmInfo.bFromY.getD i 0 == decI32At mb (bStart + 4 * i)
                        let blkOk := (List.range (bw * bh)).all fun i =>
                          let off := blkStart + 8 * i
                          let ds := decU32At mb off
                          let hmVal := decI32At mb (off + 4)
                          match hmInfo.blockInfo.getD i (0, 0) with
                          | (mds, mhm) => mds == ds && mhm == hmVal
                        p == bitsExp && bitsRead == bitsExp && cflW == hmInfo.cflW &&
                        cflH == hmInfo.cflH && bw == hmInfo.bw && bh == hmInfo.bh &&
                        xOk && bOk && blkOk
                    | _, _ => false
                | _ => false
      | _, _, _, _, _, _, _, _, _ => false
  | _ => false

def parseDqParams3 (mb : Bytes) (off : Nat) : Option (List DqParams × Nat) :=
  let rec go : Nat → Nat → List DqParams → Option (List DqParams × Nat)
    | 0, o, acc => some (acc.reverse, o)
    | k + 1, o, acc =>
        if o + 4 > mb.data.size then none else
        let n := decU32At mb o
        let start := o + 4
        if start + 4 * n > mb.data.size then none else
        let vals := (List.range n).map fun i => decU32At mb (start + 4 * i)
        go k (start + 4 * n) ({ n := n, v := vals } :: acc)
  go 3 off []

def parseDqMeta (mb : Bytes) : Option (List DqEncoding) :=
  let rec goSlots : Nat → Nat → List DqEncoding → Option (List DqEncoding × Nat)
    | 0, o, acc => some (acc.reverse, o)
    | k + 1, o, acc =>
        if o + 4 > mb.data.size then none else
        let mode := decU32At mb o
        match parseDqParams3 mb (o + 4) with
        | none => none
        | some (dct, o1) =>
            match parseDqParams3 mb o1 with
            | none => none
            | some (dct4, o2) =>
                if o2 + 28 * 4 > mb.data.size then none else
                let fixedVals := (List.range 27).map fun i => decU32At mb (o2 + 4 * i)
                let fixedRows := (List.range 3).map fun c =>
                  (List.range 9).map fun i => fixedVals.getD (c * 9 + i) 0
                let denom := decU32At mb (o2 + 27 * 4)
                let rec parseRaw : Nat → Nat → List (List Int) → Option (List (List Int) × Nat)
                  | 0, o, acc => some (acc.reverse, o)
                  | k + 1, o, acc =>
                      if o + 4 > mb.data.size then none else
                      let n := decU32At mb o
                      let start := o + 4
                      if start + 4 * n > mb.data.size then none else
                      let vals := (List.range n).map fun i => decI32At mb (start + 4 * i)
                      parseRaw k (start + 4 * n) (vals :: acc)
                match parseRaw 3 (o2 + 28 * 4) [] with
                | none => none
                | some (rawRows, o3) =>
                    goSlots k o3
                      ({ mode := mode, dct := dct, dct4x4 := dct4,
                         fixed := fixedRows, denominator := denom,
                         raw := rawRows } :: acc)
  match goSlots 17 0 [] with
  | none => none
  | some (encs, o) => if o == mb.data.size then some encs else none

def checkD (args : List String) : Bool :=
  match args with
  | hex :: statusS :: bitsS :: metaHex :: [] =>
      match parseBytes hex, statusS.toNat?, parseBytes metaHex with
      | some sb, some status, some mb =>
          match dequantMatricesRead none 1 sb 0 with
          | none => status != 0
          | some (encs, p) =>
              if status != 0 then false
              else
                match bitsS.toNat?, parseDqMeta mb with
                | some bitsExp, some expected =>
                    p == bitsExp && encs == expected
                | _, _ => false
      | _, _, _ => false
  | _ => false

def scaleFirstNat (xs : List Nat) : List Nat :=
  match xs with
  | [] => []
  | v0 :: rest => mul64F32Bits (f16ToF32Bits v0) :: rest.map f16ToF32Bits

def parseIntList (xs : List String) : Option (List Int) :=
  xs.mapM (·.toInt?)

def mkDqEnc (mode : Nat) (fixed : List (List Nat)) (dct dct4 : List Nat) :
    Exr.JxlVarDct.DqEncoding :=
  { mode := mode,
    dct := (List.range 3).map fun _ => { n := dct.length, v := dct },
    dct4x4 := (List.range 3).map fun _ => { n := dct4.length, v := dct4 },
    fixed := fixed, denominator := 0 }

def checkX (args : List String) : Bool :=
  match args with
  | tag :: p1S :: p2S :: nfS :: rest =>
      match p1S.toNat?, p2S.toNat?, nfS.toNat? with
      | some p1, some p2, some nf =>
          match parseNumList (rest.take nf), rest.drop nf with
          | some fvals, size :: entries =>
              let reject := size == "-" && entries.isEmpty
              match (if reject then some 0 else size.toNat?),
                  (if reject then some [] else parseNumList entries) with
              | some sz, some es =>
                  let f32s := fvals.map f16ToF32Bits
                  let scaled := fvals.map fun u => mul64F32Bits (f16ToF32Bits u)
                  let scaleFirst (xs : List Nat) : List Nat :=
                    match xs with
                    | [] => []
                    | v0 :: r => mul64F32Bits (f16ToF32Bits v0) :: r.map f16ToF32Bits
                  let encOpt : Option Exr.JxlVarDct.DqEncoding :=
                    if tag == "0" then some (dqDefault 0)
                    else if tag == "1" then some (mkDqEnc 1 (List.replicate 3 scaled) [] [])
                    else if tag == "2" then some (mkDqEnc 2 (List.replicate 3 scaled) [] [])
                    else if tag == "3" then
                      some (mkDqEnc 3 (List.replicate 3 (f32s.take 2)) (scaleFirst (fvals.drop 2)) [])
                    else if tag == "4" then
                      some (mkDqEnc 4 (List.replicate 3 (f32s.take 1)) (scaleFirst (fvals.drop 1)) [])
                    else if tag == "5" then
                      let fv9 : List Float32 := (fvals.take 9).map (fun u => Float32.ofBits (UInt32.ofNat (f16ToF32Bits u)))
                      let fv9 := fv9.mapIdx fun i v =>
                        if i < 6 then Float32.ofBits (UInt32.ofNat (mul64F32Bits (Float32.toBits v).toNat))
                        else v
                      some (mkDqEnc 5 (List.replicate 3 (fv9.map fun v => (Float32.toBits v).toNat))
                        (scaleFirst (fvals.drop 9 |>.take p1))
                        (scaleFirst (fvals.drop (9 + p1) |>.take p2)))
                    else none
                  let tr := if tag == "1" || tag == "0" then 0
                    else if tag == "2" || tag == "3" then 2
                    else if tag == "4" then 12 else 10
                  let matOpt := encOpt.bind fun enc => Exr.JxlFrame.ensureChannel enc tr 0
                  if reject then encOpt.isSome && matOpt.isNone else
                  let mat := matOpt.getD []
                  let trb := transposeBits 8 8 mat
                  let expected := mat ++ trb
                  sz == 64 && es.length == 128 && (es.zip expected).all (fun pr => pr.1 == pr.2)
              | _, _ => false
          | _, _ => false
      | _, _, _ => false
  | _ => false

def checkY (args : List String) : Bool :=
  match args with
  | den :: nraw :: rest =>
      match den.toNat?, nraw.toNat? with
      | some d, some nr =>
          match parseIntList (rest.take nr), rest.drop nr with
          | some raw, size :: entries =>
              match size.toNat?, parseNumList entries, mode7MatrixBits raw d with
              | some sz, some es, some mat =>
                  let tr := transposeBits 8 8 mat
                  sz == 64 && es.length == 128 && (es.zip (mat ++ tr)).all (fun pr => pr.1 == pr.2)
              | _, _, _ => false
          | _, _ => false
      | _, _ => false
  | _ => false

def checkB (args : List String) : Bool :=
  match args with
  | [pStr, vStr] =>
      match pStr.toNat?, vStr.toNat? with
      | some p, some v => hfPresetBits p == v
      | _, _ => false
  | _ => false

def checkK (args : List String) : Bool :=
  match parseNumList args with
  | some xs => xs == (coeffFreqContext ++ coeffNumNonzeroContext)
  | none => false

def checkM2 (args : List String) : Bool :=
  match args with
  | hex :: nlfS :: lfidxS :: lfwS :: lfhS :: up0S :: up1S :: up2S ::
      qmulS :: gscaleS :: sh0 :: sh1 :: sh2 :: sh3 :: sh4 :: sh5 :: sh6 :: sh7 ::
      statusS :: tail =>
      match parseBytes hex, nlfS.toNat?, lfidxS.toNat?, lfwS.toNat?, lfhS.toNat?,
            up0S.toNat?, up1S.toNat?, up2S.toNat?, qmulS.toNat?, gscaleS.toNat?,
            sh0.toNat?, sh1.toNat?, sh2.toNat?, sh3.toNat?, sh4.toNat?,
            sh5.toNat?, sh6.toNat?, sh7.toNat?, statusS.toNat? with
      | some sb, some nlf, some lfidx, some lfw, some lfh, some up0, some up1,
        some up2, some qmul, some gscale, some s0, some s1, some s2, some s3,
        some s4, some s5, some s6, some s7, some status =>
          let epf : Exr.JxlVarDct.EpfParams :=
            { enabled := true, quantMulBits := qmul,
              sharpLutBits := [s0, s1, s2, s3, s4, s5, s6, s7] }
          match hfMetaRead none nlf lfidx lfw lfh [up0, up1, up2] sb 0
              (epf := some epf) (globalScale := gscale) with
          | none => status != 0
          | some (hmInfo, p) =>
              if status != 0 then false
              else
                match tail with
                | [bitsS, metaHex] =>
                    match bitsS.toNat?, parseBytes metaHex with
                    | some bitsExp, some mb =>
                        if mb.data.size < 24 then false else
                        let bitsRead := decU64At mb 0
                        let cflW := decU32At mb 8
                        let cflH := decU32At mb 12
                        let bw := decU32At mb 16
                        let bh := decU32At mb 20
                        let expectedSize := 24 + 4 * cflW * cflH * 2 + 8 * bw * bh +
                          4 * bw * bh
                        if mb.data.size != expectedSize then false else
                        let xyN := cflW * cflH
                        let xStart := 24
                        let bStart := xStart + 4 * xyN
                        let blkStart := bStart + 4 * xyN
                        let sigStart := blkStart + 8 * bw * bh
                        let xOk := (List.range xyN).all fun i =>
                          hmInfo.xFromY.getD i 0 == decI32At mb (xStart + 4 * i)
                        let bOk := (List.range xyN).all fun i =>
                          hmInfo.bFromY.getD i 0 == decI32At mb (bStart + 4 * i)
                        let blkOk := (List.range (bw * bh)).all fun i =>
                          let off := blkStart + 8 * i
                          let ds := decU32At mb off
                          let hmVal := decI32At mb (off + 4)
                          match hmInfo.blockInfo.getD i (0, 0) with
                          | (mds, mhm) => mds == ds && mhm == hmVal
                        let sigOk := (List.range (bw * bh)).all fun i =>
                          hmInfo.sigma.getD i 0 == decU32At mb (sigStart + 4 * i)
                        p == bitsExp && bitsRead == bitsExp && cflW == hmInfo.cflW &&
                        cflH == hmInfo.cflH && bw == hmInfo.bw && bh == hmInfo.bh &&
                        xOk && bOk && blkOk && sigOk
                    | _, _ => false
                | _ => false
      | _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _ => false
  | _ => false

def checkN (args : List String) : Bool :=
  match parseNumList args with
  | some [nzi, fi, prev, ctx] => coeffContext nzi fi prev == ctx
  | _ => false

def checkU (args : List String) : Bool :=
  match args with
  | [uStr, aStr, bStr] =>
      match uStr.toNat?, aStr.toInt?, bStr.toInt? with
      | some u, some a, some b => Exr.JxlMaTree.unpackSigned u == a && a == b
      | _, _, _ => false
  | _ => false

def checkA (args : List String) : Bool :=
  match args with
  | [aStr, vStr, rStr] =>
      match aStr.toInt?, vStr.toInt?, rStr.toInt? with
      | some a, some v, some r => coeffAdd a v == r
      | _, _, _ => false
  | _ => false

def checkZ (args : List String) : Bool :=
  match args with
  | hex :: statusS :: bitsS :: maskS :: dctS :: shiftS :: discS :: rest =>
      match parseBytes hex, statusS.toNat?, bitsS.toNat?, maskS.toNat?,
          dctS.toNat?, shiftS.toNat?, discS.toNat?, parseIntList rest with
      | some sb, some status, some bits, some mask, some dctSel, some shift,
          some discard, some vals =>
          match hfPassRead sb 0 1 1 with
          | none => status != 0
          | some (hp, p1) =>
              if status != 0 then false
              else
                match hp.dist with
                | none => false
                | some d =>
                    let initArr : Array (Array (List (Nat × Nat))) :=
                      Array.replicate 13 #[[], [], []]
                    let ordArr := hp.orders.foldl (fun acc (e : Nat × Nat × List (Nat × Nat)) =>
                        acc.set! e.1 ((acc.getD e.1 #[]).set! e.2.1 e.2.2)) initArr
                    let pass : Exr.JxlHfCoeff.HfPassL :=
                      { order := ordArr, dist := d }
                    let prm : Exr.JxlHfCoeff.HfCoeffParams :=
                      { biW := 1, biH := 1, biOrigin := 0, biStride := 1,
                        outOrigin := 0, outStride := 64, coeffShift := shift,
                        discardMask := discard, numHfPresets := 1 }
                    let bc : Exr.JxlHfCoeff.HfBlockCtxL :=
                      { nlf := [0, 0, 0], lfThresholds := [], nqf := 0,
                        qfThresholds := [], map := List.replicate 39 0,
                        numBlockClusters := 1 }
                    let bi : Exr.JxlHfCoeff.HfBlockInfo :=
                      { dctSelect := dctSel, hfMul := 1, hfNonzeroMask := 0 }
                    let out0 : Array (Array Int) :=
                      #[Array.replicate 4096 0, Array.replicate 4096 0,
                        Array.replicate 4096 0]
                    match Exr.JxlHfCoeff.writeHfCoeff prm bc pass #[bi] none out0 sb p1 with
                    | none => false
                    | some (out, bis, _, _, pos) =>
                        let flat := out.foldl (fun acc (ch : Array Int) => acc ++ ch.toList) []
                        pos == bits && (bis.getD 0 bi).hfNonzeroMask == mask &&
                          flat == vals
      | _, _, _, _, _, _, _, _ => false
  | _ => false

def checkG (args : List String) : Bool :=
  match parseIntList (args.take 64), parseNumList (args.drop 64) with
  | some ins, some outs =>
      let block : Array Int := ins.toArray
      let expected := Exr.JxlDct.transformDct2 block 8
      args.length == 128 &&
        (expected.toList.zip outs).all (fun pr => f32OfSmallInt pr.1 == pr.2)
  | _, _ => false

def checkJ (args : List String) : Bool :=
  match parseIntList (args.take 64), parseNumList (args.drop 64) with
  | some ins, some outs =>
      let block : Array Int := (ins.map (· * 65536)).toArray
      let expected := Exr.JxlDct.transformHornuss block 8
      args.length == 128 &&
        (expected.toList.zip outs).all (fun pr =>
          (pr.1 : Rat) / 65536 == Exr.JxlDct.f32BitsToRat pr.2)
  | _, _ => false

def checkE (args : List String) : Bool :=
  match parseNumList args with
  | some [a, b, c, d, o0, o1, o2, o3] =>
      let (r0, r1, r2, r3) := Exr.JxlDct.dct4Inv
        (Float32.ofBits (UInt32.ofNat a)) (Float32.ofBits (UInt32.ofNat b))
        (Float32.ofBits (UInt32.ofNat c)) (Float32.ofBits (UInt32.ofNat d))
      (Float32.toBits r0).toNat == o0 && (Float32.toBits r1).toNat == o1 &&
        (Float32.toBits r2).toNat == o2 && (Float32.toBits r3).toNat == o3
  | _ => false

def checkS (args : List String) : Bool :=
  match parseNumList args with
  | some vals =>
      let ins := vals.take 16
      let outs := vals.drop 16
      let data : Array Float32 :=
        (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
      let expected := Exr.JxlDct.dct2d4Inv data 4
      vals.length == 32 &&
        (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
  | none => false

def checkL (args : List String) : Bool :=
  match parseNumList args with
  | some vals =>
      let ins := vals.take 32
      let outs := vals.drop 32
      let data : Array Float32 :=
        (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
      let expected := Exr.JxlDct.dct2d8x4Inv data 8
      vals.length == 64 &&
        (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
  | none => false

def checkR (args : List String) : Bool :=
  match args with
  | tStr :: rest =>
      match tStr.toNat?, parseNumList rest with
      | some t, some vals =>
          let ins := vals.take 64
          let outs := vals.drop 64
          let data : Array Float32 :=
            (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
          let expected := Exr.JxlDct.transformDct4x8 data 8 (t == 1)
          vals.length == 128 &&
            (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _ => false
  | _ => false

def checkV (args : List String) : Bool :=
  match args with
  | nStr :: rest =>
      match nStr.toNat?, parseNumList rest with
      | some n, some vals =>
          let ins := vals.take 64
          let outs := vals.drop 64
          let data : Array Float32 :=
            (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
          let expected := Exr.JxlDct.transformAfv data 8 n
          vals.length == 128 &&
            (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _ => false
  | _ => false

def checkFull8 (args : List String) (lfOnly : Bool) : Bool :=
  match parseNumList args with
  | some vals =>
      let ins := vals.take 64
      let outs := vals.drop 64
      let data : Array Float32 :=
        (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
      let expected :=
        if lfOnly then Exr.JxlDct.dct2d8LfOnly data 8 else Exr.JxlDct.dct2d8Inv data 8
      vals.length == 128 &&
        (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
  | none => false

def check16 (args : List String) (lfOnly : Bool) : Bool :=
  match parseNumList args with
  | some vals =>
      let ins := vals.take 256
      let outs := vals.drop 256
      let data : Array Float32 :=
        (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
      let expected :=
        if lfOnly then Exr.JxlDct.idct2dLfOnly data 16 16 16
        else Exr.JxlDct.dct2dInv data 16 16 16
      vals.length == 512 &&
        (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
  | none => false

def check32 (args : List String) (lfOnly : Bool) : Bool :=
  match parseNumList args with
  | some vals =>
      let ins := vals.take 1024
      let outs := vals.drop 1024
      let data : Array Float32 :=
        (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
      let expected :=
        if lfOnly then Exr.JxlDct.idct2dLfOnly data 32 32 32
        else Exr.JxlDct.dct2dInv data 32 32 32
      vals.length == 2048 &&
        (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
  | none => false

def checkE2 (args : List String) : Bool :=
  match args with
  | stepS :: sigS :: rest =>
      match stepS.toNat?, sigS.toNat?, parseNumList rest with
      | some step, some sig, some vals =>
          let ins := vals.take 192
          let outs := vals.drop 192
          let inp : Exr.JxlEpf.FPlane :=
            { p := #[ (ins.take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                      ((ins.drop 64).take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                      ((ins.drop 128).take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray ],
              bias := 0 }
          let out0 : Exr.JxlEpf.FPlane :=
            { p := #[Array.replicate 64 0, Array.replicate 64 0, Array.replicate 64 0], bias := 0 }
          let epf : Exr.JxlEpf.EpfFilter :=
            { pass0SigmaScale := 0.9, pass2SigmaScale := 6.5, borderSadMul := 2.0 / 3.0,
              channelScale := #[40.0, 5.0, 3.5] }
          let res := Exr.JxlEpf.epfPassImpl inp out0 8 8 8 1
            #[Float32.ofBits (UInt32.ofNat sig)] epf step #[0] 0 0 8 0
          let flat := (res.p.getD 0 #[]) ++ (res.p.getD 1 #[]) ++ (res.p.getD 2 #[])
          vals.length == 384 &&
            (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _, _ => false
  | _ => false

def checkE3 (args : List String) : Bool :=
  match args with
  | itersS :: rcS :: sigS :: grayS :: rest =>
      match itersS.toNat?, rcS.toNat?, sigS.toNat?, grayS.toNat?, parseNumList rest with
      | some iters, some rc, some sig, some gray, some vals =>
          let ins := vals.take 192
          let outs := vals.drop 192
          let inp : Exr.JxlEpf.FPlane :=
            { p := #[ (ins.take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                      ((ins.drop 64).take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                      ((ins.drop 128).take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray ],
              bias := 0 }
          let epf : Exr.JxlEpf.EpfFilter :=
            { pass0SigmaScale := 0.9, pass2SigmaScale := 6.5, borderSadMul := 2.0 / 3.0,
              channelScale := #[40.0, 5.0, 3.5] }
          match Exr.JxlEpf.applyEpf inp gray 8 8 8 #[Float32.ofBits (UInt32.ofNat sig)] 1 epf
              true iters with
          | none => rc != 0
          | some res =>
              if rc != 0 then false
              else
                let flat := (res.p.getD 0 #[]) ++ (res.p.getD 1 #[]) ++ (res.p.getD 2 #[])
                vals.length == 384 &&
                  (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _, _, _, _ => false
  | _ => false

def u32ofInt (v : Int) : Nat := (v % 4294967296).toNat

def checkE4 (args : List String) : Bool :=
  match args with
  | trS :: hfS :: gsS :: qmS :: qbS :: qbnS :: wS :: hS :: rest =>
      match trS.toNat?, hfS.toNat?, gsS.toNat?, qmS.toNat?, qbS.toNat?,
            qbnS.toNat?, wS.toNat?, hS.toNat? with
      | some tr, some hf, some gs, some qm, some qb, some qbn, some w, some h =>
          let n := w * h
          match parseIntList (rest.take n), parseNumList (rest.drop n) with
          | some ins, some mbits =>
              let mat := (mbits.take n).map (fun u => Float32.ofBits (UInt32.ofNat u))
              let mtr := (mbits.drop n |>.take n).map (fun u => Float32.ofBits (UInt32.ofNat u))
              let outs := mbits.drop (2 * n)
              let sel := if trNeedTranspose tr == some true then mtr else mat
              let coeff0 : Array Nat := (ins.map u32ofInt).toArray
              let res := Exr.JxlDequant.dequantVarblock coeff0 (w) tr hf
                gs sel.toArray
                (Float32.ofBits (UInt32.ofNat qm)) (Float32.ofBits (UInt32.ofNat qb))
                (Float32.ofBits (UInt32.ofNat qbn))
              res.toList.length == n && (res.toList.zip outs).all (fun pr => pr.1 == pr.2)
          | _, _ => false
      | _, _, _, _, _, _, _, _ => false
  | _ => false

def parsePlanes (xs : List Nat) : Array (Array Float32) :=
  #[ (xs.take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
     ((xs.drop 64).take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
     ((xs.drop 128).take 64).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray ]

def checkE5 (args : List String) : Bool :=
  match args with
  | cfS :: bxS :: bbS :: xfS :: bfS :: rest =>
      match cfS.toNat?, bxS.toNat?, bbS.toNat?, xfS.toInt?, bfS.toInt?, parseNumList rest with
      | some cf, some bx, some bb, some xf, some bf, some vals =>
          let ins := vals.take 192
          let outs := vals.drop 192
          let res := Exr.JxlCfl.cflLf (parsePlanes ins) 8 8 8
            (Float32.ofBits (UInt32.ofNat bx)) (Float32.ofBits (UInt32.ofNat bb))
            xf bf cf
          let flat := (res.getD 0 #[]) ++ (res.getD 1 #[]) ++ (res.getD 2 #[])
          vals.length == 384 &&
            (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _, _, _, _, _ => false
  | _ => false

/-- `E7`: `cflHf` over groups wider than 64 columns and taller than 64 rows,
with a correlation-map stride above the tile count and a padded plane stride. -/
def checkE7 (args : List String) : Bool :=
  match args with
  | gwS :: ghS :: stS :: csS :: cfS :: bxS :: bbS :: skipS :: nmS :: rest =>
      match gwS.toNat?, ghS.toNat?, stS.toNat?, csS.toNat?, cfS.toNat?, bxS.toNat?,
            bbS.toNat?, skipS.toNat?, nmS.toNat? with
      | some gw, some gh, some st, some cs, some cf, some bx, some bb, some skip, some nm =>
          match parseIntList (rest.take (2 * nm)), parseNumList (rest.drop (2 * nm)) with
          | some maps, some vals =>
              let n := st * gh
              let plane (k : Nat) : Array Float32 :=
                ((vals.drop (k * n)).take n).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray
              let res := Exr.JxlCfl.cflHf #[plane 0, plane 1, plane 2] st gw gh
                (maps.take nm).toArray (maps.drop nm).toArray cs
                (Float32.ofBits (UInt32.ofNat bx)) (Float32.ofBits (UInt32.ofNat bb))
                cf (skip == 1)
              let outs := vals.drop (3 * n)
              let flat := (res.getD 0 #[]) ++ (res.getD 1 #[]) ++ (res.getD 2 #[])
              vals.length == 6 * n && outs.length == flat.size &&
                (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
          | _, _ => false
      | _, _, _, _, _, _, _, _, _ => false
  | _ => false

def checkE6 (args : List String) : Bool :=
  match args with
  | cfS :: bxS :: bbS :: xfS :: bfS :: skipS :: rest =>
      match cfS.toNat?, bxS.toNat?, bbS.toNat?, xfS.toInt?, bfS.toInt?, skipS.toNat?,
            parseNumList rest with
      | some cf, some bx, some bb, some xf, some bf, some skip, some vals =>
          let ins := vals.take 192
          let outs := vals.drop 192
          let res := Exr.JxlCfl.cflHf (parsePlanes ins) 8 8 8
            #[xf] #[bf] 1
            (Float32.ofBits (UInt32.ofNat bx)) (Float32.ofBits (UInt32.ofNat bb))
            cf (skip == 1)
          let flat := (res.getD 0 #[]) ++ (res.getD 1 #[]) ++ (res.getD 2 #[])
          vals.length == 384 &&
            (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _, _, _, _, _, _ => false
  | _ => false

def checkK2 (args : List String) : Bool :=
  match args with
  | gsS :: qlS :: mlfS :: exS :: rest =>
      match gsS.toNat?, qlS.toNat?, mlfS.toNat?, exS.toNat?, parseIntList (rest.take 64),
            parseNumList (rest.drop 64) with
      | some gs, some ql, some mlf, some ex, some ins, some outs =>
          let src : Array Int := ins.toArray
          let dst : Array Float32 := Array.replicate 64 0
          let res := Exr.JxlLossy.copyLfDequant dst 8 src 8 8 8 gs ql
            (Float32.ofBits (UInt32.ofNat mlf)) ex
          outs.length == 64 &&
            (res.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _, _, _, _, _ => false
  | _ => false

def checkL3 (args : List String) : Bool :=
  match args with
  | trS :: strideS :: lfStrideS :: lfXS :: lfYS :: ncS :: rest =>
      match trS.toNat?, strideS.toNat?, lfStrideS.toNat?, lfXS.toNat?, lfYS.toNat?,
            ncS.toNat? with
      | some tr, some stride, some lfStride, some lfX, some lfY, some nc =>
          match parseNumList (rest.take nc), parseNumList (rest.drop nc |>.take 256),
                parseNumList (rest.drop (nc + 256)) with
          | some cin, some lfin, some cout =>
              let coeff0 : Array Float32 :=
                (cin.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
              let lf : Array Float32 :=
                (lfin.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
              let res := Exr.JxlDctFwd.fillVarblockLf coeff0 stride tr lf lfStride lfX lfY
              cout.length == nc &&
                (List.range nc).all (fun i =>
                  (Float32.toBits (res.getD i 0)).toNat == cout.getD i 0)
          | _, _, _ => false
      | _, _, _, _, _, _ => false
  | _ => false

def genVbInput (tr : Nat) : Array Float32 :=
  let (bw, bh) := (trSelectSize tr).getD (1, 1)
  let w := bw * 8
  let h := bh * 8
  let stride := w + 5
  ((List.range (h * stride)).map (fun i =>
    let u0 := (i * 2654435761 + tr * 97) % 4294967296
    let u := 0x3e800000 + (u0 % 0x03000000)
    let u := if (i * 40503) % 2 == 1 then u + 0x80000000 else u
    Float32.ofBits (UInt32.ofNat u))).toArray

def hashVbRegion (b : Array Float32) (w h stride : Nat) : Nat :=
  (List.range h).foldl (fun hs y =>
    (List.range w).foldl (fun hs x =>
      (hs * 16777619 + (Float32.toBits (b.getD (y * stride + x) 0)).toNat) % 4294967296)
      hs) 2166136261

def checkH3 (args : List String) : Bool :=
  match parseNumList args with
  | some (tr :: w :: h :: stride :: hs :: samples) =>
      let b := genVbInput tr
      let res := Exr.JxlDct.transformVarblock b stride tr
      let expSamples := (List.range 6).map (fun k =>
        let idx := (k * (h * w)) / 6
        (Float32.toBits (res.getD ((idx / w) * stride + idx % w) 0)).toNat)
      hashVbRegion res w h stride == hs && expSamples == samples
  | _ => false

def checkS3 (args : List String) : Bool :=
  match args with
  | wS :: hS :: stS :: rcS :: m0 :: m1 :: m2 :: gsS :: qlS :: rest =>
      match wS.toNat?, hS.toNat?, stS.toNat?, rcS.toNat?, m0.toNat?, m1.toNat?,
            m2.toNat?, gsS.toNat?, qlS.toNat? with
      | some w, some h, some st, some rc, some ml0, some ml1, some ml2, some gs, some ql =>
          let np := st * h
          match parseNumList (rest.take (3 * np)), parseNumList (rest.drop (3 * np)) with
          | some ins, some outs =>
              let planes : Array (Array Float32) :=
                #[ ((ins.take np).map (fun u => Float32.ofBits (UInt32.ofNat u))).toArray,
                   ((ins.drop np).take np).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                   ((ins.drop (2 * np)).take np).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray ]
              let mLf : Array Float32 :=
                #[Float32.ofBits (UInt32.ofNat ml0), Float32.ofBits (UInt32.ofNat ml1),
                  Float32.ofBits (UInt32.ofNat ml2)]
              match Exr.JxlLossy.adaptiveLfSmoothing planes w h st mLf gs ql with
              | none => rc != 0
              | some res =>
                  if rc != 0 then false
                  else
                    let flat := (res.getD 0 #[]) ++ (res.getD 1 #[]) ++ (res.getD 2 #[])
                    outs.length == 3 * np &&
                      (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
          | _, _ => false
      | _, _, _, _, _, _, _, _, _ => false
  | _ => false

def checkH4 (args : List String) : Bool :=
  match parseNumList args with
  | some (tr :: w :: h :: stride :: hs :: samples) =>
      let b := genVbInput tr
      let res := Exr.JxlDct.transformVarblockLfOnly b stride tr
      let expSamples := (List.range 6).map (fun k =>
        let idx := (k * (h * w)) / 6
        (Float32.toBits (res.getD ((idx / w) * stride + idx % w) 0)).toNat)
      hashVbRegion res w h stride == hs && expSamples == samples
  | _ => false

def fbMix (i c k1 k2 : Nat) : Nat := ((i * k1 + c * k2) % 4294967296) % 0x03000000
def fbSign (i k : Nat) : Bool := (i * k) % 2 == 1
def fbPlaneBits (i c : Nat) : Nat :=
  let u := 0x3e800000 + fbMix i c 2654435761 97
  if fbSign i 40503 then u + 0x80000000 else u
def fbLfBits (i c : Nat) : Nat :=
  let u := 0x3e800000 + fbMix i c 2246822519 131
  if fbSign i 3266489917 then u + 0x80000000 else u
def fbMatBits (i c : Nat) : Nat :=
  let u := 0x3e800000 + fbMix i c 668265263 53
  if fbSign i 374761393 then u + 0x80000000 else u
def fbMatRBits (i c : Nat) : Nat :=
  let u := 0x3e800000 + fbMix i c 374761393 151
  if fbSign i 668265263 then u + 0x80000000 else u

def mkFBArrayNat (len : Nat) (f : Nat → Nat → Nat) (c : Nat) : Array Nat :=
  ((List.range len).map (fun i => f i c)).toArray

def mkFBArray (len : Nat) (f : Nat → Nat → Nat) (c : Nat) : Array Float32 :=
  ((List.range len).map (fun i => Float32.ofBits (UInt32.ofNat (f i c)))).toArray

def checkFB (args : List String) : Bool :=
  match args with
  | hs :: rest =>
      match hs.toNat?, parseNumList rest with
      | some h, some smp =>
          let BW := 2
          let BH := 2
          let PS := 20
          let CLEN := PS * BH * 8
          let coeff : Array (Array Nat) :=
            #[mkFBArrayNat CLEN fbPlaneBits 0, mkFBArrayNat CLEN fbPlaneBits 1,
              mkFBArrayNat CLEN fbPlaneBits 2]
          let lf : Array (Array Float32) :=
            #[mkFBArray (BW * BH) fbLfBits 0, mkFBArray (BW * BH) fbLfBits 1,
              mkFBArray (BW * BH) fbLfBits 2]
          let dm : Array (Array (Array Float32)) :=
            #[#[mkFBArray 64 fbMatBits 0, mkFBArray 64 fbMatBits 1, mkFBArray 64 fbMatBits 2]]
          let dmtr : Array (Array (Array Float32)) :=
            #[#[mkFBArray 64 fbMatRBits 0, mkFBArray 64 fbMatRBits 1, mkFBArray 64 fbMatRBits 2]]
          let blockInfo : Array Exr.JxlHfCoeff.HfBlockInfo :=
            #[{ dctSelect := 0, hfMul := 1, hfNonzeroMask := 7 },
              { dctSelect := 0, hfMul := 2, hfNonzeroMask := 0 },
              { dctSelect := 0, hfMul := 3, hfNonzeroMask := 1 },
              { dctSelect := 0, hfMul := 4, hfNonzeroMask := 3 }]
          let prm : Exr.JxlLossy.FinishBlocksInput :=
            { bw := BW, bh := BH, ps := PS, cflW := 1, cflH := 1,
              blockInfo := blockInfo, coeff := coeff, lf := lf,
              xFromY := #[3], bFromY := #[-2],
              baseCorrX := 0.5, baseCorrB := -0.25, colourFactor := 84,
              dmMatrix := dm, dmMatrixTr := dmtr,
              quantGlobalScale := 1000, quantLf := 3,
              qmScale := #[Float32.pow 0.8 1.0, 1.0, Float32.pow 0.8 0.0],
              quantBias := #[0.5, 0.75, 1.25], quantBiasNum := 0.125 }
          let res := Exr.JxlLossy.finishBlocks prm
          let hh := res.foldl (fun hs (ch : Array Nat) =>
            ch.foldl (fun hs (v : Nat) =>
              (hs * 16777619 + v) % 4294967296) hs)
            2166136261
          let expSamples := (List.range 8).map (fun k =>
            ((res.getD (k % 3) #[]).getD (k * (CLEN / 8)) 0))
          hh == h && expSamples == smp
      | _, _ => false
  | _ => false

def fbDs (i : Nat) : Nat := (i * 7) % 3
def fbMask (i : Nat) : Nat := (i * 5) % 8
def fbHm (i : Nat) : Int := ((i % 5 : Nat) : Int)
def fbSigBits (i : Nat) : Nat :=
  let u := 0x3e800000 + (((i * 2654435761 + 17) % 4294967296) % 0x03000000)
  if (i * 40503) % 2 == 1 then u + 0x80000000 else u
def fbXval (i : Nat) : Int := ((i % 7 : Nat) : Int) - 3

def checkMH (args : List String) : Bool :=
  match parseNumList args with
  | some vals =>
      let vBi : Array Exr.JxlHfCoeff.HfBlockInfo :=
        ((List.range 6).map fun i =>
          { dctSelect := fbDs (i + 10), hfMul := fbHm (i + 30),
            hfNonzeroMask := fbMask (i + 20) }).toArray
      let mBi : Array Exr.JxlHfCoeff.HfBlockInfo :=
        ((List.range 4).map fun i =>
          { dctSelect := fbDs (i + 40), hfMul := fbHm (i + 60),
            hfNonzeroMask := fbMask (i + 50) }).toArray
      let vSig : Array Float32 := Array.replicate 6 0
      let mSig : Array Float32 :=
        ((List.range 4).map fun i => Float32.ofBits (UInt32.ofNat (fbSigBits i))).toArray
      let vX : Array Int := #[0]
      let vB : Array Int := #[0]
      let mX : Array Int := #[fbXval 0]
      let mB : Array Int := #[fbXval 3]
      let (rBi, rSig, rX, rB) := Exr.JxlLossy.mergeHfMeta 3 2 1 1 vBi vSig vX vB
        2 2 1 1 mBi mSig mX mB 1 0
      let flat : List Nat :=
        (rBi.toList.flatMap fun bi =>
          [bi.dctSelect, bi.hfNonzeroMask, (bi.hfMul % 4294967296).toNat]) ++
        (rSig.toList.map fun f => (Float32.toBits f).toNat) ++
        (rX.toList.map fun v => (v % 4294967296).toNat) ++
        (rB.toList.map fun v => (v % 4294967296).toNat)
      flat == vals
  | none => false

def checkRF (args : List String) : Bool :=
  match args with
  | hex :: stS :: bitsS :: m0 :: m1 :: m2 :: gsS :: qlS :: rest =>
      match parseBytes hex, stS.toNat?, bitsS.toNat?, m0.toNat?, m1.toNat?, m2.toNat?,
            gsS.toNat?, qlS.toNat? with
      | some sb, some st, some bits, some ml0, some ml1, some ml2, some gs, some ql =>
          match parseNumList (rest.take 192), parseIntList (rest.drop 192) with
          | some lfOut, some lfqOut =>
              let lf0 : Array (Array Float32) :=
                #[Array.replicate 64 0, Array.replicate 64 0, Array.replicate 64 0]
              let lfq0 : Array (Array Int) :=
                #[Array.replicate 64 0, Array.replicate 64 0, Array.replicate 64 0]
              let mLf : Array Float32 :=
                #[Float32.ofBits (UInt32.ofNat ml0), Float32.ofBits (UInt32.ofNat ml1),
                  Float32.ofBits (UInt32.ofNat ml2)]
              match Exr.JxlLossy.readLf none 0 8 8 0 0 8 gs ql mLf lf0 lfq0 sb 0 with
              | none => st != 0
              | some (lf, lfq, pos) =>
                  if st != 0 then false
                  else
                    let flatLf := ((lf.getD 0 #[]) ++ (lf.getD 1 #[]) ++ (lf.getD 2 #[])).toList.map
                      (fun v => (Float32.toBits v).toNat)
                    let flatLfq := ((lfq.getD 0 #[]) ++ (lfq.getD 1 #[]) ++ (lfq.getD 2 #[])).toList
                    pos == bits && flatLf == lfOut && flatLfq == lfqOut
          | _, _ => false
      | _, _, _, _, _, _, _, _ => false
  | _ => false

def checkWO (args : List String) : Bool :=
  match args with
  | chS :: wS :: hS :: stS :: psS :: itS :: rest =>
      match chS.toNat?, wS.toNat?, hS.toNat?, stS.toNat?, psS.toNat?, itS.toNat? with
      | some ch, some w, some h, some st, some ps, some it =>
          match parseNumList rest with
          | some vals =>
              let uo := vals.take 9
              let ub := (vals.drop 9).take 3
              let coeffBits := (vals.drop 12).take (3 * ps * h)
              let outs := vals.drop (12 + 3 * ps * h)
              let coeff : Array (Array Float32) :=
                #[ (coeffBits.take (ps*h)).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                   ((coeffBits.drop (ps*h)).take (ps*h)).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
                   ((coeffBits.drop (2*ps*h)).take (ps*h)).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray ]
              let oinv : Array Float32 := (uo.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
              let obias : Array Float32 := (ub.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
              let res := Exr.JxlLossy.writeOutput coeff w h ps st ch
                (Float32.ofBits (UInt32.ofNat it)) oinv obias
              res.toList.length == st * h &&
                (res.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
          | none => false
      | _, _, _, _, _, _ => false
  | _ => false

def checkCO (args : List String) : Bool :=
  match args with
  | hex :: stS :: chS :: _bits :: _err :: [] =>
      match parseBytes hex, stS.toNat?, chS.toNat? with
      | some sb, some st, some ch =>
          match Exr.JxlLossy.readColourC sb 0 false with
          | .ok (chans, _) => st == 0 && chans == ch
          | .unsupported => st != 0
          | .corrupt => false
      | _, _, _ => false
  | _ => false

def checkIH (args : List String) : Bool :=
  match args with
  | hex :: stS :: wS :: hS :: chS :: bitsS :: tail =>
      match parseBytes hex, stS.toNat?, wS.toNat?, hS.toNat?, chS.toNat?, bitsS.toNat? with
      | some sb, some st, some _w, some _h, some ch, some bits =>
          match Exr.JxlLossy.readLossyImageHeader sb 0 with
          | .ok (info, pos) =>
              if st != 0 then false
              else
                match tail with
                | [itS, o0, o1, o2, o3, o4, o5, o6, o7, o8, b0, b1, b2, q0, q1, q2, qn] =>
                    match itS.toNat?, o0.toNat?, o1.toNat?, o2.toNat?, o3.toNat?,
                          o4.toNat?, o5.toNat?, o6.toNat?, o7.toNat?, o8.toNat?,
                          b0.toNat?, b1.toNat?, b2.toNat?, q0.toNat?, q1.toNat?,
                          q2.toNat?, qn.toNat? with
                    | some it, some v0, some v1, some v2, some v3, some v4, some v5,
                      some v6, some v7, some v8, some wb0, some wb1, some wb2,
                      some qb0, some qb1, some qb2, some qbn =>
                        pos == bits && info.channels == ch &&
                        info.intensityTargetBits == it &&
                        info.opsinInvBits == [v0, v1, v2, v3, v4, v5, v6, v7, v8] &&
                        info.opsinBiasBits == [wb0, wb1, wb2] &&
                        info.quantBiasBits == [qb0, qb1, qb2] &&
                        info.quantBiasNumBits == qbn
                    | _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _, _ => false
                | _ => false
          | .unsupported => st != 0
          | .corrupt => false
      | _, _, _, _, _, _ => false
  | _ => false

def checkFH (args : List String) : Bool :=
  match args with
  | hex :: stS :: bitsS :: xqS :: bqS :: npS :: skipS :: gabS :: rest =>
      match parseBytes hex, stS.toNat?, bitsS.toNat?, xqS.toNat?, bqS.toNat?, npS.toNat?,
            skipS.toNat?, gabS.toNat? with
      | some sb, some st, some bits, some xq, some bq, some np, some skip, some gabEn =>
          match Exr.JxlLossy.readLossyImageHeader sb 0 with
          | .ok (_, posImg) =>
              match Exr.JxlToc.zeroPadToByte sb posImg with
              | some posPad =>
                  match Exr.JxlLossy.readLossyFrameHeader sb posPad with
                  | .ok (fh, pos) =>
                      if st != 0 then false
                      else
                        match parseNumList rest with
                        | some vals =>
                            let gw := vals.take 6
                            let epfEn := vals.drop 6 |>.take 1
                            let iters := vals.drop 7 |>.take 1
                            let sharp := vals.drop 8 |>.take 8
                            let chan := vals.drop 16 |>.take 3
                            let q4 := vals.drop 19 |>.take 4
                            let shifts := vals.drop 23 |>.take 16
                            pos == bits && fh.xQmScale == xq && fh.bQmScale == bq &&
                            fh.numPasses == np && fh.skipSmoothing == (skip == 1) &&
                            fh.gab.enabled == (gabEn == 1) && fh.gab.weights == gw &&
                            fh.epf.enabled == (epfEn.getD 0 0 == 1) &&
                            fh.epf.iters == iters.getD 0 0 &&
                            fh.epf.sharpLutBits == sharp &&
                            fh.epf.channelScaleBits == chan &&
                            [fh.epf.quantMulBits, fh.epf.pass0Bits, fh.epf.pass2Bits,
                              fh.epf.borderBits] == q4 &&
                            (List.range 16).all (fun i => fh.shift.getD i 0 == shifts.getD i 0)
                        | none => false
                  | _ => st != 0
              | none => false
          | _ => st != 0
      | _, _, _, _, _, _, _, _ => false
  | _ => false

def checkGA (args : List String) : Bool :=
  match args with
  | wS :: hS :: stS :: nchS :: rcS :: rest =>
      match wS.toNat?, hS.toNat?, stS.toNat?, nchS.toNat?, rcS.toNat?, parseNumList rest with
      | some w, some h, some st, some nch, some rc, some vals =>
          let wb := vals.take 6
          let ins := vals.drop 6 |>.take (nch * st * h)
          let outs := vals.drop (6 + nch * st * h)
          let plane : Array (Array Float32) :=
            ((List.range nch).map fun c =>
              ((List.range (st * h)).map fun i =>
                Float32.ofBits (UInt32.ofNat (ins.getD (c * st * h + i) 0))).toArray).toArray
          let weights : Array (Array Float32) :=
            #[(wb.take 2).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
              ((wb.drop 2).take 2).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray,
              ((wb.drop 4).take 2).map (fun u => Float32.ofBits (UInt32.ofNat u)) |>.toArray ]
          let res := Exr.JxlGabor.applyGabor plane nch w h st weights
          let flat := (res.getD 0 #[]) ++ (res.getD 1 #[]) ++ (res.getD 2 #[])
          rc == 0 && outs.length == 3 * st * h &&
            (flat.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
      | _, _, _, _, _, _ => false
  | _ => false

def checkPX (args : List String) : Bool :=
  match args with
  | hex :: stS :: wS :: hS :: chS :: tail =>
      match parseBytes hex, stS.toNat?, wS.toNat?, hS.toNat?, chS.toNat? with
      | some sb, some st, some w, some h, some ch =>
          match Exr.JxlFrame.decodeFrame sb w h ch (ch * w) with
          | none => st != 0
          | some pixels =>
              if st != 0 then false
              else
                match tail with
                | [hsS, s0, s1, s2, s3, s4, s5] =>
                    let hs := pixels.foldl (fun acc (v : Float32) =>
                      (acc * 16777619 + (Float32.toBits v).toNat) % 4294967296)
                      2166136261
                    let expSamples := (List.range 6).map fun k =>
                      (Float32.toBits (pixels.getD ((k * (w * h * ch)) / 6) 0)).toNat
                    hs == hsS.toNat?.getD 0 &&
                      expSamples == [s0, s1, s2, s3, s4, s5].map (fun v => v.toNat?.getD 0)
                | _ => false
      | _, _, _, _, _ => false
  | _ => false

def check64 (args : List String) (lfOnly : Bool) : Bool :=
  match parseNumList args with
  | some vals =>
      let ins := vals.take 4096
      let outs := vals.drop 4096
      let data : Array Float32 :=
        (ins.map fun u => Float32.ofBits (UInt32.ofNat u)).toArray
      let expected :=
        if lfOnly then Exr.JxlDct.idct2dLfOnly data 64 64 64
        else Exr.JxlDct.dct2dInv data 64 64 64
      vals.length == 8192 &&
        (expected.toList.zip outs).all (fun pr => (Float32.toBits pr.1).toNat == pr.2)
  | none => false

def checkZ2 (args : List String) : Bool :=
  match args with
  | hex :: statusS :: bitsS :: hsS :: m0 :: m1 :: m2 :: m3 :: rest =>
      match parseBytes hex, statusS.toNat?, bitsS.toNat?, hsS.toNat? with
      | some sb, some status, some bits, some hs =>
          match hfPassRead sb 0 1 3 with
          | none => status != 0
          | some (hp, p1) =>
              if status != 0 then false
              else
                match hp.dist with
                | none => false
                | some d =>
                    let initArr : Array (Array (List (Nat × Nat))) :=
                      Array.replicate 13 #[[], [], []]
                    let ordArr := hp.orders.foldl (fun acc (e : Nat × Nat × List (Nat × Nat)) =>
                        acc.set! e.1 ((acc.getD e.1 #[]).set! e.2.1 e.2.2)) initArr
                    let pass : Exr.JxlHfCoeff.HfPassL := { order := ordArr, dist := d }
                    let prm : Exr.JxlHfCoeff.HfCoeffParams :=
                      { biW := 2, biH := 2, biOrigin := 0, biStride := 2,
                        outOrigin := 0, outStride := 16, coeffShift := 0,
                        discardMask := 0, numHfPresets := 1 }
                    let bc : Exr.JxlHfCoeff.HfBlockCtxL :=
                      { nlf := [1, 1, 1], lfThresholds := [[0], [0], [0]], nqf := 1,
                        qfThresholds := [1], map := (List.range 512).map (fun i => i % 3),
                        numBlockClusters := 3 }
                    let ds := [0, 4, 3, 0]
                    let mk := [7, 3, 5, 1]
                    let blockInfo : Array Exr.JxlHfCoeff.HfBlockInfo :=
                      ((List.range 4).map fun i =>
                        { dctSelect := ds.getD i 0, hfMul := ((i + 1 : Nat) : Int),
                          hfNonzeroMask := mk.getD i 0 }).toArray
                    let lfq : Array (Array Int) :=
                      ((List.range 3).map fun c =>
                        ((List.range 64).map fun i =>
                          (((i * 37 + c * 11) % 21 : Nat) : Int) - 10).toArray).toArray
                    let out0 : Array (Array Int) :=
                      #[Array.replicate 256 0, Array.replicate 256 0, Array.replicate 256 0]
                    match Exr.JxlHfCoeff.writeHfCoeff prm bc pass blockInfo (some lfq) out0 sb p1 with
                    | none => false
                    | some (out, bis, _, _, pos) =>
                        let hs2 := out.foldl (fun acc (ch : Array Int) =>
                          ch.foldl (fun acc (v : Int) =>
                            (acc * 16777619 + (v % 4294967296).toNat) % 4294967296) acc)
                          2166136261
                        let expSamples := (List.range 6).map fun k =>
                          let idx := (k * 256) / 6
                          ((out.getD (k % 3) #[]).getD idx 0 % 4294967296).toNat
                        pos == bits && hs2 == hs &&
                          bis.toList.map (fun x => x.hfNonzeroMask) == [m0, m1, m2, m3].map (fun v => v.toNat?.getD 0) &&
                          expSamples == rest.map (fun v => v.toNat?.getD 0)
      | _, _, _, _ => false
  | _ => false

def checkZ3 (args : List String) : Bool :=
  match args with
  | hex :: statusS :: bitsS :: hsS :: maskS :: rest =>
      match parseBytes hex, statusS.toNat?, bitsS.toNat?, hsS.toNat?, maskS.toNat? with
      | some sb, some status, some bits, some hs, some mask =>
          match hfPassRead sb 0 1 1 with
          | none => status != 0
          | some (hp, p1) =>
              if status != 0 then false
              else
                match hp.dist with
                | none => false
                | some d =>
                    let initArr : Array (Array (List (Nat × Nat))) :=
                      Array.replicate 13 #[[], [], []]
                    let ordArr := hp.orders.foldl (fun acc (e : Nat × Nat × List (Nat × Nat)) =>
                        acc.set! e.1 ((acc.getD e.1 #[]).set! e.2.1 e.2.2)) initArr
                    let pass : Exr.JxlHfCoeff.HfPassL := { order := ordArr, dist := d }
                    let prm : Exr.JxlHfCoeff.HfCoeffParams :=
                      { biW := 1, biH := 1, biOrigin := 0, biStride := 1,
                        outOrigin := 0, outStride := 64, coeffShift := 0,
                        discardMask := 0, numHfPresets := 1 }
                    let bc : Exr.JxlHfCoeff.HfBlockCtxL :=
                      { nlf := [0, 0, 0], lfThresholds := [], nqf := 0,
                        qfThresholds := [], map := List.replicate 39 0,
                        numBlockClusters := 1 }
                    let bi : Exr.JxlHfCoeff.HfBlockInfo :=
                      { dctSelect := 0, hfMul := 1, hfNonzeroMask := 0 }
                    let out0 : Array (Array Int) :=
                      #[Array.replicate 4096 0, Array.replicate 4096 0,
                        Array.replicate 4096 0]
                    match Exr.JxlHfCoeff.writeHfCoeff prm bc pass #[bi] none out0 sb p1 with
                    | none => false
                    | some (out, bis, _, _, pos) =>
                        let hs2 := out.foldl (fun acc (ch : Array Int) =>
                          ch.foldl (fun acc (v : Int) =>
                            (acc * 16777619 + (v % 4294967296).toNat) % 4294967296) acc)
                          2166136261
                        let expSamples := (List.range 4).map fun k =>
                          let idx := (k * 4096) / 4
                          ((out.getD (k % 3) #[]).getD idx 0 % 4294967296).toNat
                        pos == bits && hs2 == hs && (bis.getD 0 bi).hfNonzeroMask == mask &&
                          expSamples == rest.map (fun v => v.toNat?.getD 0)
      | _, _, _, _, _ => false
  | _ => false

def checkZ4 (args : List String) : Bool :=
  match args with
  | hex :: statusS :: bitsS :: hsS :: maskS :: rest =>
      match parseBytes hex, statusS.toNat?, bitsS.toNat?, hsS.toNat?, maskS.toNat? with
      | some sb, some status, some bits, some hs, some mask =>
          match hfPassRead sb 0 1 1 with
          | none => status != 0
          | some (hp, p1) =>
              if status != 0 then false
              else
                match hp.dist with
                | none => false
                | some d =>
                    let initArr : Array (Array (List (Nat × Nat))) :=
                      Array.replicate 13 #[[], [], []]
                    let ordArr := hp.orders.foldl (fun acc (e : Nat × Nat × List (Nat × Nat)) =>
                        acc.set! e.1 ((acc.getD e.1 #[]).set! e.2.1 e.2.2)) initArr
                    let pass : Exr.JxlHfCoeff.HfPassL := { order := ordArr, dist := d }
                    let prm : Exr.JxlHfCoeff.HfCoeffParams :=
                      { biW := 1, biH := 1, biOrigin := 0, biStride := 1,
                        outOrigin := 0, outStride := 64, coeffShift := 0,
                        discardMask := 0, numHfPresets := 1 }
                    let bc : Exr.JxlHfCoeff.HfBlockCtxL :=
                      { nlf := [0, 0, 0], lfThresholds := [], nqf := 0,
                        qfThresholds := [], map := List.replicate 39 0,
                        numBlockClusters := 1 }
                    let bi : Exr.JxlHfCoeff.HfBlockInfo :=
                      { dctSelect := 0, hfMul := 1, hfNonzeroMask := 0 }
                    let out0 : Array (Array Int) :=
                      #[Array.replicate 4096 0, Array.replicate 4096 0,
                        Array.replicate 4096 0]
                    match Exr.JxlHfCoeff.writeHfCoeff prm bc pass #[bi] none out0 sb p1 with
                    | none => false
                    | some (out, bis, _, _, pos) =>
                        let hs2 := out.foldl (fun acc (ch : Array Int) =>
                          ch.foldl (fun acc (v : Int) =>
                            (acc * 16777619 + (v % 4294967296).toNat) % 4294967296) acc)
                          2166136261
                        let expSamples := (List.range 4).map fun k =>
                          let idx := (k * 4096) / 4
                          ((out.getD (k % 3) #[]).getD idx 0 % 4294967296).toNat
                        pos == bits && hs2 == hs && (bis.getD 0 bi).hfNonzeroMask == mask &&
                          expSamples == rest.map (fun v => v.toNat?.getD 0)
      | _, _, _, _, _ => false
  | _ => false

def genDctInput (n : Nat) : Array Float32 :=
  ((List.range (n * n)).map (fun i =>
    let u := 0x3e800000 + ((i * 2654435761) % 4294967296) % 0x04000000
    let u := if (i * 40503) % 2 == 1 then u + 0x80000000 else u
    Float32.ofBits (UInt32.ofNat u))).toArray

def hashArr (a : Array Float32) : Nat :=
  a.foldl (fun hs (v : Float32) =>
    (hs * 16777619 + (Float32.toBits v).toNat) % 4294967296) 2166136261

def checkBigDct (args : List String) (n : Nat) (lfOnly : Bool) : Bool :=
  match args with
  | hsS :: rest =>
      match hsS.toNat?, parseNumList rest with
      | some hs, some samples =>
          let data := genDctInput n
          let expected :=
            if lfOnly then Exr.JxlDct.idct2dLfOnly data n n n
            else Exr.JxlDct.dct2dInv data n n n
          let expSamples := (List.range 6).map fun k =>
            let idx := (k * (n * n)) / 6
            (Float32.toBits (expected.getD idx 0)).toNat
          hashArr expected == hs && expSamples == samples
      | _, _ => false
  | _ => false

def checkLine (line : String) : Bool :=
  match fields line with
  | "T" :: args => checkT args
  | "O" :: args => checkO args
  | "Q" :: args => checkQ args
  | "C" :: args => checkC args
  | "H" :: args => checkH args
  | "P" :: args => checkP args
  | "M" :: args => checkM args
  | "M2" :: args => checkM2 args
  | "D" :: args => checkD args
  | "X" :: args => checkX args
  | "Y" :: args => checkY args
  | "B" :: args => checkB args
  | "K" :: args => checkK args
  | "K2" :: args => checkK2 args
  | "L3" :: args => checkL3 args
  | "H3" :: args => checkH3 args
  | "H4" :: args => checkH4 args
  | "S3" :: args => checkS3 args
  | "FB" :: args => checkFB args
  | "MH" :: args => checkMH args
  | "RF" :: args => checkRF args
  | "WO" :: args => checkWO args
  | "CO" :: args => checkCO args
  | "IH" :: args => checkIH args
  | "FH" :: args => checkFH args
  | "GA" :: args => checkGA args
  | "PX" :: args => checkPX args
  | "N" :: args => checkN args
  | "U" :: args => checkU args
  | "A" :: args => checkA args
  | "Z" :: args => checkZ args
  | "Z2" :: args => checkZ2 args
  | "Z3" :: args => checkZ3 args
  | "Z4" :: args => checkZ4 args
  | "Z5" :: args => checkZ4 args
  | "G" :: args => checkG args
  | "J" :: args => checkJ args
  | "E" :: args => checkE args
  | "S" :: args => checkS args
  | "L" :: args => checkL args
  | "R" :: args => checkR args
  | "V" :: args => checkV args
  | "F" :: args => checkFull8 args false
  | "I" :: args => checkFull8 args true
  | "F16" :: args => check16 args false
  | "I16" :: args => check16 args true
  | "E2" :: args => checkE2 args
  | "E3" :: args => checkE3 args
  | "E4" :: args => checkE4 args
  | "E5" :: args => checkE5 args
  | "E6" :: args => checkE6 args
  | "E7" :: args => checkE7 args
  | "F32" :: args => check32 args false
  | "I32" :: args => check32 args true
  | "F64" :: args => check64 args false
  | "I64" :: args => check64 args true
  | "F128" :: args => checkBigDct args 128 false
  | "I128" :: args => checkBigDct args 128 true
  | "F256" :: args => checkBigDct args 256 false
  | "I256" :: args => checkBigDct args 256 true
  | _ => false

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/jxl_vardct_vectors.txt"
  let content ← IO.FS.readFile path
  let ls := content.splitOn "\n" |>.filter (· != "")
  let mut bad := 0
  let mut idx := 0
  for line in ls do
    idx := idx + 1
    if !checkLine line then
      bad := bad + 1
      if bad ≤ 8 then IO.println s!"bad line {idx}: {line.take 180}"
  -- Reference the proved theorems so the gate imports and audits them.
  have _ := trSelectSize_none_of_ge
  have _ := trMatrixDims_pos
  have _ := trNeedTranspose_dct8
  have _ := f16ToF32Bits_one
  have _ := lfChanCorrReadC_default
  have _ := defaultBlockCtxMap_length
  have _ := hfBlockCtxRead_default
  have _ := Exr.JxlVarDct.mul64F32Bits_zero
  have _ := Exr.JxlVarDct.dqDefault_modes
  have _ := Exr.JxlVarDct.f32InvPow2_one
  have _ := Exr.JxlVarDct.mode1MatrixBits_length
  have _ := Exr.JxlVarDct.transposeIndex_lt
  have _ := Exr.JxlVarDct.transposeIndex_involutive
  have _ := Exr.JxlVarDct.mode2LayoutBits_length
  have _ := Exr.JxlVarDct.f32OfSmallInt_one
  have _ := Exr.JxlVarDct.f32OfSmallInt_neg_one
  have _ := Exr.JxlVarDct.mode7MatrixBits
  have _ := Exr.JxlVarDct.hfCoeffPrologue_bounds
  have _ := Exr.JxlVarDct.coeffContext_le
  have _ := Exr.JxlVarDct.coeffContext_lt_458_of_nzi_le_31
  have _ := Exr.JxlVarDct.coeffContext_62_62_1
  have _ := Exr.JxlVarDct.unpackSigned_even
  have _ := Exr.JxlVarDct.unpackSigned_odd
  have _ := Exr.JxlVarDct.unpackSigned_eq_zero_iff
  have _ := Exr.JxlVarDct.unpackSigned_pos_iff
  have _ := Exr.JxlVarDct.wrapI32_range
  have _ := Exr.JxlVarDct.coeffAdd_assoc
  have _ := Exr.JxlVarDct.coeffAdd_comm
  IO.println s!"{ls.length} jxl vardct vectors checked, {bad} mismatches"
  if bad != 0 then throw (IO.userError "jxl vardct differential mismatch")
