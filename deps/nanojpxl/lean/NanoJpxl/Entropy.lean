/-
  nanojpxl - entropy coding of the JPEG XL codestream: hybrid integers,
  canonical prefix codes, rANS with alias tables, context maps and LZ77.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl.Reader

namespace NanoJpxl

/-! ## Hybrid integer configuration -/

def readHybridCfg (logAlphabet : Nat) : R HybridCfg := do
  let splitExp ← bits (bitLen logAlphabet)
  let mut msb := 0
  let mut lsb := 0
  if splitExp != logAlphabet then
    msb ← bits (bitLen splitExp)
    require (msb ≤ splitExp) "bad hybrid config"
    lsb ← bits (bitLen (splitExp - msb))
  require (lsb + msb ≤ splitExp) "bad hybrid config"
  return { splitExp, msb, lsb }

def readHybrid (c : HybridCfg) (token : Nat) : R Nat := do
  let rest ← bits (c.extraBits token % 32)
  return c.join token rest % 2 ^ 32

/-! ## Canonical prefix codes -/

/-- `count[l]` codes of length `l`, and the symbols sorted by (length, symbol). -/
structure Prefix where
  single : Option Nat
  count : Array Nat
  symbols : Array Nat
  deriving Inhabited

def Prefix.ofLengths (lens : Array Nat) : Prefix := Id.run do
  let mut count := Array.replicate 16 0
  for l in lens do
    if l != 0 then count := count.modify l (· + 1)
  let mut symbols := #[]
  for l in [1:16] do
    for s in [0:lens.size] do
      if lens[s]! == l then symbols := symbols.push s
  return { single := none, count, symbols }

/-- Codes are sent most significant bit first. -/
def Prefix.read (p : Prefix) : R Nat := do
  match p.single with
  | some s => return s
  | none =>
    let mut code := 0
    let mut first := 0
    let mut index := 0
    for len in [1:16] do
      code := code + (← bits 1)
      let n := p.count[len]!
      if code - first < n then return p.symbols[index + (code - first)]!
      index := index + n
      first := (first + n) * 2
      code := code * 2
    fail "bad prefix code"

def codeLengthOrder : Array Nat :=
  #[1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15]

