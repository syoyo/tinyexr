/-
  TinyEXR - verified JPEG XL inverse DCT/VarDCT transform models.

  Starts with the pure butterfly stage `idct2_in_place` and `transform_dct2`,
  which contain no multiplications and are therefore exact in binary32 for
  integer-valued inputs below 2^24.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlHfCoeff

namespace Exr.JxlDct

open Exr Exr.JxlVarDct

/-- `idct2_in_place`: one 2x2 butterfly stage over a strided block, with the
    scratch buffer flattened row-major (`scratch[y*size + x]`). -/
def idct2InPlace (block : Array Int) (stride size : Nat) : Array Int :=
  let num := size / 2
  let scratch := (List.range num).foldl (fun sc y =>
    (List.range num).foldl (fun sc x =>
      let c00 := block.getD (y * stride + x) 0
      let c01 := block.getD (y * stride + x + num) 0
      let c10 := block.getD ((y + num) * stride + x) 0
      let c11 := block.getD ((y + num) * stride + x + num) 0
      sc
        |>.set! ((2 * y) * size + 2 * x) (c00 + c01 + c10 + c11)
        |>.set! ((2 * y) * size + 2 * x + 1) (c00 + c01 - c10 - c11)
        |>.set! ((2 * y + 1) * size + 2 * x) (c00 - c01 + c10 - c11)
        |>.set! ((2 * y + 1) * size + 2 * x + 1) (c00 - c01 - c10 + c11)) sc)
    (Array.replicate (size * size) 0)
  (List.range size).foldl (fun blk y =>
    (List.range size).foldl (fun blk x =>
      blk.set! (y * stride + x) (scratch.getD (y * size + x) 0)) blk) block

/-- `transform_dct2`: three butterfly stages of sizes 2, 4 and 8. -/
def transformDct2 (block : Array Int) (stride : Nat) : Array Int :=
  idct2InPlace (idct2InPlace (idct2InPlace block stride 2) stride 4) stride 8

theorem foldl_size {α : Type} (f : Array α → Nat → Array α)
    (hf : ∀ a x, (f a x).size = a.size) :
    ∀ (l : List Nat) (a : Array α), (l.foldl f a).size = a.size
  | [], a => rfl
  | x :: xs, a => by
      rw [List.foldl_cons, foldl_size f hf xs (f a x), hf]

theorem idct2InPlace_size (block : Array Int) (stride size : Nat) :
    (idct2InPlace block stride size).size = block.size := by
  unfold idct2InPlace
  dsimp only
  rw [foldl_size _ (fun a x => by
    rw [foldl_size _ (fun a y => by
      repeat rw [Array.size_set!])])]

theorem transformDct2_size (block : Array Int) (stride : Nat) :
    (transformDct2 block stride).size = block.size := by
  unfold transformDct2
  rw [idct2InPlace_size, idct2InPlace_size, idct2InPlace_size]

/-- The 4×4 Hornuss residual step: replace `sc[0]` by the previous `sc[5]`,
    zero `sc[5]`, then add `sc[0] - (sum sc[1..15])/16` to every entry. -/
def hornussQuadrant (sc : Array Int) : Array Int :=
  let residual := (List.range 15).foldl (fun a i => a + sc.getD (i + 1) 0) 0
  let avg := sc.getD 0 0 - residual / 16
  let sc1 := sc.set! 0 (sc.getD 5 0) |>.set! 5 0
  (List.range 16).foldl (fun s i => s.set! i (s.getD i 0 + avg)) sc1

/-- The four gathered 4×4 Hornuss windows, computed from the same input
    block before any of them is written back. -/
def hornussWindows (b : Array Int) (stride : Nat) : List (Array Int) :=
  (List.range 2).flatMap fun y =>
    (List.range 2).map fun x =>
      hornussQuadrant ((List.range 4).foldl (fun sc iy =>
        (List.range 4).foldl (fun sc ix =>
          sc.set! (iy * 4 + ix) (b.getD ((y + iy * 2) * stride + (x + ix * 2)) 0)) sc)
        (Array.replicate 16 0))

/-- `transform_hornuss`: one butterfly stage, then gather/update all four
    4×4 quadrants and finally scatter them back. -/
