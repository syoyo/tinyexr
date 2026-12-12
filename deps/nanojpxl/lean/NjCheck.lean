/-
  nanojpxl - differential checker for the decoder model.

  `njcheck` checks the embedded vectors: libjxl files decode to the pixels, the
  encoder model reproduces the C encoder byte for byte, and its file decodes.
  `njcheck file.jxl pixels.raw ...` checks files: the raw file holds the
  expected samples, little-endian, row major: 16-bit integers, half patterns
  or float patterns, as the file says.
  `njcheck --chunk file.exr` checks the first lossy chunk of a scanline file
  that TinyEXR wrote: its header, that the streams fill the chunk, and that the
  lossless ones decode.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl
import NanoJpxl.Exr
import NanoJpxl.Lossy
import NanoJpxl.Vectors

open NanoJpxl

def sampleAt (raw : ByteArray) (bytes i : Nat) : Nat :=
  (List.range bytes).foldl (fun a k => a + (raw.get! (bytes * i + k)).toNat * 256 ^ k) 0

def check (name : String) (file raw : ByteArray) : IO Bool := do
  match decode file with
  | .error e =>
    IO.println s!"FAIL {name}: {e}"
    return false
  | .ok img =>
    let bytes := img.type.bytes
    if raw.size != bytes * img.pixels.size then
      IO.println s!"FAIL {name}: size {img.width}x{img.height}"
      return false
    for i in [0:img.pixels.size] do
      let want := sampleAt raw bytes i
      if img.pixels[i]! != want then
        IO.println s!"FAIL {name}: sample {i} is {img.pixels[i]!}, expected {want}"
        return false
    return true

def nibble (c : Char) : Nat :=
  if c.isDigit then c.toNat - 48 else c.toNat - 87

def unhex (s : String) : ByteArray := Id.run do
  let mut out := ByteArray.empty
  let mut high : Option Nat := none
  for c in s.toList do
    match high with
    | none => high := some (nibble c)
    | some h =>
      out := out.push (UInt8.ofNat (h * 16 + nibble c))
      high := none
  return out

/-- libjxl files decode, the encoder model gives the C encoder's bytes, and
    those decode back. -/
def checkVector (v : Vector) : IO Nat := do
  let raw := unhex v.pixels
  let mut failed := 0
  for (effort, hex) in v.libjxl do
    unless ← check s!"{v.name} libjxl e{effort}" (unhex hex) raw do
      failed := failed + 1
  let type := match v.kind with
    | 1 => SampleType.float16
    | 2 => .float32
    | _ => .uint16
  let px := (Array.range (v.width * v.height)).map (sampleAt raw type.bytes)
  let ours := unhex v.ours
  let model := Enc.encodeWith v.width v.height px type
  unless model.file.data == ours.data do
    IO.println s!"FAIL {v.name}: encoder model differs from C ({model.file.size} vs {ours.size} bytes)"
    failed := failed + 1
  unless model.code.check do
    IO.println s!"FAIL {v.name}: code not prefix-free"
    failed := failed + 1
  unless ← check s!"{v.name} ours" ours raw do
    failed := failed + 1
  return failed

/-- Is this the start of a bare JPEG XL codestream or of a container? -/
def isJxl (s : List Nat) : Bool :=
  s.take 2 == [0xff, 0x0a] || s.take 8 == [0, 0, 0, 12, 0x4a, 0x58, 0x4c, 0x20]

/-- The lossless streams: a length and a file each, up to the chunk's end. -/
partial def checkStreams (s : List Nat) (n : Nat) : Except String Nat :=
  if s.isEmpty then .ok n else
  match Lossy.rd32 s with
  | none => .error "cut off length"
  | some (len, s) =>
    if s.length < len then .error "cut off stream" else
    match decode (ByteArray.mk ((s.take len).map UInt8.ofNat).toArray) with
    | .error e => .error e
    | .ok _ => checkStreams (s.drop len) (n + 1)

def checkChunk (path : String) : IO UInt32 := do
  let file := (← IO.FS.readBinFile path).toList.map (·.toNat)
  let head := Lossy.le32 Lossy.magic ++ Lossy.le32 3
  -- a chunk is preceded by its size
  let rec find (s : List Nat) : Option (List Nat) :=
    match s with
    | [] => none
    | _ :: tail =>
      match Lossy.rd32 s with
      | some (size, rest) =>
        if rest.take 8 == head then some (rest.take size) else find tail
      | none => none
  match (find file).bind Lossy.parse with
  | none =>
    IO.println s!"FAIL {path}: no version 3 chunk header"
    return 1
  | some (h, rest) =>
    unless isJxl h.stream do
      IO.println s!"FAIL {path}: the lossy stream is not JPEG XL"
      return 1
    match checkStreams rest 0 with
    | .error e =>
      IO.println s!"FAIL {path}: {e}"
      return 1
    | .ok n =>
      IO.println s!"{path}: channels {h.chans}, {h.stream.length} lossy bytes, {n} lossless streams"
      return 0

def main (args : List String) : IO UInt32 := do
  if let ["--chunk", path] := args then return ← checkChunk path
  let mut failed := 0
  let mut total := 0
  if args.isEmpty then
    for v in vectors do
      total := total + 1
      failed := failed + (← checkVector v)
    for (half, keep, v, out) in quantiseVectors do
      total := total + 1
      let mantissa := if half then 10 else 23
      let d := if keep < mantissa then mantissa - keep else 0
      let q := if half then Exr.quantise d 0x7c00 0x8000 v
        else Exr.quantise d 0x7f800000 0x80000000 v
      unless q == out do
        IO.println s!"FAIL quantise {v} keep {keep}: model {q}, C {out}"
        failed := failed + 1
    IO.println s!"{total} vectors, {failed} failures"
  else
    let mut rest := args
    repeat
      match rest with
      | file :: raw :: tail =>
        rest := tail
        total := total + 1
        unless ← check file (← IO.FS.readBinFile file) (← IO.FS.readBinFile raw) do
          failed := failed + 1
      | _ => break
    IO.println s!"{total} files, {failed} failures"
  return if failed == 0 then 0 else 1