def readSimplePrefix (alphabet : Nat) : R Prefix := do
  let width := bitLen (alphabet - 1)
  let nsym := (← bits 2) + 1
  let mut syms := #[]
  for _ in [0:nsym] do
    let s ← bits width
    require (s < alphabet) "prefix symbol out of range"
    syms := syms.push s
  if nsym == 1 then return { single := some syms[0]!, count := #[], symbols := #[] }
  let codeLens ← match nsym with
    | 2 => pure #[1, 1]
    | 3 => pure #[1, 2, 2]
    | _ => do
      if ← bool then pure #[1, 2, 3, 3] else pure #[2, 2, 2, 2]
  let mut lens := Array.replicate alphabet 0
  for i in [0:nsym] do
    lens := lens.set! syms[i]! codeLens[i]!
  return Prefix.ofLengths lens

def readComplexPrefix (alphabet hskip : Nat) : R Prefix := do
  -- code lengths of the code-length code
  let mut clcl := Array.replicate 18 0
  let mut space := 0
  let mut nonzero := 0
  let mut nonzeroSym := 0
  for i in [hskip:18] do
    let idx := codeLengthOrder[i]!
    let sel ← bits 2
    let len ← match sel with
      | 0 => pure 0
      | 1 => pure 4
      | 2 => pure 3
      | _ => do
        if ← bool then (do if ← bool then pure 5 else pure 1) else pure 2
    clcl := clcl.set! idx len
    if len != 0 then
      nonzero := nonzero + 1
      nonzeroSym := idx
      space := space + 32 / 2 ^ len
      if space == 32 then break
      require (space < 32) "bad code-length code"
  require (nonzero == 1 || space == 32) "bad code-length code"
  let cl : Prefix :=
    if nonzero == 1 then { single := some nonzeroSym, count := #[], symbols := #[] }
    else Prefix.ofLengths clcl
  let mut lens := Array.replicate alphabet 0
  let mut total := 0
  let mut repeatCount := 0
  let mut repeatSym := 0
  let mut prevSym := 8
  let mut lastNonzero := 8
  let mut lastRepeat := 0
  for i in [0:alphabet] do
    if repeatCount > 0 then
      lens := lens.set! i repeatSym
      repeatCount := repeatCount - 1
    else
      let sym ← cl.read
      if sym == 0 then pure ()
      else if sym ≤ 15 then
        lens := lens.set! i sym
        lastNonzero := sym
      else if sym == 16 then
        repeatCount := (← bits 2) + 3
        if prevSym == 16 then
          repeatCount := repeatCount + lastRepeat * 3 - 8
          lastRepeat := lastRepeat + repeatCount
        else
          lastRepeat := repeatCount
        repeatSym := lastNonzero
        lens := lens.set! i repeatSym
        repeatCount := repeatCount - 1
      else
        repeatCount := (← bits 3) + 3
        if prevSym == 17 then
          repeatCount := repeatCount + lastRepeat * 7 - 16
          lastRepeat := lastRepeat + repeatCount
        else
          lastRepeat := repeatCount
        repeatSym := 0
        repeatCount := repeatCount - 1
      prevSym := sym
    if lens[i]! != 0 then
      total := total + 2 ^ (15 - lens[i]!)
      require (total ≤ 2 ^ 15) "over-subscribed prefix code"
      if total == 2 ^ 15 && repeatCount == 0 then break
  require (total == 2 ^ 15 && repeatCount == 0) "incomplete prefix code"
  return Prefix.ofLengths lens

def readPrefix (alphabet : Nat) : R Prefix := do
  if alphabet == 1 then return { single := some 0, count := #[], symbols := #[] }
  require (alphabet ≤ 2 ^ 15) "prefix alphabet too large"
  let hskip ← bits 2
  if hskip == 1 then readSimplePrefix alphabet else readComplexPrefix alphabet hskip

/-! ## rANS -/

structure Ans where
  logBucket : Nat
  dist : Array Nat
  cutoff : Array Nat
  alias : Array Nat
  offset : Array Int
  deriving Inhabited

def ansU8 : R Nat := do
  if ← bool then
    let n ← bits 3
    return 2 ^ n + (← bits n)
  else return 0

/-- The fixed code for log-counts. -/
def ansLogCount : R Nat := do
  match ← bits 3 with
  | 0 => return 10
  | 1 =>
    for v in [4, 0, 11, 13] do
      if ← bool then return v
    return 12
  | 2 => return 7
  | 3 => (do if ← bool then return 1 else return 3)
  | 4 => return 6
  | 5 => return 8
  | 6 => return 9
  | _ => (do if ← bool then return 2 else return 5)

def readDistribution (tableSize : Nat) : R (Array Nat × Nat) := do
  let mut dist := Array.replicate tableSize 0
  if ← bool then
    if ← bool then
      let v0 ← ansU8
      let v1 ← ansU8
      require (v0 != v1) "bad distribution"
      let size := max v0 v1 + 1
      require (size ≤ tableSize) "bad distribution"
      let p ← bits 12
      dist := (dist.set! v0 p).set! v1 (4096 - p)
      return (dist, size)
    else
      let v ← ansU8
      require (v + 1 ≤ tableSize) "bad distribution"
      return (dist.set! v 4096, v + 1)
  else if ← bool then
    let size := (← ansU8) + 1
    require (size ≤ tableSize) "bad distribution"
    for i in [0:size] do
      dist := dist.set! i (4096 / size + (if i < 4096 % size then 1 else 0))
    return (dist, size)
  else
    let mut len := 0
    for _ in [0:3] do
      if ← bool then len := len + 1 else break
    let shift := (← bits len) + 2 ^ len - 1
    require (shift ≤ 13) "bad distribution"
    let size := (← ansU8) + 3
    require (size ≤ tableSize) "bad distribution"
    -- log counts, with run markers
    let mut skip : Option Nat := none
    let mut skipLog := 0
    let mut runs : Array (Nat × Nat) := #[]
    let mut idx := 0
    for _ in [0:size] do
      if idx ≥ size then break
      let code ← ansLogCount
      dist := dist.set! idx code
      if code == 13 then
        let n := (← ansU8) + 4
        require (idx + n ≤ size) "bad distribution"
        runs := runs.push (idx, idx + n)
        idx := idx + n
      else
        if skip.isNone || code > skipLog then
          skipLog := code
          skip := some idx
        idx := idx + 1
    let some skipPos := skip | fail "bad distribution"
    require (!(skipPos + 1 < tableSize && dist[skipPos + 1]! == 13)) "bad distribution"
    let mut acc := 0
    let mut prev := 0
    let mut run := 0
    for i in [0:tableSize] do
      if run < runs.size && runs[run]!.1 ≤ i then
        if runs[run]!.2 == i then
          run := run + 1
        else
          dist := dist.set! i prev
          acc := acc + prev
          if acc > 4096 then break
          continue
      let code := dist[i]!
      if code == 0 then
        prev := 0
        continue
      if i == skipPos then
        prev := 0
        continue
      let mut v := code
      if code > 1 then
        let zeros := code - 1
        let want : Int := (shift : Int) - (((12 - zeros) / 2 : Nat) : Int)
        let count := min want.toNat zeros
        v := 2 ^ zeros + (← bits count) * 2 ^ (zeros - count)
        dist := dist.set! i v
      prev := v
      acc := acc + v
      if acc > 4096 then break
    require (acc ≤ 4096) "bad distribution"
    return (dist.set! skipPos (4096 - acc), size)

def Ans.build (logAlphabet : Nat) (dist : Array Nat) (size : Nat) : Ans := Id.run do
  let tableSize := 2 ^ logAlphabet
  let logBucket := 12 - logAlphabet
  let bucket := 2 ^ logBucket
  let mut single : Option Nat := none
  for i in [0:tableSize] do
    if dist[i]! == 4096 then single := some i
  if let some s := single then
    return { logBucket, dist, cutoff := Array.replicate tableSize 0,
             alias := Array.replicate tableSize s,
             offset := (Array.range tableSize).map (fun (i : Nat) => Int.ofNat (bucket * i)) }
  let mut cutoff := dist
  let mut alias := (Array.range tableSize).map (fun i => if i < size then i else 0)
  let mut off : Array Nat := Array.replicate tableSize 0
  let mut under : List Nat := []
  let mut over : List Nat := []
  for i in [0:tableSize] do
    if dist[i]! < bucket then under := i :: under
    else if dist[i]! > bucket then over := i :: over
  for _ in [0:2 * tableSize] do
    match over, under with
    | o :: over', u :: under' =>
      over := over'
      under := under'
      let cut := cutoff[o]! - (bucket - cutoff[u]!)
      cutoff := cutoff.set! o cut
      alias := alias.set! u o
      off := off.set! u cut
      if cut < bucket then under := o :: under
      else if cut > bucket then over := o :: over
    | _, _ => break
  let mut offset : Array Int := Array.replicate tableSize 0
  for i in [0:tableSize] do
    if cutoff[i]! == bucket then
      cutoff := cutoff.set! i 0
      alias := alias.set! i i
    else
      offset := offset.set! i ((off[i]! : Int) - (cutoff[i]! : Int))
  return { logBucket, dist, cutoff, alias, offset }

/-- Decode one symbol, updating the state. -/
def Ans.read (t : Ans) (state : Nat) : R (Nat × Nat) := do
  let idx := state % 4096
  let i := idx / 2 ^ t.logBucket
  let pos := idx % 2 ^ t.logBucket
  let useAlias := pos ≥ t.cutoff[i]!
  let sym := if useAlias then t.alias[i]! else i
  let off : Int := (if useAlias then t.offset[i]! else 0) + pos
  let d := if useAlias then t.dist[t.alias[i]!]! else t.dist[i]!
  let next := (((state / 4096) * d : Nat) + off).toNat % 2 ^ 32
  if next < 65536 then
    return (sym, next * 65536 + (← bits 16))
  else return (sym, next)

/-! ## Context maps and the symbol decoder -/

structure Lz77 where
  minSymbol : Nat
  minLength : Nat
  lengthCfg : HybridCfg
  deriving Inhabited

structure Code where
  lz77 : Option Lz77
  clusters : Array Nat      -- context → histogram (last: LZ77 distances)
  configs : Array HybridCfg
  prefixes : Array Prefix
  tables : Array Ans
  usePrefix : Bool
  deriving Inhabited

/-- Per-stream decoder state. -/
structure Sym where
  state : Nat := 0
  window : Array Nat := #[]  -- every value decoded so far
  copy : Nat := 0            -- values left to copy
  copyPos : Nat := 0
  deriving Inhabited

def Code.begin (c : Code) : R Sym := do
  if c.usePrefix then return {} else return { state := ← bits 32 }

def Code.finish (c : Code) (s : Sym) : R Unit :=
  require (c.usePrefix || s.state == 0x130000) "bad final ANS state"

def Code.token (c : Code) (cluster : Nat) (s : Sym) : R (Nat × Sym) := do
  if c.usePrefix then return (← c.prefixes[cluster]!.read, s)
  else
    let (t, st) ← c.tables[cluster]!.read s.state
    return (t, { s with state := st })

def specialDistances : Array (Int × Int) :=
  #[(0,1),(1,0),(1,1),(-1,1),(0,2),(2,0),(1,2),(-1,2),(2,1),(-2,1),(2,2),(-2,2),
    (0,3),(3,0),(1,3),(-1,3),(3,1),(-3,1),(2,3),(-2,3),(3,2),(-3,2),(0,4),(4,0),
    (1,4),(-1,4),(4,1),(-4,1),(3,3),(-3,3),(2,4),(-2,4),(4,2),(-4,2),(0,5),(3,4),
    (-3,4),(4,3),(-4,3),(5,0),(1,5),(-1,5),(5,1),(-5,1),(2,5),(-2,5),(5,2),(-5,2),
    (4,4),(-4,4),(3,5),(-3,5),(5,3),(-5,3),(0,6),(6,0),(1,6),(-1,6),(6,1),(-6,1),
    (2,6),(-2,6),(6,2),(-6,2),(4,5),(-4,5),(5,4),(-5,4),(3,6),(-3,6),(6,3),(-6,3),
    (0,7),(7,0),(1,7),(-1,7),(5,5),(-5,5),(7,1),(-7,1),(4,6),(-4,6),(6,4),(-6,4),
    (2,7),(-2,7),(7,2),(-7,2),(3,7),(-3,7),(7,3),(-7,3),(5,6),(-5,6),(6,5),(-6,5),
    (8,0),(4,7),(-4,7),(7,4),(-7,4),(8,1),(8,2),(6,6),(-6,6),(8,3),(5,7),(-5,7),
    (7,5),(-7,5),(8,4),(6,7),(-6,7),(7,6),(-7,6),(8,5),(7,7),(-7,7),(8,6),(8,7)]

/-- One value for context `ctx`; `width` selects 2-D LZ77 distances. -/
def Code.read (c : Code) (ctx width : Nat) (s : Sym) : R (Nat × Sym) := do
  let cluster := c.clusters[ctx]!
  match c.lz77 with
  | none =>
    let (t, s) ← c.token cluster s
    return (← readHybrid c.configs[cluster]! t, s)
  | some lz =>
    let mut s := s
    let mut value := 0
    if s.copy == 0 then
      let (t, s') ← c.token cluster s
      s := s'
      if t < lz.minSymbol then
        value ← readHybrid c.configs[cluster]! t
        return (value, { s with window := s.window.push value })
      require (s.window.size != 0) "LZ77 before any value"
      let len ← readHybrid lz.lengthCfg (t - lz.minSymbol)
      require (len + lz.minLength < 2 ^ 32) "bad LZ77 length"
      let distCluster := c.clusters[c.clusters.size - 1]!
      let (t, s') ← c.token distCluster s
      s := s'
      let mut d ← readHybrid c.configs[distCluster]! t
      if width != 0 then
        if d < 120 then
          let (ox, oy) := specialDistances[d]!
          d := (ox + (width : Int) * oy - 1).toNat
        else d := d - 120
      d := min d (2 ^ 20 - 1) + 1
      d := min d s.window.size
      s := { s with copy := len + lz.minLength, copyPos := s.window.size - d }
    value := s.window[s.copyPos]!
    return (value, { s with copy := s.copy - 1, copyPos := s.copyPos + 1,
                            window := s.window.push value })

/-- Parse a code for `numDist` contexts. `decodeMap` reads the context map. -/
def readCodeInner (decodeMap : Nat → R (Array Nat)) (lz77 : Option Lz77)
    (numDist : Nat) : R Code := do
  let clusters ← decodeMap numDist
  let mut numClusters := 0
  for x in clusters do
    numClusters := max numClusters (x + 1)
  for i in [0:numClusters] do
    require (clusters.contains i) "context map has a hole"
  let usePrefix ← bool
  let logAlphabet ← if usePrefix then pure 15 else (do return (← bits 2) + 5)
  let mut configs := #[]
  for _ in [0:numClusters] do
    configs := configs.push (← readHybridCfg logAlphabet)
  let mut prefixes := #[]
  let mut tables := #[]
  if usePrefix then
    let mut counts := #[]
    for _ in [0:numClusters] do
      let mut count := 1
      if ← bool then
        let n ← bits 4
        count := 1 + 2 ^ n + (← bits n)
      require (count ≤ 2 ^ 15) "prefix alphabet too large"
      counts := counts.push count
    for count in counts do
      prefixes := prefixes.push (← readPrefix count)
  else
    for _ in [0:numClusters] do
      let (dist, size) ← readDistribution (2 ^ logAlphabet)
      tables := tables.push (Ans.build logAlphabet dist size)
  return { lz77, clusters, configs, prefixes, tables, usePrefix }

def readLz77 : R (Option Lz77) := do
  if ← bool then
    let minSymbol ← u32 224 0 512 0 4096 0 8 15
    let minLength ← u32 3 0 4 0 5 2 9 8
    let lengthCfg ← readHybridCfg 8
    return some { minSymbol, minLength, lengthCfg }
  else return none

/-- A context map coded without a nested context map (one context, plus the
    LZ77 distance context). `depth` bounds the nesting. -/
def readClusters : Nat → Nat → R (Array Nat)
  | _, 1 => return #[0]
  | 0, _ => fail "context map nesting"
  | depth + 1, numDist => do
    if ← bool then
      let width ← bits 2
      let mut m := #[]
      for _ in [0:numDist] do
        m := m.push (← bits width)
      return m
    else
      let useMtf ← bool
      let lz ← readLz77
      require (!(lz.isSome && numDist ≤ 2)) "LZ77 not allowed in context map"
      let code ← readCodeInner (readClusters depth) lz
        (1 + if lz.isSome then 1 else 0)
      let mut s ← code.begin
      let mut m := #[]
      for _ in [0:numDist] do
        let (v, s') ← code.read 0 0 s
        s := s'
        require (v ≤ 255) "bad cluster"
        m := m.push v
      code.finish s
      if useMtf then
        let mut table := Array.range 256
        for i in [0:numDist] do
          let idx := m[i]!
          let v := table[idx]!
          m := m.set! i v
          table := #[v] ++ (table.extract 0 idx) ++ (table.extract (idx + 1) 256)
      return m

def readCode (numDist : Nat) : R Code := do
  let lz ← readLz77
  readCodeInner (readClusters 3) lz (numDist + if lz.isSome then 1 else 0)

end NanoJpxl
