/-
  TinyEXR - verified JPEG XL modular stream setup and stream decode dispatch.

  Mirrors `nj_stream_setup` and `nj_decode_stream` from
  `deps/nanojpxl/src/nanojpxl_modular.c`: modular stream-header parsing,
  palette table channel insertion, optional global MA-tree selection, local
  MA-tree parsing after the header with the sample-dependent node limit, and
  global/local tree dispatch into `decodeChannels`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlPlain

namespace Exr.JxlStreamSetup

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlPredictor Exr.JxlWeighted
  Exr.JxlProps Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlChannel Exr.JxlRle
  Exr.JxlWpFast Exr.JxlDecodeChannels Exr.JxlPlain

/-- Palette table channel inserted by stream setup (`size = colours+deltas`,
    `w = stride = size`, `h = 1`, zeroed data of length `size` or 1). -/
def tableChannel (size : Nat) : Channel :=
  { data := Array.replicate (if size == 0 then 1 else size) 0,
    stride := size, w := size, h := 1 }

/-- Result of `nj_stream_setup`: ready header/channel stack plus optional
    local tree and bit position, or UNSUPPORTED/CORRUPT. -/
inductive SetupResult where
  | ok (h : ModHeader) (chans : Array Channel)
      (locTree : Option MaConfig) (pos : Nat)
  | unsupported
  | corrupt
  deriving Repr

/-- `nj_stream_setup`: parse the modular stream header, insert palette table
    channels, select a global tree or parse the local tree at the post-header
    bit position. -/
def streamSetup (global : Option MaConfig) (b : Bytes) (posStart : Nat)
    (chansIn : Array Channel) : SetupResult := Id.run do
  let (hr, p1) := readHeader b posStart
  match hr with
  | .unsupported => return .unsupported
  | .corrupt => return .corrupt
  | .ok h =>
      let mut chans := chansIn
      for t in h.transforms do
        let size := t.colours + t.deltas
        if size > 131072 then return .unsupported
        let tc := tableChannel size
        chans := Array.mk (tc :: chans.toList)
      if h.useGlobalTree then
        match global with
        | none => return .corrupt
        | some _ => return .ok h chans none p1
      else
        let samples := chans.foldl (fun acc c => acc + c.w * c.h) 0
        let limit := min (1024 + samples) (1 <<< 20)
        match maConfigReadFrom b p1 limit with
        | none => return .corrupt
        | some (loc, p2) => return .ok h chans (some loc) p2

/-- `nj_decode_stream`: dispatch into `decodeChannels` with the global tree or
    local tree selected by the stream header. -/
def decodeStream (global localTree : Option MaConfig) (h : ModHeader)
    (streamIdx : Nat) (b : Bytes) (pos : Nat) (chansIn : Array Channel) :
    Option (Array Channel × DecRuntime × Nat) :=
  if h.useGlobalTree then
    match global with
    | some g => decodeChannels g h.wp streamIdx b pos chansIn
    | none => none
  else
    match localTree with
    | some l => decodeChannels l h.wp streamIdx b pos chansIn
    | none => none

theorem tableChannel_w (size : Nat) : (tableChannel size).w = size := rfl

theorem tableChannel_h (size : Nat) : (tableChannel size).h = 1 := rfl

end Exr.JxlStreamSetup
