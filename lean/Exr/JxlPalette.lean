/-
  TinyEXR - verified JPEG XL modular palette inverse transform for the
  non-weighted predictor path.

  Mirrors `delta_palette`, `implicit_colour` and `palette_inverse` (fast
  clamp path plus general path, including the self-correcting/weighted
  predictor path) from `deps/nanojpxl/src/nanojpxl_modular.c`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlPredictor
import Exr.JxlWeighted

namespace Exr.JxlPalette

open Exr Exr.JxlPredictor Exr.JxlWeighted Exr.JxlModular

/-- Palette implicit-colour delta table (`delta_palette[72]`). -/
def deltaPalette : List Int :=
  [0, 4, 11, -13, -26, 0, -9, -27, -33, -16, -30, 12,
   29, -28, -27, -4, -57, -55, -35, -45, 41, 0, -24, -2,
   -5, 0, -30, -24, -36, -14, 17, -45, -22, -15, -47, -53,
   -8, -48, -57, -36, -38, -23, -39, -23, -25, -42, 24, -55,
   26, 44, -36, -25, -13, -27, -25, -48, -23, -35, -44, -42,
   -41, -20, 57, -31, -52, -46, 0, -32, -37, -35, -37, -37]

/-- Value of an index outside the stored palette table (`implicit_colour`). -/
def implicitColour (index : Int) (size depth : Nat) : Int :=
  let maxVal : Int := (2 ^ depth : Int) - 1
  if index < 0 then
    let diInt := (-(index + 1)) % 143
    let di := if diInt < 0 then (diInt + 143).toNat else diInt.toNat
    let v0 := deltaPalette.getD ((di + 1) / 2) 0
    let v := if di % 2 == 0 then -v0 else v0
    toI32 (v * (2 : Int) ^ (depth - 8))
  else
    let idx := index - (size : Int)
    if idx < 64 then
      toI32 (((idx % 4) * maxVal) / 4 + (2 : Int) ^ (depth - 3))
    else
      toI32 ((((idx - 64) % 5) * maxVal) / 4)

/-- Fast palette inverse path: `deltas == 0`, `predictor == 0`, and
    `tableWidth > 0`: clamp each index in the `width x height` window to
    `[0, tableWidth-1]`, leaving stride tails unchanged. -/
def paletteInverseFast (tableWidth width height stride : Nat)
    (table : List Int) (indices : List Int) : Option (List Int) := Id.run do
  if stride < width then return none
  if indices.length < height * stride then return none
  let last : Int := (tableWidth : Int) - 1
  let mut out := indices.toArray
  for y in [0:height] do
    for x in [0:width] do
      let posIdx := y * stride + x
      let i := out.getD posIdx 0
      let c := if i < 0 then 0 else if i > last then last else i
      out := out.set! posIdx (table.getD c.toNat 0)
  return some out.toList

/-- General palette inverse path for non-self-correcting predictors. -/
def paletteInverseGeneral (table : List Int) (size depth deltas predictor
    width height stride : Nat) (indices : List Int) : Option (List Int) := Id.run do
  if predictor == 6 then return none
  if stride < width then return none
  if indices.length < height * stride then return none
  let mut out := indices.toArray
  let mut ps := predReset width
  for y in [0:height] do
    for x in [0:width] do
      let posIdx := y * stride + x
      let i := out.getD posIdx 0
      let v0 :=
        if i ≥ 0 && i < (size : Int) then table.getD i.toNat 0
        else implicitColour i size depth
      let v :=
        if i < (deltas : Int) then
          toI32 (v0 + predictSample ps predictor 0)
        else v0
      out := out.set! posIdx v
      ps := predRecord ps v
  return some out.toList

/-- General palette inverse path for the self-correcting/weighted predictor
    (`predictor == 6`): uses `weightedReset`/`weightedPredict`/`weightedRecord`
    with the supplied weighted-predictor header. -/
def paletteInverseGeneralSC (wp : WpHeader) (table : List Int) (size depth
    deltas width height stride : Nat) (indices : List Int) :
    Option (List Int) := Id.run do
  if stride < width then return none
  if indices.length < height * stride then return none
  let mut out := indices.toArray
  let mut ws := weightedReset width wp
  for y in [0:height] do
    for x in [0:width] do
      let posIdx := y * stride + x
      let i := out.getD posIdx 0
      let v0 :=
        if i ≥ 0 && i < (size : Int) then table.getD i.toNat 0
        else implicitColour i size depth
      let v :=
        if i < (deltas : Int) then
          toI32 (v0 + weightedPredict ws 6)
        else v0
      out := out.set! posIdx v
      ws := weightedRecord ws v
  return some out.toList

/-- Dispatch matching `palette_inverse`: fast path when `deltas == 0`,
    `predictor == 0`, and `tableWidth > 0`; self-correcting path when
    `predictor == 6`; otherwise the non-weighted general path. -/
def paletteInverseWithWp (wp : WpHeader) (colours deltas predictor depth
    tableWidth width height stride : Nat) (table : List Int)
    (indices : List Int) : Option (List Int) :=
  if deltas == 0 && predictor == 0 && tableWidth > 0 then
    paletteInverseFast tableWidth width height stride table indices
  else if predictor == 6 then
    paletteInverseGeneralSC wp table (colours + deltas) depth deltas
      width height stride indices
  else
    paletteInverseGeneral table (colours + deltas) depth deltas predictor
      width height stride indices

/-- Backwards-compatible non-self-correcting palette dispatch (`predictor 6`
    returns `none`; use `paletteInverseWithWp` to supply the weighted
    predictor header). -/
def paletteInverse (colours deltas predictor depth tableWidth width height
    stride : Nat) (table : List Int) (indices : List Int) : Option (List Int) :=
  if deltas == 0 && predictor == 0 && tableWidth > 0 then
    paletteInverseFast tableWidth width height stride table indices
  else
    paletteInverseGeneral table (colours + deltas) depth deltas predictor
      width height stride indices

theorem deltaPalette_length : deltaPalette.length = 72 := rfl

theorem paletteInverseGeneralSC_height_zero (wp : WpHeader) (table : List Int)
    (size depth deltas width stride : Nat) (indices : List Int)
    (h : width ≤ stride) :
    paletteInverseGeneralSC wp table size depth deltas width 0 stride indices =
      some indices := by
  unfold paletteInverseGeneralSC
  simp [Nat.not_lt.mpr h]

end Exr.JxlPalette
