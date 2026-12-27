/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Aces2Gamut
open Tocio Tocio.Aces2Gamut

def main (args : List String) : IO Unit := do
  let lines ← IO.FS.lines (args.getD 0 "../build/gamut-probe/reach-sweep.txt")
  if lines.size != 10000 then throw (IO.userError "expected 10000 peaks")
  let some input := initJmh AP0_PRIM | throw (IO.userError "input")
  let some reach := initJmh ap1Prim | throw (IO.userError "reach")
  for line in lines, n in [1:10001] do
    let fields := (line.splitOn " ").toArray
    if fields.size != 7 || fields[0]!.toNat! != n then
      throw (IO.userError s!"bad sweep record {n}")
    let peak : Float32 := Float32.ofNat n
    let limit := Aces2Tone.achromatic (f32of (yToJ (fconst peak) input)) reach
    let maxsrc := f32of (initTonescale (fconst peak)).fwdLimit
    for i in [:6] do
      let some result := reachSearch reach limit i 64 0 maxsrc |
        throw (IO.userError s!"search exhausted: peak {n} corner {i}")
      if result.toBits.toNat != fields[i+1]!.toNat! then
        throw (IO.userError s!"search mismatch: peak {n} corner {i}")
  IO.println "60000 reach searches matched"
