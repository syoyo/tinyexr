/-
  TinyEXR - verified JPEG XL modular plain-stream decode orchestration.

  Mirrors `nj_decode_plain` from
  `deps/nanojpxl/src/nanojpxl_modular.c`: channel-count/sample guards,
  modular stream-header parsing, global/local MA-tree selection, local tree
  header parsing with the `min(1024+samples, 2^20)` node limit, and channel
  payload decoding.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlDecodeChannels

namespace Exr.JxlPlain

open Exr Exr.JxlBits Exr.JxlEntropy Exr.JxlAns Exr.JxlStream Exr.JxlDecode
  Exr.JxlFullStream Exr.JxlModular Exr.JxlPredictor Exr.JxlWeighted
  Exr.JxlProps Exr.JxlMaTree Exr.JxlMaFlat Exr.JxlChannel Exr.JxlRle
  Exr.JxlWpFast Exr.JxlDecodeChannels

/-- Result of `nj_decode_plain`: OK with final channels, decoder state and
    bit position, or UNSUPPORTED/CORRUPT status. -/
inductive PlainResult where
  | ok (chans : Array Channel) (state : Nat) (pos : Nat)
  | unsupported
  | corrupt
  deriving Repr

/-- `nj_decode_plain`: decode a plain modular stream (no transforms), using
    `global` when the header requests a global tree or a local tree parsed
    from the stream otherwise. -/
def decodePlain (global : Option MaConfig) (streamIdx : Nat)
    (chansIn : Array Channel) (b : Bytes) (posStart : Nat) :
    PlainResult := Id.run do
  if chansIn.size > 5 then return .unsupported
  let samples := chansIn.foldl (fun acc c => acc + c.w * c.h) 0
  if samples == 0 then return .ok chansIn 0 posStart
  let (hr, p1) := readHeader b posStart
  match hr with
  | .unsupported => return .unsupported
  | .corrupt => return .corrupt
  | .ok h =>
      if !h.transforms.isEmpty then return .unsupported
      if h.useGlobalTree then
        match global with
        | none => return .corrupt
        | some g =>
            match decodeChannels g h.wp streamIdx b p1 chansIn with
            | some (chs, rt, p2) => return .ok chs rt.state p2
            | none => return .corrupt
      else
        let limit := min (1024 + samples) (1 <<< 20)
        match maConfigReadFrom b p1 limit with
        | none => return .corrupt
        | some (loc, p2) =>
            match decodeChannels loc h.wp streamIdx b p2 chansIn with
            | some (chs, rt, p3) => return .ok chs rt.state p3
            | none => return .corrupt

theorem decodePlain_empty_channels (global : Option MaConfig)
    (streamIdx pos : Nat) (b : Bytes) :
    decodePlain global streamIdx #[] b pos = .ok #[] 0 pos := by
  simp [decodePlain]

end Exr.JxlPlain
