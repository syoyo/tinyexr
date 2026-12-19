/-
  TinyEXR - verified JPEG XL modular palette-transform chain inversion.

  Mirrors `nj_invert_transforms` in `deps/nanojpxl/src/nanojpxl_modular.c`:
  walks the header transform list in reverse order, checks the channel stack
  has both table and index channels, applies `palette_inverse` with the
  transform descriptor and weighted-predictor header, updates the index
  channel in place and returns the final channel copy.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlPalette
import Exr.JxlProps

namespace Exr.JxlTransforms

open Exr Exr.JxlModular Exr.JxlProps Exr.JxlPalette

private def defaultChannel : Channel :=
  { data := #[], stride := 0, w := 0, h := 0 }

private def defaultTransform : PaletteTransform :=
  { colours := 0, deltas := 0, predictor := 0 }

private def invertLoop (wp : WpHeader) (depth : Nat) (first : Nat) :
    List PaletteTransform → Array Channel →
      Option (Array Channel × Nat)
  | [], chans => some (chans, first)
  | p :: rest, chans =>
      if first + 1 >= chans.size then none
      else
        let tableCh := chans.getD first defaultChannel
        let indexCh := chans.getD (first + 1) defaultChannel
        match paletteInverseWithWp wp p.colours p.deltas p.predictor depth
            tableCh.w indexCh.w indexCh.h indexCh.stride
            tableCh.data.toList indexCh.data.toList with
        | none => none
        | some outData =>
            let chans1 := chans.set! (first + 1)
              { indexCh with data := Array.mk outData }
            invertLoop wp depth (first + 1) rest chans1

/-- `nj_invert_transforms`: apply palette transforms in reverse order to a
    channel stack, returning the updated stack and the output channel copy.
    `none` corresponds to CORRUPT (insufficient channels or invalid
    palette stride/length). -/
def invertTransforms (wp : WpHeader) (transforms : List PaletteTransform)
    (depth : Nat) (chansIn : Array Channel) :
    Option (Array Channel × Channel) :=
  match invertLoop wp depth 0 transforms.reverse chansIn with
  | none => none
  | some (chans, first) =>
      some (chans, chans.getD first defaultChannel)
theorem invertTransforms_empty (wp : WpHeader) (depth : Nat)
    (chans : Array Channel) :
    invertTransforms wp [] depth chans =
      some (chans, chans.getD 0 defaultChannel) := by
  simp [invertTransforms, invertLoop]

end Exr.JxlTransforms
