/-
  nanojpxl - the frame layout: one global stream and one stream per group.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl.Modular

namespace NanoJpxl

structure Image where
  width : Nat
  height : Nat
  pixels : Array Nat  -- row major; for floats the bit patterns
  type : SampleType := .uint16
  deriving Inhabited

def divUp (a b : Nat) : Nat := (a + b - 1) / b

/-- Jump to section `i`; a single-section frame is read straight through. -/
def enterSection (toc : Array (Nat × Nat)) (i : Nat) : R Unit := do
  if toc.size ≤ 1 then return
  let c ← get
  require (i < toc.size) "missing section"
  let (off, len) := toc[i]!
  require (off + len ≤ c.data.size) "section out of bounds"
  set { c with pos := 8 * off }

def decodeImage (maxPixels : Nat) : R Image := do
  let size ← readImageHeader
  require (size.width * size.height ≤ maxPixels) "image too large"
  zeroPadToByte
  let depth := if size.type == .float32 then 24 else 16
  let groupShift ← readFrameHeader
  let dim := 128 * 2 ^ groupShift
  let groups := divUp size.width dim * divUp size.height dim
  let lfGroups := divUp (divUp size.width 8) dim * divUp (divUp size.height 8) dim
  let single := groups == 1
  let toc ← readToc (if single then 1 else 2 + lfGroups + groups)
  enterSection toc 0
  -- LF dequantisation factors (unused), then the optional global tree
  if !(← bool) then skipBits 48
  let image : Channel := { w := size.width, h := size.height }
  let global ← if ← bool then
      pure (some (← readMaTree (min (1024 + size.width * size.height / 16) (2 ^ 22))))
    else pure none
  let (header, tree, chans) ← readStreamSetup global sampleCount #[image]
  -- leading channels that fit a group are coded in the global stream
  let mut split := 0
  for c in chans do
    if c.isTable || (c.w ≤ dim && c.h ≤ dim) then split := split + 1 else break
  let head ← decodeChannels tree header.wp 0 (chans.extract 0 split)
  let mut full := head ++ (chans.extract split chans.size).map fun c =>
    { c with data := Array.replicate (c.w * c.h) 0 }
  if split < chans.size then
    require (!single) "bad group layout"
    for g in [0:groups] do
      enterSection toc (2 + lfGroups + g)
      let gx := g % divUp size.width dim
      let gy := g / divUp size.width dim
      let x0 := gx * dim
      let y0 := gy * dim
      let tiles := (full.extract split full.size).filterMap fun c =>
        if x0 < c.w && y0 < c.h then
          some ({ w := min dim (c.w - x0), h := min dim (c.h - y0) } : Channel)
        else none
      if tiles.isEmpty then continue
      let (gh, gtree, gchans) ← readStreamSetup global sampleCount tiles
      let decoded ← decodeChannels gtree gh.wp (1 + 3 * lfGroups + 17 + g) gchans
      let out := invertTransforms gh depth decoded
      let mut t := 0
      for i in [split:full.size] do
        let c := full[i]!
        if x0 < c.w && y0 < c.h then
          let tile := out[t]!
          let mut data := c.data
          for y in [0:tile.h] do
            for x in [0:tile.w] do
              data := data.set! ((y0 + y) * c.w + x0 + x) tile.data[y * tile.w + x]!
          full := full.set! i { c with data }
          t := t + 1
  let result := (invertTransforms header depth full)[0]!
  require (result.w == size.width && result.h == size.height) "bad channel layout"
  let sample (v : Int) : Nat := match size.type with
    | .uint16 => (min (max v 0) 65535).toNat
    | .float16 => (v % 65536).toNat
    | .float32 => (v % 4294967296).toNat
  return { width := size.width, height := size.height, type := size.type,
           pixels := result.data.map sample }

/-- Decode a JPEG XL file of the TinyEXR profile. -/
def decode (file : ByteArray) (maxPixels : Nat := 2 ^ 24) : Except String Image := do
  let cs ← codestream file
  let (img, _) ← (decodeImage maxPixels).run { data := cs }
  return img

end NanoJpxl