def transformHornuss (block : Array Int) (stride : Nat) : Array Int :=
  let b0 := idct2InPlace block stride 2
  let wins := hornussWindows b0 stride
  (List.range 2).foldl (fun b y =>
    (List.range 2).foldl (fun b x =>
      let sc := wins.getD (y * 2 + x) (Array.replicate 16 0)
      (List.range 4).foldl (fun b iy =>
        (List.range 4).foldl (fun b ix =>
          b.set! ((y * 4 + iy) * stride + (x * 4 + ix)) (sc.getD (iy * 4 + ix) 0)) b) b) b) b0

theorem hornussQuadrant_size (sc : Array Int) : (hornussQuadrant sc).size = sc.size := by
  unfold hornussQuadrant
  rw [foldl_size _ (fun a x => by rw [Array.size_set!])]
  repeat rw [Array.size_set!]

theorem transformHornuss_size (block : Array Int) (stride : Nat) :
    (transformHornuss block stride).size = block.size := by
  unfold transformHornuss
  rw [foldl_size _ (fun a y => by
    rw [foldl_size _ (fun a x => by
      dsimp only
      rw [foldl_size _ (fun a iy => by
        rw [foldl_size _ (fun a ix => by rw [Array.size_set!])])])])]
  rw [idct2InPlace_size]

/-- Exact rational value of a binary32 bit pattern (used by the numeric
    oracle to compare C float outputs against exact integer-scaled models). -/
def f32BitsToRat (bits : Nat) : Rat :=
  let s : Nat := bits / 2 ^ 31
  let e : Nat := (bits / 2 ^ 23) % 2 ^ 8
  let m : Nat := bits % 2 ^ 23
  let v : Rat :=
    if e == 0 then (m : Rat) / (2 : Rat) ^ 149
    else if 150 ≤ e then ((2 ^ 23 + m : Nat) : Rat) * (2 : Rat) ^ (e - 150)
    else ((2 ^ 23 + m : Nat) : Rat) / (2 : Rat) ^ (150 - e)
  if s == 1 then -v else v

/-- Inverse 4-point DCT (`dct4(..., inverse = 1)`) in binary32. -/
def dct4Inv (x0 x1 x2 x3 : Float32) : Float32 × Float32 × Float32 × Float32 :=
  let sec0 : Float32 := 0.5411961
  let sec1 : Float32 := 1.306563
  let sqrt2 : Float32 := 1.4142135623730951
  let tmp0 := x1 * sqrt2
  let tmp1 := x1 + x3
  let out0 := (tmp0 + tmp1) * sec0
  let out1 := (tmp0 - tmp1) * sec1
  let sum02 := x0 + x2
  let sub02 := x0 - x2
  (sum02 + out0, sub02 + out1, sub02 - out1, sum02 - out0)

/-- Inverse 4-point 1D DCT in binary32 (`dct_1d(io, 4, scratch, 1)`). -/
def dct1d4Inv (io : Array Float32) : Array Float32 :=
  let (o0, o1, o2, o3) := dct4Inv (io.getD 0 0) (io.getD 1 0) (io.getD 2 0) (io.getD 3 0)
  #[o0, o1, o2, o3]

/-- Inverse `nj_dct_2d(data, stride, 4, 4, 1)`: row pass then column pass. -/
def dct2d4Inv (data0 : Array Float32) (stride : Nat) : Array Float32 :=
  let data1 := (List.range 4).foldl (fun d y =>
    let row := dct1d4Inv (((List.range 4).map fun x => d.getD (y * stride + x) 0).toArray)
    (List.range 4).foldl (fun d x => d.set! (y * stride + x) (row.getD x 0)) d) data0
  (List.range 4).foldl (fun d x =>
    let col := dct1d4Inv (((List.range 4).map fun y => d.getD (y * stride + x) 0).toArray)
    (List.range 4).foldl (fun d y => d.set! (y * stride + x) (col.getD y 0)) d) data1

/-- Inverse 8-point 1D DCT (`dct_1d(io, 8, scratch, 1)`) in binary32. -/
def dct1d8Inv (io : Array Float32) : Array Float32 :=
  let sqrt2 : Float32 := 1.4142135623730951
  let sec : Array Float32 := #[0.5097955791041592, 0.6013448869350453,
    0.8999762231364156, 2.5629154477415055]
  let in0 := #[io.getD 0 0, io.getD 2 0, io.getD 4 0, io.getD 6 0]
  let in1 := #[io.getD 1 0 * sqrt2, io.getD 3 0 + io.getD 1 0,
    io.getD 5 0 + io.getD 3 0, io.getD 7 0 + io.getD 5 0]
  let out0 := dct1d4Inv in0
  let out1 := dct1d4Inv in1
  (List.range 4).foldl (fun io i =>
    let r := out1.getD i 0 * sec.getD i 0
    (io.set! i (out0.getD i 0 + r)).set! (7 - i) (out0.getD i 0 - r)) io

