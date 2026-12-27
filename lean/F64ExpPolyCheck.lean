/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Math.F64Narrow
open ExrMath

def hexNat (s : String) : Nat :=
  s.foldl (fun n c => n * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0

def main (args : List String) : IO Unit := do
  let lines ← IO.FS.lines (args.getD 0 "build/lean-gen/f64_exp_poly_vectors.txt")
  if lines.size != 10002 then throw (IO.userError "unexpected vector count")
  let constants := (lines[0]!.splitOn " ").toArray
  if constants.size != 3 || constants[0]! != "constants" ||
      UInt64.ofNat (hexNat constants[1]!) != (6.93147180369123816490e-01 : Float).toBits ||
      UInt64.ofNat (hexNat constants[2]!) != (1.90821492927058770002e-10 : Float).toBits then
    throw (IO.userError "split range-reduction constants mismatch")
  for line in lines.extract 1 lines.size, n in [:lines.size - 1] do
    let words := (line.splitOn " ").toArray
    if words.size != 3 then throw (IO.userError s!"line {n + 1}: malformed")
    let x := (Float.ofBits (UInt64.ofNat (hexNat words[0]!))).toModel
    let seed := (1.0 / 20922789888000.0 : Float).toModel
    let y := hornerF64Model x seed (expPoly64Coeffs.map Float.toModel)
    if y.toBits != UInt64.ofNat (hexNat words[1]!) then
      throw (IO.userError s!"line {n + 1}: binary64 polynomial mismatch")
    if (narrowModel y).toBits != UInt32.ofNat (hexNat words[2]!) then
      throw (IO.userError s!"line {n + 1}: binary32 narrowing mismatch")
  IO.println s!"{lines.size - 1} binary64 exponential polynomial results and split constants matched"
