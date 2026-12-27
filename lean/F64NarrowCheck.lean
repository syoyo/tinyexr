/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Math.F64Narrow
open ExrMath

def hexNat (s : String) : Nat :=
  s.foldl (fun n c => n * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0

def main (args : List String) : IO Unit := do
  let path := args.getD 0 "build/lean-gen/f64_narrow_vectors.txt"
  let lines ← IO.FS.lines path
  if lines.size != 110012 then throw (IO.userError "unexpected vector count")
  for line in lines, n in [:lines.size] do
    let words := (line.splitOn " ").toArray
    if words.size != 2 then throw (IO.userError s!"line {n + 1}: malformed")
    let bits := UInt64.ofNat (hexNat words[0]!)
    let expected := UInt32.ofNat (hexNat words[1]!)
    let got := (narrowModel (Float.ofBits bits).toModel).toBits
    if got != expected then
      throw (IO.userError s!"line {n + 1}: got {got}, expected {expected}")
  IO.println s!"{lines.size} binary64-to-binary32 conversions matched"