/-- Inverse `nj_dct_2d(data, 8, 8, 4, 1)`: 4 rows of 8-point inverse DCT, then
    8 columns of 4-point inverse DCT. -/
def dct2d8x4Inv (data0 : Array Float32) (stride : Nat) : Array Float32 :=
  let data1 := (List.range 4).foldl (fun d y =>
    let row := dct1d8Inv (((List.range 8).map fun x => d.getD (y * stride + x) 0).toArray)
    (List.range 8).foldl (fun d x => d.set! (y * stride + x) (row.getD x 0)) d) data0
  (List.range 8).foldl (fun d x =>
    let col := dct1d4Inv (((List.range 4).map fun y => d.getD (y * stride + x) 0).toArray)
    (List.range 4).foldl (fun d y => d.set! (y * stride + x) (col.getD y 0)) d) data1

/-- `transform_dct4x8`: top-left butterfly, two 4×8 inverse-DCT halves, then
    scatter (optionally transposed). -/
def transformDct4x8 (b0 : Array Float32) (stride : Nat) (transposed : Bool) : Array Float32 :=
  let c0 := b0.getD 0 0
  let c1 := b0.getD stride 0
  let b1 := (b0.set! 0 (c0 + c1)).set! stride (c0 - c1)
  let scratch := (List.range 2).foldl (fun acc idx =>
    let sc := ((List.range 4).flatMap fun iy =>
      (List.range 8).map fun ix => b1.getD ((iy * 2 + idx) * stride + ix) 0).toArray
    acc ++ (dct2d8x4Inv sc 8)) #[]
  (List.range 8).foldl (fun b y =>
    (List.range 8).foldl (fun b x =>
      b.set! ((if transposed then x else y) * stride + (if transposed then y else x))
        (scratch.getD (y * 8 + x) 0)) b) b1

