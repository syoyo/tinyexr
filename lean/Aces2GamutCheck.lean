/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.Aces2Gamut
open Tocio Tocio.Aces2Gamut
def main (args : List String) : IO Unit := do
  let lines ← IO.FS.lines (args.getD 0 "../build/gamut-probe/vectors.txt")
  if lines.size != 9 then throw (IO.userError "expected nine gamut fixtures")
  for line in lines do
    let w := (line.splitOn " ").toArray
    let n := w[0]!.toNat!
    let peak := fconst ((#[100,1000,100,10000,500,4000,48,108,1000] : Array Float32)[n]!)
    let prim := if n == 0 then ap1Prim else if n == 1 then AP0_PRIM else if n < 4 then a2Rec709 else if n < 6 then a2P3D65 else a2Rec2020
    let some input := initJmh AP0_PRIM | throw (IO.userError "input")
    let some reach := initJmh ap1Prim | throw (IO.userError "reach")
    let some out := initJmh prim | throw (IO.userError "out")
    let some rc := reachCorners reach (f32of (yToJ peak input)) (f32of (initTonescale peak).fwdLimit) | throw (IO.userError "reach search exhausted fuel")
    let rr := ordered rc
    let ll := ordered (limitingCorners out (f32of peak))
    let flat := (rr.toList ++ ll.toList).flatMap fun (a,b,c) => [a,b,c]
    let expected := ((w.toList.drop 1).take 48).map fun x => UInt32.ofNat (x.foldl (fun acc c => acc * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0)
    for v in flat, e in expected, i in [:48] do
      if v.toBits != e then throw (IO.userError s!"fixture {n} field {i}: {v.toBits} expected {e}")
    let merged := mergeHues ((rr.toList.drop 1 |>.take 6).map (·.2.2)) ((ll.toList.drop 1 |>.take 6).map (·.2.2))
    let count := w[49]!.toNat!
    if merged.length != count then throw (IO.userError "merged count")
    for v in merged, e in ((w.toList.drop 50).take count), i in [:count] do
      let bits := UInt32.ofNat (e.foldl (fun acc c => acc * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0)
      if v.toBits != bits then throw (IO.userError s!"merged {i}")
    let some table := hueTable merged | throw (IO.userError "hue table refused")
    if w.size != 50 + count + 363 + 1089 then throw (IO.userError "hue table size")
    for v in table.toArray, e in ((w.toList.drop (50 + count)).take 363), i in [:363] do
      let bits := UInt32.ofNat (e.foldl (fun acc c => acc * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0)
      if v.toBits != bits then throw (IO.userError s!"hue table {i}: {v.toBits} expected {bits}")
    let some cusp := cuspTable out (f32of peak) table | throw (IO.userError "cusp search exhausted fuel")
    let expectedCusp := (w.toList.drop (50 + count + 363)).toArray
    for v in cusp.toArray, i in [:363] do
      for val in [v.1,v.2], k in [:2] do
        let e := expectedCusp[3*i+k]!
        let bits := UInt32.ofNat (e.foldl (fun acc c => acc * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0)
        if val.toBits != bits then throw (IO.userError s!"cusp {i}/{k}: {val.toBits} expected {bits}")
    let scalars := (aces2Scalars peak prim).toArray
    let some gamma := gammaTable out (f32of peak) (f32of scalars[15]!) (f32of scalars[17]!) (f32of scalars[18]!) (f32of scalars[19]!) table cusp | throw (IO.userError "gamma search exhausted fuel")
    for val in gamma.toArray, i in [:363] do
      let e := expectedCusp[3*i+2]!
      let bits := UInt32.ofNat (e.foldl (fun acc c => acc * 16 + if c ≥ 'a' then c.toNat - 'a'.toNat + 10 else c.toNat - '0'.toNat) 0)
      if val.toBits != bits then throw (IO.userError s!"gamma {i}: {val.toBits} expected {bits}")
  IO.println "nine gamut table fixtures matched"
