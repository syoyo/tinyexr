/-
  nanojpxl - differential checker for the decoder model.

  `njcheck` checks the embedded vectors: libjxl files decode to the pixels, the
  encoder model reproduces the C encoder byte for byte, and its file decodes.
  `njcheck file.jxl pixels.raw ...` checks files: the raw file holds the
  expected samples, 16-bit little-endian, row major.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl
import NanoJpxl.Vectors

open NanoJpxl

def check (name : String) (file raw : ByteArray) : IO Bool := do
  match decode file with
  | .error e =>
    IO.println s!"FAIL {name}: {e}"
    return false
  | .ok img =>
    if raw.size != 2 * img.pixels.size then
      IO.println s!"FAIL {name}: size {img.width}x{img.height}"
      return false
    for i in [0:img.pixels.size] do
      let want := (raw.get! (2 * i)).toNat + 256 * (raw.get! (2 * i + 1)).toNat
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
  let px := (Array.range (v.width * v.height)).map fun i =>
    (raw.get! (2 * i)).toNat + 256 * (raw.get! (2 * i + 1)).toNat
  let ours := unhex v.ours
  let model := Enc.encodeWith v.width v.height px
  unless model.file.data == ours.data do
    IO.println s!"FAIL {v.name}: encoder model differs from C ({model.file.size} vs {ours.size} bytes)"
    failed := failed + 1
  unless model.code.check do
    IO.println s!"FAIL {v.name}: code not prefix-free"
    failed := failed + 1
  unless ← check s!"{v.name} ours" ours raw do
    failed := failed + 1
  return failed

def main (args : List String) : IO UInt32 := do
  let mut failed := 0
  let mut total := 0
  if args.isEmpty then
    for v in vectors do
      total := total + 1
      failed := failed + (← checkVector v)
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