def afvBasis : Array (Array Float32) := #[
    #[0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25, 0.25],
    #[0.876902929799142, 0.2206518106944235, -0.10140050393753763, -0.1014005039375375, 0.2206518106944236, -0.10140050393753777, -0.10140050393753772, -0.10140050393753763, -0.10140050393753758, -0.10140050393753769, -0.1014005039375375, -0.10140050393753768, -0.10140050393753768, -0.10140050393753759, -0.10140050393753763, -0.10140050393753741],
    #[0.0, 0.0, 0.40670075830260755, 0.44444816619734445, 0.0, 0.0, 0.19574399372042936, 0.2929100136981264, -0.40670075830260716, -0.19574399372042872, 0.0, 0.11379074460448091, -0.44444816619734384, -0.29291001369812636, -0.1137907446044814, 0.0],
    #[0.0, 0.0, -0.21255748058288748, 0.3085497062849767, 0.0, 0.4706702258572536, -0.1621205195722993, 0.0, -0.21255748058287047, -0.16212051957228327, -0.47067022585725277, -0.1464291867126764, 0.3085497062849487, 0.0, -0.14642918671266536, 0.4251149611657548],
    #[0.0, -0.7071067811865474, 0.0, 0.0, 0.7071067811865476, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
    #[-0.4105377591765233, 0.6235485373547691, -0.06435071657946274, -0.06435071657946266, 0.6235485373547694, -0.06435071657946284, -0.0643507165794628, -0.06435071657946274, -0.06435071657946272, -0.06435071657946279, -0.06435071657946266, -0.06435071657946277, -0.06435071657946277, -0.06435071657946273, -0.06435071657946274, -0.0643507165794626],
    #[0.0, 0.0, -0.4517556589999482, 0.15854503551840063, 0.0, -0.04038515160822202, 0.0074182263792423875, 0.39351034269210167, -0.45175565899994635, 0.007418226379244351, 0.1107416575309343, 0.08298163094882051, 0.15854503551839705, 0.3935103426921022, 0.0829816309488214, -0.45175565899994796],
    #[0.0, 0.0, -0.304684750724869, 0.5112616136591823, 0.0, 0.0, -0.290480129728998, -0.06578701549142804, 0.304684750724884, 0.2904801297290076, 0.0, -0.23889773523344604, -0.5112616136592012, 0.06578701549142545, 0.23889773523345467, 0.0],
    #[0.0, 0.0, 0.3017929516615495, 0.25792362796341184, 0.0, 0.16272340142866204, 0.09520022653475037, 0.0, 0.3017929516615503, 0.09520022653475055, -0.16272340142866173, -0.35312385449816297, 0.25792362796341295, 0.0, -0.3531238544981624, -0.6035859033230976],
    #[0.0, 0.0, 0.40824829046386274, 0.0, 0.0, 0.0, 0.0, -0.4082482904638628, -0.4082482904638635, 0.0, 0.0, -0.40824829046386296, 0.0, 0.4082482904638634, 0.408248290463863, 0.0],
    #[0.0, 0.0, 0.1747866975480809, 0.0812611176717539, 0.0, 0.0, -0.3675398009862027, -0.307882213957909, -0.17478669754808135, 0.3675398009862011, 0.0, 0.4826689115059883, -0.08126111767175039, 0.30788221395790305, -0.48266891150598584, 0.0],
    #[0.0, 0.0, -0.21105601049335784, 0.18567180916109802, 0.0, 0.0, 0.49215859013738733, -0.38525013709251915, 0.21105601049335806, -0.49215859013738905, 0.0, 0.17419412659916217, -0.18567180916109904, 0.3852501370925211, -0.1741941265991621, 0.0],
    #[0.0, 0.0, -0.14266084808807264, -0.3416446842253372, 0.0, 0.7367497537172237, 0.24627107722075148, -0.08574019035519306, -0.14266084808807344, 0.24627107722075137, 0.14883399227113567, -0.04768680350229251, -0.3416446842253373, -0.08574019035519267, -0.047686803502292804, -0.14266084808807242],
    #[0.0, 0.0, -0.13813540350758585, 0.3302282550303788, 0.0, 0.08755115000587084, -0.07946706605909573, -0.4613374887461511, -0.13813540350758294, -0.07946706605910261, 0.49724647109535086, 0.12538059448563663, 0.3302282550303805, -0.4613374887461554, 0.12538059448564315, -0.13813540350758452],
    #[0.0, 0.0, -0.17437602599651067, 0.0702790691196284, 0.0, -0.2921026642334881, 0.3623817333531167, 0.0, -0.1743760259965108, 0.36238173335311646, 0.29210266423348785, -0.4326608024727445, 0.07027906911962818, 0.0, -0.4326608024727457, 0.34875205199302267],
    #[0.0, 0.0, 0.11354987314994337, -0.07417504595810355, 0.0, 0.19402893032594343, -0.435190496523228, 0.21918684838857466, 0.11354987314994257, -0.4351904965232251, 0.5550443808910661, -0.25468277124066463, -0.07417504595810233, 0.2191868483885728, -0.25468277124066413, 0.1135498731499429],
  ]

def transformAfv (b0 : Array Float32) (stride n : Nat) : Array Float32 :=
  let flipX := n % 2
  let flipY := n / 2
  let coeff := (List.range 15).foldl (fun acc i0 =>
    let i := i0 + 1
    let iy := i / 4
    let ix := i % 4
    acc.set! i (b0.getD ((2 * iy) * stride + 2 * ix) 0)) ((Array.replicate 16 0).set! 0
      ((b0.getD 0 0 + b0.getD 1 0 + b0.getD stride 0) * 4.0))
  let samples := (List.range 16).foldl (fun acc i =>
    (List.range 16).foldl (fun acc j =>
      acc.set! j (acc.getD j 0 + coeff.getD i 0 * (afvBasis.getD i #[]).getD j 0)) acc)
    (Array.replicate 16 0)
  let s44 := dct2d4Inv ((List.range 4).foldl (fun acc iy =>
    (List.range 4).foldl (fun acc ix =>
      if (ix ||| iy) == 0 then acc
      else acc.set! (ix * 4 + iy) (b0.getD ((2 * iy) * stride + 2 * ix + 1) 0)) acc)
    ((Array.replicate 16 0).set! 0 (b0.getD 0 0 - b0.getD 1 0 + b0.getD stride 0))) 4
  let s48 := dct2d8x4Inv ((List.range 4).foldl (fun acc iy =>
    (List.range 8).foldl (fun acc ix =>
      if (ix ||| iy) == 0 then acc
      else acc.set! (iy * 8 + ix) (b0.getD ((2 * iy + 1) * stride + ix) 0)) acc)
    ((Array.replicate 32 0).set! 0 (b0.getD 0 0 - b0.getD stride 0))) 8
  let b1 := (List.range 4).foldl (fun b iy =>
    (List.range 4).foldl (fun b ix =>
      let afvY := if flipY == 0 then iy else 3 - iy
      let afvX := if flipX == 0 then ix else 3 - ix
      b.set! ((flipY * 4 + iy) * stride + flipX * 4 + ix) (samples.getD (afvY * 4 + afvX) 0)) b) b0
  let b2 := (List.range 4).foldl (fun b iy =>
    (List.range 4).foldl (fun b ix =>
      b.set! ((flipY * 4 + iy) * stride + (1 - flipX) * 4 + ix) (s44.getD (iy * 4 + ix) 0)) b) b1
  (List.range 4).foldl (fun b iy =>
    (List.range 8).foldl (fun b ix =>
      b.set! (((1 - flipY) * 4 + iy) * stride + ix) (s48.getD (iy * 8 + ix) 0)) b) b2

/-- Inverse `nj_dct_2d(data, 8, 8, 8, 1)`: eight 8-point row passes then eight
    8-point column passes. -/
def dct2d8Inv (data0 : Array Float32) (stride : Nat) : Array Float32 :=
  let data1 := (List.range 8).foldl (fun d y =>
    let row := dct1d8Inv (((List.range 8).map fun x => d.getD (y * stride + x) 0).toArray)
    (List.range 8).foldl (fun d x => d.set! (y * stride + x) (row.getD x 0)) d) data0
  (List.range 8).foldl (fun d x =>
    let col := dct1d8Inv (((List.range 8).map fun y => d.getD (y * stride + x) 0).toArray)
    (List.range 8).foldl (fun d y => d.set! (y * stride + x) (col.getD y 0)) d) data1

/-- Inverse `nj_idct_2d_lf_only(data, 8, 8, 8)`: only the first row goes through
    the row pass, then every column. -/
def dct2d8LfOnly (data0 : Array Float32) (stride : Nat) : Array Float32 :=
  let data1 :=
    let row := dct1d8Inv (((List.range 8).map fun x => data0.getD (0 * stride + x) 0).toArray)
    (List.range 8).foldl (fun d x => d.set! x (row.getD x 0)) data0
  (List.range 8).foldl (fun d x =>
    let col := dct1d8Inv (((List.range 8).map fun y => d.getD (y * stride + x) 0).toArray)
    (List.range 8).foldl (fun d y => d.set! (y * stride + x) (col.getD y 0)) d) data1

def secHalfBig : List Float32 := [
  0.5024192861881557, 0.5224986149396889, 0.5669440348163577, 0.6468217833599901,
  0.7881546234512502, 1.060677685990347, 1.7224470982383342, 5.101148618689155,
  0.5006029982351963, 0.5054709598975436, 0.5154473099226246, 0.5310425910897841,
  0.5531038960344445, 0.5829349682061339, 0.6225041230356648, 0.6748083414550057,
  0.7445362710022984, 0.8393496454155268, 0.9725682378619608, 1.1694399334328847,
  1.4841646163141662, 2.057781009953411, 3.407608418468719, 10.190008123548033, 0.500150621,
  0.501358449, 0.50378871, 0.507471144, 0.51245147, 0.518792689, 0.526577294, 0.535909832,
  0.546920419, 0.559769809, 0.574655175, 0.591818511, 0.611557364, 0.634238958, 0.660319805,
  0.690372109, 0.725120544, 0.765494168, 0.812702119, 0.868344724, 0.934583604, 1.01440823,
  1.11207163, 1.23383272, 1.38929391, 1.59397233, 1.87467599, 2.28205013, 2.9246285,
  4.08461094, 6.79675055, 20.3738785, 0.50003767, 0.500339031, 0.500942707, 0.501850545,
  0.503065169, 0.504590452, 0.506430984, 0.508592427, 0.511081576, 0.5139063, 0.517075658,
  0.520599842, 0.524490535, 0.528760731, 0.533424914, 0.538499415, 0.544002235, 0.549953401,
  0.556374967, 0.563291669, 0.570730567, 0.578721881, 0.58729893, 0.596498787, 0.606362462,
  0.61693573, 0.628269434, 0.640420318, 0.65345192, 0.667435229, 0.682450116, 0.698586643,
  0.715946436, 0.73464483, 0.754812956, 0.776600659, 0.800179899, 0.825748801, 0.853536725,
  0.883810997, 0.916884422, 0.953125894, 0.99297297, 1.03694904, 1.08568501, 1.13994873,
  1.20068324, 1.26906121, 1.34655762, 1.43505514, 1.5369941, 1.65559649, 1.79520524,
  1.96181786, 2.16395783, 2.41416001, 2.73164511, 3.14746213, 3.71524262, 4.53629112,
  5.82768822, 8.15384865, 13.5842905, 40.7446899, 0.500009418, 0.500084698, 0.500235379,
  0.500461578, 0.500763357, 0.501141071, 0.501594901, 0.502125263, 0.502732575, 0.503417194,
  0.504179776, 0.505020797, 0.505940974, 0.506940961, 0.508021593, 0.509183705, 0.51042819,
  0.511756003, 0.513168216, 0.514665961, 0.516250491, 0.517922997, 0.519684911, 0.521537721,
  0.5234828, 0.525521934, 0.527656794, 0.529889226, 0.532221079, 0.534654438, 0.537191391,
  0.539834261, 0.542585313, 0.545447171, 0.548422396, 0.551513731, 0.554724157, 0.558056712,
  0.561514676, 0.565101326, 0.568820298, 0.572675407, 0.576670527, 0.580809832, 0.58509779,
  0.589538991, 0.594138265, 0.598900735, 0.603831887, 0.608937383, 0.614223182, 0.619695723,
  0.625361741, 0.631228209, 0.637302637, 0.643593013, 0.650107682, 0.656855524, 0.663845956,
  0.671088874, 0.678594947, 0.68637532, 0.694442034, 0.702807665, 0.711485744, 0.720490694,
  0.729837835, 0.739543557, 0.749625266, 0.760101736, 0.770992875, 0.782320261, 0.794106781,
  0.806377232, 0.819158077, 0.832477987, 0.846367836, 0.860860825, 0.875993133, 0.891803563,
  0.908334553, 0.925632, 0.943745911, 0.962730765, 0.982646167, 1.00355732, 1.02553546,
  1.04865944, 1.07301545, 1.09869921, 1.12581646, 1.15448427, 1.18483341, 1.21700943,
  1.25117552, 1.28751481, 1.32623386, 1.36756623, 1.41177726, 1.45916927, 1.51008904,
  1.56493533, 1.62416947, 1.6883285, 1.75804067, 1.83404565, 1.91722119, 2.00861621,
  2.10949445, 2.22139382, 2.34620261, 2.48626781, 2.64454198, 2.82479143, 3.03189945,
  3.27231169, 3.55471539, 3.8911078, 4.29853773, 4.80207586, 5.440166, 6.27490854, 7.41356659,
  9.05875111, 11.6446276, 16.300024, 27.1639786, 81.4878387,
]

/-- Inverse `dct_1d` for any size (binary32), mirroring the C recursion.
    `fuel` bounds the recursion depth (`9` covers n ≤ 4096). -/
def dct1dInvFuel (fuel : Nat) (n : Nat) (io : Array Float32) : Array Float32 :=
  match fuel with
  | 0 => io
  | f + 1 =>
    if n ≤ 1 then io
    else if n == 2 then #[io.getD 0 0 + io.getD 1 0, io.getD 0 0 - io.getD 1 0]
    else if n == 4 then dct1d4Inv io
    else if n == 8 then dct1d8Inv io
    else
      let half := n / 2
      let sec := secHalfBig.drop (half - 8)
      let in0 := ((List.range half).map fun i => io.getD (i * 2) 0).toArray
      let in1 := ((List.range half).map fun i => io.getD (i * 2 + 1) 0).toArray
      let in1 := (List.range (half - 1)).foldl (fun a k =>
        let i := k + 1
        a.set! (half - i) (a.getD (half - i) 0 + a.getD (half - i - 1) 0)) in1
      let in1 := in1.set! 0 (in1.getD 0 0 * 1.4142135623730951)
      let r0 := dct1dInvFuel f half in0
      let r1 := dct1dInvFuel f half in1
      let r1s := (List.range half).foldl (fun a i =>
        a.set! i (a.getD i 0 * sec.getD i 0)) r1
      (List.range half).foldl (fun a i =>
        (a.set! i (r0.getD i 0 + r1s.getD i 0)).set! (n - i - 1)
          (r0.getD i 0 - r1s.getD i 0)) io

def dct1dInv (n : Nat) (io : Array Float32) : Array Float32 := dct1dInvFuel 9 n io

/-- Inverse `dct_2d_rows` (binary32, `inverse = 1`, so `mul = 1`). -/
def dct2dRowsInv (data0 : Array Float32) (stride w h nzRows : Nat) : Array Float32 :=
  if w * h ≤ 1 then data0
  else if w == 2 && h == 1 then
    let v0 := data0.getD 0 0
    let v1 := data0.getD 1 0
    (data0.set! 0 (v0 + v1)).set! 1 (v0 - v1)
  else if w == 1 && h == 2 then
    let v0 := data0.getD 0 0
    let v1 := data0.getD stride 0
    (data0.set! 0 (v0 + v1)).set! stride (v0 - v1)
  else if w == 2 && h == 2 then
    let v00 := data0.getD 0 0
    let v01 := data0.getD 1 0
    let v10 := data0.getD stride 0
    let v11 := data0.getD (stride + 1) 0
    ((data0.set! 0 (v00 + v01 + v10 + v11)).set! 1 (v00 - v01 + v10 - v11)
      |>.set! stride (v00 + v01 - v10 - v11))
      |>.set! (stride + 1) (v00 - v01 - v10 + v11)
  else if h == 1 then
    let row := dct1dInv w ((List.range w).map fun x => data0.getD x 0).toArray
    (List.range w).foldl (fun d x => d.set! x (row.getD x 0)) data0
  else if w == 1 then
    let col := dct1dInv h ((List.range h).map fun y => data0.getD (y * stride) 0).toArray
    (List.range h).foldl (fun d y => d.set! (y * stride) (col.getD y 0)) data0
  else if h == 2 then
    let d1 := (List.range w).foldl (fun d x =>
      let v0 := d.getD x 0
      let v1 := d.getD (stride + x) 0
      (d.set! x (v0 + v1)).set! (stride + x) (v0 - v1)) data0
    let row0 := dct1dInv w ((List.range w).map fun x => d1.getD x 0).toArray
    let row1 := dct1dInv w ((List.range w).map fun x => d1.getD (stride + x) 0).toArray
    (List.range w).foldl (fun d x =>
      (d.set! x (row0.getD x 0)).set! (stride + x) (row1.getD x 0)) d1
  else
    let d1 := (List.range h).foldl (fun d y =>
      if y < nzRows then
        let row := dct1dInv w ((List.range w).map fun x => d.getD (y * stride + x) 0).toArray
        (List.range w).foldl (fun d x => d.set! (y * stride + x) (row.getD x 0)) d
      else d) data0
    (List.range w).foldl (fun d x =>
      let col := dct1dInv h ((List.range h).map fun y => d.getD (y * stride + x) 0).toArray
      (List.range h).foldl (fun d y => d.set! (y * stride + x) (col.getD y 0)) d) d1

def dct2dInv (data0 : Array Float32) (stride w h : Nat) : Array Float32 :=
  dct2dRowsInv data0 stride w h h

def idct2dLfOnly (data0 : Array Float32) (stride w h : Nat) : Array Float32 :=
  dct2dRowsInv data0 stride w h (h / 8)

/-- `idct2_in_place` over binary32 samples. -/
def idct2F32 (block : Array Float32) (stride size : Nat) : Array Float32 :=
  let num := size / 2
  let scratch := (List.range num).foldl (fun sc y =>
    (List.range num).foldl (fun sc x =>
      let c00 := block.getD (y * stride + x) 0
      let c01 := block.getD (y * stride + x + num) 0
      let c10 := block.getD ((y + num) * stride + x) 0
      let c11 := block.getD ((y + num) * stride + x + num) 0
      sc
        |>.set! ((2 * y) * size + 2 * x) (c00 + c01 + c10 + c11)
        |>.set! ((2 * y) * size + 2 * x + 1) (c00 + c01 - c10 - c11)
        |>.set! ((2 * y + 1) * size + 2 * x) (c00 - c01 + c10 - c11)
        |>.set! ((2 * y + 1) * size + 2 * x + 1) (c00 - c01 - c10 + c11)) sc)
    (Array.replicate (size * size) 0)
  (List.range size).foldl (fun b y =>
    (List.range size).foldl (fun b x =>
      b.set! (y * stride + x) (scratch.getD (y * size + x) 0)) b) block

def transformDct2F32 (b : Array Float32) (stride : Nat) : Array Float32 :=
  idct2F32 (idct2F32 (idct2F32 b stride 2) stride 4) stride 8

def hornussQuadrantF32 (sc : Array Float32) : Array Float32 :=
  let residual := (List.range 15).foldl (fun a i => a + sc.getD (i + 1) 0) 0
  let avg := sc.getD 0 0 - residual / 16.0
  let sc1 := sc.set! 0 (sc.getD 5 0) |>.set! 5 0
  (List.range 16).foldl (fun s i => s.set! i (s.getD i 0 + avg)) sc1

def transformHornussF32 (block : Array Float32) (stride : Nat) : Array Float32 :=
  let b0 := idct2F32 block stride 2
  let wins := (List.range 2).flatMap fun y =>
    (List.range 2).map fun x =>
      hornussQuadrantF32 ((List.range 4).foldl (fun sc iy =>
        (List.range 4).foldl (fun sc ix =>
          sc.set! (iy * 4 + ix) (b0.getD ((y + iy * 2) * stride + (x + ix * 2)) 0)) sc)
        (Array.replicate 16 0))
  (List.range 2).foldl (fun b y =>
    (List.range 2).foldl (fun b x =>
      let sc := wins.getD (y * 2 + x) (Array.replicate 16 0)
      (List.range 4).foldl (fun b iy =>
        (List.range 4).foldl (fun b ix =>
          b.set! ((y * 4 + iy) * stride + (x * 4 + ix)) (sc.getD (iy * 4 + ix) 0)) b) b) b) b0

def transformDct4F32 (block : Array Float32) (stride : Nat) : Array Float32 :=
  let b := idct2F32 block stride 2
  let scratch := (List.range 2).flatMap fun y =>
    (List.range 2).map fun x =>
      dct2d4Inv ((List.range 4).foldl (fun sc iy =>
        (List.range 4).foldl (fun sc ix =>
          sc.set! (ix * 4 + iy) (b.getD ((y + iy * 2) * stride + (x + ix * 2)) 0)) sc)
        (Array.replicate 16 0)) 4
  (List.range 2).foldl (fun b y =>
    (List.range 2).foldl (fun b x =>
      let sc := scratch.getD (y * 2 + x) (Array.replicate 16 0)
      (List.range 4).foldl (fun b iy =>
        (List.range 4).foldl (fun b ix =>
          b.set! ((y * 4 + iy) * stride + (x * 4 + ix)) (sc.getD (iy * 4 + ix) 0)) b) b) b) b

/-- `nj_transform_varblock`: dispatch on the transform type. -/
def transformVarblock (b : Array Float32) (stride tr : Nat) : Array Float32 :=
  match tr with
  | 1 => transformHornussF32 b stride
  | 2 => transformDct2F32 b stride
  | 3 => transformDct4F32 b stride
  | 12 => transformDct4x8 b stride false
  | 13 => transformDct4x8 b stride true
  | 14 => transformAfv b stride 0
  | 15 => transformAfv b stride 1
  | 16 => transformAfv b stride 2
  | 17 => transformAfv b stride 3
  | _ =>
      let (bw, bh) := (trSelectSize tr).getD (1, 1)
      dct2dInv b stride (bw * 8) (bh * 8)

/-- `nj_transform_varblock_lf_only`: small transforms go through the full
    dispatch, the larger plain DCTs use the LF-only shortcut. -/
def transformVarblockLfOnly (b : Array Float32) (stride tr : Nat) : Array Float32 :=
  match tr with
  | 0 | 1 | 2 | 3 | 12 | 13 | 14 | 15 | 16 | 17 => transformVarblock b stride tr
  | _ =>
      let (bw, bh) := (trSelectSize tr).getD (1, 1)
      idct2dLfOnly b stride (bw * 8) (bh * 8)

end Exr.JxlDct
