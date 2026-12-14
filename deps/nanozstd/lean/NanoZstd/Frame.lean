/-
  nanozstd - executable model of the Zstandard frame decoder.

  Mirrors `src/nanozstd_decode.c` semantically: frame header, block loop,
  literals (raw / RLE / Huffman 1-stream and 4-stream, treeless), FSE
  sequence tables (predefined / RLE / compressed / repeat), repeat offsets,
  sequence execution and the optional XXH64 content checksum.

  This is an executable model, not a verified decoder: `NzCheck.lean`
  compares it with frames produced by libzstd and the C implementation.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoZstd.Bitstream

namespace NanoZstd

/-! ## Byte Helpers -/

def bget (b : ByteArray) (i : Nat) : Nat := (b.data.getD i 0).toNat

def uget (b : ByteArray) (i : Nat) : UInt8 := b.data.getD i 0

def rdLE32 (b : ByteArray) (i : Nat) : Nat :=
  bget b i + bget b (i + 1) * 256 + bget b (i + 2) * 65536 +
    bget b (i + 3) * 16777216

def rdLE64 (b : ByteArray) (i : Nat) : Nat :=
  rdLE32 b i + rdLE32 b (i + 4) * 4294967296

/-- Forward little-endian bit extraction: bit `k` of the value is stream
    bit `bitpos + k`. -/
def getF (src : ByteArray) (bitpos n : Nat) : Nat :=
  (List.range n).foldl (fun acc k =>
    acc + (bget src ((bitpos + k) / 8) / 2 ^ ((bitpos + k) % 8) % 2) * 2 ^ k) 0

/-! ## Fse -/

structure FseEntry where
  sym : Nat
  nb : Nat
  base : Nat
  deriving Repr, Inhabited

structure NCount where
  counts : Array Int
  maxSym : Nat
  log : Nat
  bits : Nat
  deriving Repr

/-- Read a run of "repeat zero" flags: 2-bit groups, 3 means continue. -/
partial def readZeroRun (src : ByteArray) (pos acc : Nat) : Nat × Nat :=
  let r := getF src pos 2
  if r == 3 then
    let (p, a) := readZeroRun src (pos + 2) (acc + 3)
    (p, a)
  else (pos + 2, acc + r)

/-- The distribution-table loop of RFC 8878 §4.1.1. -/
partial def ncountLoop (src : ByteArray) (start bitpos : Nat) (remaining : Int)
    (threshold nbBits charnum : Nat) (prev0 : Bool) (counts : Array Int)
    (maxSym : Nat) : Option NCount :=
  if prev0 then
    let (np, reps) := readZeroRun src bitpos 0
    let charnum := charnum + reps
    if charnum > maxSym then
      if remaining == 1 then some ⟨counts, charnum - 1, 0, bitpos - start⟩
      else none
    else
      ncountLoop src start np remaining threshold nbBits charnum false counts maxSym
  else
    let maxI : Int := ((2 * threshold - 1 : Nat) : Int) - remaining
    let peek := getF src bitpos nbBits
    let (count, consumed) : Nat × Nat :=
      if (peek % threshold : Nat) < maxI.toNat then
        (peek % threshold, nbBits - 1)
      else
        let c := peek % (2 * threshold)
        (if c >= threshold then c - maxI.toNat else c, nbBits)
    let count : Int := (count : Int) - 1
    let remaining := remaining - count
    let counts := counts.set! charnum count
    let charnum := charnum + 1
    if remaining < (threshold : Int) then
      if remaining ≤ 1 then
        if remaining == 1 then
          some ⟨counts, charnum - 1, 0, bitpos + consumed - start⟩
        else none
      else
        let nbBits := Nat.log2 remaining.toNat + 1
        ncountLoop src start (bitpos + consumed) remaining (1 <<< (nbBits - 1))
          nbBits charnum (count == 0) counts maxSym
    else if charnum > maxSym + 1 then
      none
    else
      ncountLoop src start (bitpos + consumed) remaining threshold nbBits
        charnum (count == 0) counts maxSym

/-- Parse an FSE distribution table at byte `off`. -/
def readNCount (src : ByteArray) (off maxSym maxLog : Nat) :
    Option NCount :=
  let tl := getF src (off * 8) 4 + 5
  if tl > maxLog || tl > 15 then none
  else
    match ncountLoop src (off * 8) (off * 8 + 4) (((1 <<< tl : Nat) : Int) + 1)
        (1 <<< tl) (tl + 1) 0 false (Array.replicate (maxSym + 1) 0) maxSym with
    | none => none
    | some nc =>
      let bytes := (nc.bits + 7) / 8
      if off + bytes > src.size then none
      else some { nc with log := tl, bits := bytes * 8 }

/-- Build an FSE decoding table from normalized counts (RFC 8878 §4.1). -/
def buildDTable (counts : Array Int) (maxSym log : Nat) :
    Option (Array FseEntry) :=
  if log == 0 || log > 9 then none
  else
    let ts := 1 <<< log
    let step := (ts >>> 1) + (ts >>> 3) + 3
    let mask := ts - 1
    let (high, syms0, nxt0) := Id.run do
      let mut high := ts - 1
      let mut syms := Array.replicate ts 0
      let mut nxt := Array.replicate (maxSym + 1) 0
      for s in [:maxSym + 1] do
        let c := counts.getD s 0
        nxt := nxt.set! s (if c == -1 then 1 else c.toNat)
        if c == -1 then
          syms := syms.set! high s
          high := high - 1
      (high, syms, nxt)
    let (syms, pos) := Id.run do
      let mut syms := syms0
      let mut pos := 0
      for s in [:maxSym + 1] do
        let c := counts.getD s 0
        if c > 0 then
          for _ in [:c.toNat] do
            syms := syms.set! pos s
            pos := (pos + step) &&& mask
            while pos > high do
              pos := (pos + step) &&& mask
      (syms, pos)
    if pos != 0 then none
    else
      let tbl := Id.run do
        let mut nxt := nxt0
        let mut tbl := Array.replicate ts (⟨0, 0, 0⟩ : FseEntry)
        for u in [:ts] do
          let s := syms.getD u 0
          let ns := nxt.getD s 0
          nxt := nxt.set! s (ns + 1)
          let nb := log - Nat.log2 ns
          tbl := tbl.set! u ⟨s, nb, (ns <<< nb) - ts⟩
        tbl
      some tbl

/-! ## Reverse Bit Reader Over A Byte Range -/

structure RBits where
  src : ByteArray
  base : Nat
  remaining : Nat
  overflow : Bool

def RBits.init (src : ByteArray) (off len : Nat) : Option RBits :=
  if len == 0 then none
  else
    let last := bget src (off + len - 1)
    if last == 0 then none
    else some ⟨src, off * 8, 8 * (len - 1) + Nat.log2 last, false⟩

/-- Peek `n` bits; missing bits read as zero. -/
def RBits.peek (b : RBits) (n : Nat) : Nat :=
  if b.remaining ≥ n then getF b.src (b.base + b.remaining - n) n
  else getF b.src b.base b.remaining <<< (n - b.remaining)

def RBits.read (b : RBits) (n : Nat) : Nat × RBits :=
  if b.remaining ≥ n then
    (b.peek n, { b with remaining := b.remaining - n })
  else (b.peek n, { b with remaining := 0, overflow := true })

/-- Skip `n` bits; fails when the stream is short. -/
def RBits.skip (b : RBits) (n : Nat) : Option RBits :=
  if b.remaining ≥ n then some { b with remaining := b.remaining - n }
  else none

/-! ## Huffman -/

/-- Canonical Huffman table from a weight list (RFC 8878 §4.2.1).  Returns
    the flat (symbol, length) lookup and the maximum code length. -/
def buildHufTable (weights : Array Nat) (maxBitsAllowed : Nat) :
    Option (Array (Nat × Nat) × Nat) :=
  let nb := weights.size
  let wtot := weights.foldl (fun acc w => acc + (1 <<< w) >>> 1) 0
  if wtot == 0 || nb > 255 then none
  else
    let tlog := Nat.log2 wtot + 1
    let total := 1 <<< tlog
    if tlog > maxBitsAllowed || tlog > 11 then none
    else if wtot >= total then none
    else
      let rest := total - wtot
      if rest == 0 || (rest &&& (rest - 1)) != 0 then none
      else
        let lastW := Nat.log2 rest + 1
        let allW := weights.push lastW
        if allW.any (fun w => w > tlog) then none
        else
          let cntW := allW.foldl (fun (c : Array Nat) w =>
            c.set! w (c.getD w 0 + 1)) (Array.replicate (tlog + 2) 0)
          if cntW.getD 1 0 < 2 || cntW.getD 1 0 % 2 != 0 then none
          else
            let cntL := Id.run do
              let mut c := Array.replicate (tlog + 2) 0
              for w in allW do
                if w != 0 then
                  c := c.set! (tlog + 1 - w) (c.getD (tlog + 1 - w) 0 + 1)
              c
            let next := Id.run do
              let mut code := 0
              let mut nc := Array.replicate (tlog + 2) 0
              for k in [:tlog] do
                let l := tlog - k
                nc := nc.set! l code
                code := (code + cntL.getD l 0) >>> 1
              nc
            let codes := Id.run do
              let mut nc := next
              let mut codes := Array.replicate (nb + 1) 0
              for sym in [:nb + 1] do
                let w := allW.getD sym 0
                if w != 0 then
                  let l := tlog + 1 - w
                  codes := codes.set! sym (nc.getD l 0)
                  nc := nc.set! l (nc.getD l 0 + 1)
              codes
            let table := Id.run do
              let mut t := Array.replicate (1 <<< tlog) (0, 0)
              for sym in [:nb + 1] do
                let w := allW.getD sym 0
                if w != 0 then
                  let l := tlog + 1 - w
                  let c := codes.getD sym 0
                  let start := c <<< (tlog - l)
                  let len := 1 <<< (tlog - l)
                  for j in [:len] do
                    t := t.set! (start + j) (sym, l)
              t
            some (table, tlog)

/-- Two interleaved FSE states (Huffman weight description); ends when a
    state update overruns the stream. -/
partial def decodeTwoStates (dt : Array FseEntry) (br : RBits) (s1 s2 : Nat)
    (acc : Array Nat) : Array Nat :=
  let e1 := dt.getD s1 ⟨0, 0, 0⟩
  let acc := acc.push e1.sym
  let (v1, br1) := br.read e1.nb
  let s1 := e1.base + v1
  if br1.overflow then
    acc.push (dt.getD s2 ⟨0, 0, 0⟩).sym
  else
    let e2 := dt.getD s2 ⟨0, 0, 0⟩
    let acc := acc.push e2.sym
    let (v2, br2) := br1.read e2.nb
    let s2 := e2.base + v2
    if br2.overflow then acc.push (dt.getD s1 ⟨0, 0, 0⟩).sym
    else decodeTwoStates dt br2 s1 s2 acc

/-- Huffman tree description (§4.2.1): returns flat table, max bits and
    bytes consumed. -/
def readHufTree (src : ByteArray) (off size maxBitsAllowed : Nat) :
    Option (Array (Nat × Nat) × Nat × Nat) :=
  if size == 0 then none
  else
    let hdr := bget src off
    if hdr ≥ 128 then
      let oSize := hdr - 127
      let bytes := (oSize + 1) / 2
      if oSize > 255 || 1 + bytes > size then none
      else
        let weights := Id.run do
          let mut ws : Array Nat := #[]
          for n in [:oSize] do
            let b := bget src (off + 1 + n / 2)
            ws := ws.push (if n % 2 == 0 then b / 16 else b % 16)
          ws
        match buildHufTable weights maxBitsAllowed with
        | none => none
        | some (t, mb) => some (t, mb, 1 + bytes)
    else
      -- `hdr` bytes of FSE-coded weights follow: the table description, then
      -- the backward bitstream, which ends where those bytes end.
      let fseSize := hdr
      if fseSize + 1 > size then none
      else
      match readNCount src (off + 1) 255 6 with
      | none => none
      | some nc =>
        if nc.bits / 8 > fseSize then none
        else
          match buildDTable nc.counts nc.maxSym nc.log with
          | none => none
          | some dt =>
            match RBits.init src (off + 1 + nc.bits / 8) (fseSize - nc.bits / 8) with
            | none => none
            | some br =>
              let (s1, br1) := br.read nc.log
              let (s2, br2) := br1.read nc.log
              if br2.overflow then none
              else
                let weights := decodeTwoStates dt br2 s1 s2 #[]
                match buildHufTable weights maxBitsAllowed with
                | none => none
                | some (t, mb) => some (t, mb, 1 + fseSize)

/-- Decode `count` symbols from one Huffman stream. -/
partial def hufStream (table : Array (Nat × Nat)) (maxBits : Nat)
    (br : RBits) (count : Nat) (acc : Array Nat) :
    Option (Array Nat × RBits) :=
  if count == 0 then
    if br.remaining == 0 then some (acc, br) else none
  else
    let e := table.getD (br.peek maxBits) (0, 0)
    if e.2 == 0 then none
    else
      match br.skip e.2 with
      | none => none
      | some br => hufStream table maxBits br (count - 1) (acc.push e.1)

/-! ## Shared Decoder State -/

structure HufState where
  table : Array (Nat × Nat) := #[]
  maxBits : Nat := 0
  valid : Bool := false
  deriving Repr

structure SeqTables where
  ll : Array FseEntry := #[]
  llLog : Nat := 0
  of : Array FseEntry := #[]
  ofLog : Nat := 0
  ml : Array FseEntry := #[]
  mlLog : Nat := 0
  deriving Repr

structure DState where
  huf : HufState := {}
  seq : SeqTables := {}
  rep : Array Nat := #[1, 4, 8]
  deriving Repr

/-! ## Constants -/

def llBase : Array Nat := #[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
  15, 16, 18, 20, 22, 24, 28, 32, 40, 48, 64, 0x80, 0x100, 0x200, 0x400,
  0x800, 0x1000, 0x2000, 0x4000, 0x8000, 0x10000]
def llBits : Array Nat := #[0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
  1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]
def mlBase : Array Nat := #[3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
  17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34,
  35, 37, 39, 41, 43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051,
  4099, 8195, 16387, 32771, 65539]
def mlBits : Array Nat := #[0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 4,
  5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]

def llDefault : Array Int := #[4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1,
  1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1]
def mlDefault : Array Int := #[1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1]
def ofDefault : Array Int := #[1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1]

/-- Store one of the three sequence tables. -/
def mkSeq (which : Nat) (tbl : Array FseEntry) (log : Nat)
    (st : SeqTables) : SeqTables :=
  if which == 0 then { st with ll := tbl, llLog := log }
  else if which == 1 then { st with of := tbl, ofLog := log }
  else { st with ml := tbl, mlLog := log }

/-- Decode the four Huffman streams of a literals section. -/
partial def decode4Streams (src : ByteArray) (table : Array (Nat × Nat))
    (maxBits : Nat) (off : Nat) (sizes counts : Array Nat) : Option (Array UInt8) :=
  let rec go (k : Nat) (off : Nat) (acc : Array UInt8) : Option (Array UInt8) :=
    if k == 4 then some acc
    else
      match RBits.init src off (sizes.getD k 0) with
      | none => if counts.getD k 0 == 0 then go (k + 1) off acc else none
      | some br =>
        match hufStream table maxBits br (counts.getD k 0) #[] with
        | none => none
        | some (syms, _) =>
          go (k + 1) (off + sizes.getD k 0) (acc ++ syms.map UInt8.ofNat)
  go 0 off #[]

/-! ## Literals -/

/-- Parse the literals header and (for Huffman blocks) the tree.  Returns
    the literals, the updated Huffman state and the new byte position. -/
def decodeLiterals (st : DState) (src : ByteArray) (ip iend : Nat) :
    Option (Array UInt8 × HufState × Nat) :=
  if ip >= iend then none
  else
    let b0 := bget src ip
    let litType := b0 % 4
    let sizeFormat := b0 / 4 % 4
    if litType ≤ 1 then
      let hdr :=
        if sizeFormat == 0 || sizeFormat == 2 then
          if ip + 1 > iend then none else some (b0 / 8, ip + 1)
        else if sizeFormat == 1 then
          if ip + 2 > iend then none
          else some (b0 / 16 + bget src (ip + 1) * 16, ip + 2)
        else
          if ip + 3 > iend then none
          else some (b0 / 16 + bget src (ip + 1) * 16 + bget src (ip + 2) * 4096,
            ip + 3)
      match hdr with
      | none => none
      | some (litSize, dataOff) =>
        if litType == 0 then
          if dataOff + litSize > iend then none
          else some ((Array.range litSize).map (fun i =>
              UInt8.ofNat (bget src (dataOff + i))), st.huf, dataOff + litSize)
        else
          if dataOff >= iend then none
          else some (Array.replicate litSize (UInt8.ofNat (bget src dataOff)),
            st.huf, dataOff + 1)
    else
      if ip + 3 > iend then none
      else
        let lhc := rdLE32 src ip
        let base :=
          if sizeFormat == 0 || sizeFormat == 1 then
            some (lhc / 16 % 1024, lhc / 16384 % 1024, 3)
          else if sizeFormat == 2 then
            if ip + 4 > iend then none
            else some (lhc / 16 % 16384, lhc / 262144 % 16384, 4)
          else
            if ip + 5 > iend then none
            else some (lhc / 16 % 262144,
              lhc / 4194304 % 1024 + bget src (ip + 4) * 1024, 5)
        match base with
        | none => none
        | some (litSize, litCSize, hdr) =>
          if ip + hdr + litCSize > iend then none
          else
            let treeRes :=
              if litType == 2 then
                match readHufTree src (ip + hdr) litCSize 11 with
                | none => none
                | some (t, mb, used) =>
                  if used > litCSize then none
                  else some ({ table := t, maxBits := mb, valid := true },
                    hdr + used, litCSize - used)
              else if st.huf.valid then
                some (st.huf, hdr, litCSize)
              else none
            match treeRes with
            | none => none
            | some (huf, hdr, litCSize) =>
              let streamOff := ip + hdr
              let single := sizeFormat == 0
              if single then
                match RBits.init src streamOff litCSize with
                | none => none
                | some br =>
                  match hufStream huf.table huf.maxBits br litSize #[] with
                  | none => none
                  | some (syms, _) => some (syms.map UInt8.ofNat, huf, streamOff + litCSize)
              else
                if litSize < 6 || litCSize < 6 then none
                else
                  let s1 := bget src streamOff + bget src (streamOff + 1) * 256
                  let s2 := bget src (streamOff + 2) + bget src (streamOff + 3) * 256
                  let s3 := bget src (streamOff + 4) + bget src (streamOff + 5) * 256
                  if s1 + s2 + s3 > litCSize - 6 then none
                  else
                    let s4 := litCSize - 6 - s1 - s2 - s3
                    let seg := (litSize + 3) / 4
                    let rest := litSize - 3 * seg
                    if rest > seg then none
                    else
                      match decode4Streams src huf.table huf.maxBits
                          (streamOff + 6) #[s1, s2, s3, s4] #[seg, seg, seg, rest] with
                      | none => none
                      | some lits => some (lits, huf, streamOff + litCSize)

/-! ## Sequence Tables -/

/-- Build one sequence table for `mode` (0 predefined, 1 RLE, 2 FSE,
    3 repeat), returning the updated tables and the byte position. -/
def buildSeqTable (st : SeqTables) (which mode : Nat) (src : ByteArray)
    (off : Nat) : Option (SeqTables × Nat) :=
  let maxSym := if which == 0 then 35 else if which == 1 then 31 else 52
  let maxLog := if which == 1 then 8 else 9
  let curLog := if which == 0 then st.llLog else if which == 1 then st.ofLog else st.mlLog
  match mode with
  | 0 =>
    let (dist, log) :=
      if which == 0 then (llDefault, 6)
      else if which == 1 then (ofDefault, 5)
      else (mlDefault, 6)
    match buildDTable dist maxSym log with
    | none => none
    | some tbl => some (mkSeq which tbl log st, off)
  | 1 =>
    if off >= src.size then none
    else
      let sym := bget src off
      if sym > maxSym then none
      else some (mkSeq which #[⟨sym, 0, 0⟩] 0 st, off + 1)
  | 2 =>
    match readNCount src off maxSym maxLog with
    | none => none
    | some nc =>
      match buildDTable nc.counts nc.maxSym nc.log with
      | none => none
      | some tbl => some (mkSeq which tbl nc.log st, off + nc.bits / 8)
  | _ =>
    if curLog > maxLog then none else some (st, off)

/-! ## Sequences -/

/-- Resolve an offset code and update the repeat offsets (RFC 8878
    §3.1.1.5, including the ll0 shift). -/
def resolveOffset (rep : Array Nat) (ofCode extra : Nat) (ll0 : Bool) :
    Array Nat × Nat :=
  let r0 := rep.getD 0 1
  let r1 := rep.getD 1 4
  let r2 := rep.getD 2 8
  if ofCode == 0 then
    let off := if ll0 then r1 else r0
    (if ll0 then #[off, r0, r2] else #[off, r1, r2], off)
  else if ofCode == 1 then
    let code := 1 + (if ll0 then 1 else 0) + extra
    let temp := if code == 3 then r0 - 1 else if code == 2 then r2 else r1
    let rep := if code != 1 then #[temp, r0, r1] else #[temp, r0, r2]
    (rep, temp)
  else
    let off := (1 <<< ofCode) + extra - 3
    (#[off, r0, r1], off)

/-- Overlapping match copy. -/
partial def matchCopy (out : Array UInt8) (offset len : Nat) : Array UInt8 :=
  if len == 0 then out
  else
    let b := out.getD (out.size - offset) 0
    matchCopy (out.push b) offset (len - 1)

/-- Execute the sequences of one block. -/
partial def execSeqs (st : SeqTables) (br : RBits) (llS ofS mlS nseq : Nat)
    (rep : Array Nat) (lits : Array UInt8) (litPos : Nat) (out : Array UInt8)
    (pre window blockMax : Nat) :
    Option (Array UInt8 × Array Nat) :=
  if nseq == 0 then
    if br.overflow || br.remaining != 0 then none
    else some (out ++ lits.extract litPos lits.size, rep)
  else
    let le := st.ll.getD llS ⟨0, 0, 0⟩
    let oe := st.of.getD ofS ⟨0, 0, 0⟩
    let me := st.ml.getD mlS ⟨0, 0, 0⟩
    if le.sym >= 36 || me.sym >= 53 || oe.sym >= 32 then none
    else
      let (ofExtra, br1) := br.read oe.sym
      let (mlE, br2) := br1.read (mlBits.getD me.sym 0)
      let (llE, br3) := br2.read (llBits.getD le.sym 0)
      let ml := mlBase.getD me.sym 0 + mlE
      let ll := llBase.getD le.sym 0 + llE
      let (rep, offset) := resolveOffset rep oe.sym ofExtra (le.sym == 0)
      if br3.overflow then none
      else if litPos + ll > lits.size then none
      else
        let out := out ++ lits.extract litPos (litPos + ll)
        if offset == 0 || offset > pre + out.size then none
        else if offset > window then none
        else
          let out := matchCopy out offset ml
          let litPos := litPos + ll
          if out.size - pre > blockMax then none
          else if nseq == 1 then
            let out := out ++ lits.extract litPos lits.size
            if br3.remaining != 0 then none
            else some (out, rep)
          else
            let (b1, br4) := br3.read le.nb
            let (b2, br5) := br4.read me.nb
            let (b3, br6) := br5.read oe.nb
            let llS := le.base + b1
            let mlS := me.base + b2
            let ofS := oe.base + b3
            if llS >= 1 <<< st.llLog || mlS >= 1 <<< st.mlLog ||
                ofS >= 1 <<< st.ofLog then none
            else execSeqs st br6 llS ofS mlS (nseq - 1) rep lits litPos out
              pre window blockMax

/-! ## Block And Frame Decoding -/

/-- Decode one compressed block, returning the new state and the output
    appended to `out`. -/
def decodeBlock (st : DState) (src : ByteArray) (srcOff srcSize : Nat)
    (out : Array UInt8) (blockMax pre window : Nat) :
    Option (DState × Array UInt8) :=
  let iend := srcOff + srcSize
  match decodeLiterals st src srcOff iend with
  | none => none
  | some (lits, huf, ip) =>
    let st := { st with huf := huf }
    if ip >= iend then
      if lits.size > blockMax then none else some (st, out ++ lits)
    else
      let b0 := bget src ip
      if b0 == 0 then
        if ip + 1 != iend || lits.size > blockMax then none
        else some (st, out ++ lits)
      else
        let hdr? :=
          if b0 < 128 then some (b0, ip + 1)
          else if b0 < 255 then
            if ip + 1 >= iend then none
            else some (((b0 - 128) <<< 8) + bget src (ip + 1), ip + 2)
          else
            if ip + 2 >= iend then none
            else some (bget src (ip + 1) + (bget src (ip + 2) <<< 8) + 0x7F00,
              ip + 3)
        match hdr? with
        | none => none
        | some (nseq, ip) =>
          -- zero sequences in a long count form: as libzstd, the literals only
          if nseq == 0 then
            if ip != iend || lits.size > blockMax then none
            else some (st, out ++ lits)
          else if ip >= iend then none
          else
            let modes := bget src ip
            let ip := ip + 1
            if modes % 4 != 0 then none
            else
              match buildSeqTable st.seq 0 (modes / 64) src ip with
              | none => none
              | some (sq, ip) =>
                match buildSeqTable sq 1 (modes / 16 % 4) src ip with
                | none => none
                | some (sq, ip) =>
                  match buildSeqTable sq 2 (modes / 4 % 4) src ip with
                  | none => none
                  | some (sq, ip) =>
                    match RBits.init src ip (iend - ip) with
                    | none => none
                    | some br =>
                      let (llS, br1) := br.read sq.llLog
                      let (ofS, br2) := br1.read sq.ofLog
                      let (mlS, br3) := br2.read sq.mlLog
                      if br3.overflow || llS >= 1 <<< sq.llLog ||
                          ofS >= 1 <<< sq.ofLog || mlS >= 1 <<< sq.mlLog then none
                      else
                        match execSeqs sq br3 llS ofS mlS nseq st.rep lits 0 out
                            pre window blockMax with
                        | none => none
                        | some (out, rep) =>
                          if out.size - pre > blockMax then none
                          else some ({ st with seq := sq, rep := rep }, out)

/-- XXH64 of a byte array. -/
def xxh64 (data : Array UInt8) (seed : Nat) : Nat :=
  let p1 := 0x9E3779B185EBCA87
  let p2 := 0xC2B2AE3D27D4EB4F
  let p3 := 0x165667B19E3779F9
  let p4 := 0x85EBCA77C2B2AE63
  let p5 := 0x27D4EB2F165667C5
  let mask := 0xFFFFFFFFFFFFFFFF
  let rotl (x r : Nat) := ((x <<< r) ||| (x >>> (64 - r))) &&& mask
  let rnd (acc v : Nat) := (rotl ((acc + v * p2) &&& mask) 31) * p1 &&& mask
  let n := data.size
  let rd (i : Nat) : Nat :=
    (data.getD i 0).toNat + (data.getD (i + 1) 0).toNat * 256 +
      (data.getD (i + 2) 0).toNat * 65536 +
      (data.getD (i + 3) 0).toNat * 16777216 +
      ((data.getD (i + 4) 0).toNat + (data.getD (i + 5) 0).toNat * 256 +
        (data.getD (i + 6) 0).toNat * 65536 +
        (data.getD (i + 7) 0).toNat * 16777216) * 4294967296
  let h0 :=
    if n ≥ 32 then
      let lanes := Id.run do
        let mut v1 := (seed + p1 + p2) &&& mask
        let mut v2 := (seed + p2) &&& mask
        let mut v3 := seed
        let mut v4 := (seed + mask + 1 - p1) &&& mask
        let mut i := 0
        while i + 32 <= n do
          v1 := rnd v1 (rd i)
          v2 := rnd v2 (rd (i + 8))
          v3 := rnd v3 (rd (i + 16))
          v4 := rnd v4 (rd (i + 24))
          i := i + 32
        (v1, v2, v3, v4)
      let (v1, v2, v3, v4) := lanes
      let h := (rotl v1 1 + rotl v2 7 + rotl v3 12 + rotl v4 18) &&& mask
      let h := (h ^^^ rnd 0 v1) * p1 + p4 &&& mask
      let h := (h ^^^ rnd 0 v2) * p1 + p4 &&& mask
      let h := (h ^^^ rnd 0 v3) * p1 + p4 &&& mask
      (h ^^^ rnd 0 v4) * p1 + p4 &&& mask
    else (seed + p5) &&& mask
  let h := (h0 + n) &&& mask
  let (h, i) := Id.run do
    let mut h := h
    let mut i := if n ≥ 32 then (n / 32) * 32 else 0
    while i + 8 <= n do
      h := (rotl (h ^^^ rnd 0 (rd i)) 27) * p1 + p4 &&& mask
      i := i + 8
    (h, i)
  let h :=
    if i + 4 ≤ n then
      (rotl (h ^^^ ((data.getD i 0).toNat + (data.getD (i+1) 0).toNat * 256 +
        (data.getD (i+2) 0).toNat * 65536 + (data.getD (i+3) 0).toNat * 16777216)
        * p1 &&& mask) 23) * p2 + p3 &&& mask
    else h
  let i := if i + 4 ≤ n then i + 4 else i
  let (h, _) := Id.run do
    let mut h := h
    let mut i := i
    while i < n do
      h := (rotl (h ^^^ (data.getD i 0).toNat * p5 &&& mask) 11) * p1 &&& mask
      i := i + 1
    (h, i)
  let h := h ^^^ (h >>> 33)
  let h := h * p2 &&& mask
  let h := h ^^^ (h >>> 29)
  let h := h * p3 &&& mask
  h ^^^ (h >>> 32)

/-- Block loop of a frame. -/
partial def decodeBlocks (st : DState) (src : ByteArray) (ip iend : Nat)
    (out : Array UInt8) (window dstCap : Nat) : Option (DState × Array UInt8) :=
  if ip + 3 > iend then none
  else
    let bh := bget src ip + bget src (ip + 1) * 256 + bget src (ip + 2) * 65536
    let last := bh % 2 == 1
    let typ := bh / 2 % 4
    let bsize := bh / 8
    let ip := ip + 3
    let blockMax := if window < 131072 then window else 131072
    if typ == 3 then none
    else if typ == 0 then
      if ip + bsize > iend || out.size + bsize > dstCap then none
      else
        let out := out ++ (Array.range bsize).map (fun i => uget src (ip + i))
        if last then some (st, out)
        else decodeBlocks st src (ip + bsize) iend out window dstCap
    else if typ == 1 then
      if ip + 1 > iend || out.size + bsize > dstCap then none
      else
        let out := out ++ Array.replicate bsize (uget src ip)
        if last then some (st, out)
        else decodeBlocks st src (ip + 1) iend out window dstCap
    else
      if ip + bsize > iend then none
      else
        match decodeBlock st src ip bsize out blockMax out.size window with
        | none => none
        | some (st, out) =>
          if last then some (st, out)
          else decodeBlocks st src (ip + bsize) iend out window dstCap

/-- Decode one complete zstd frame. -/
def decodeFrame (src : ByteArray) (dstCap : Nat) : Option (Array UInt8) :=
  if src.size < 5 || rdLE32 src 0 != 0xFD2FB528 then none
  else
    let fhd := bget src 4
    if fhd / 8 % 2 == 1 then none
    else
      let fcsFlag := fhd / 64
      let single := fhd / 32 % 2
      let checksum := fhd / 4 % 2
      let didFlag := fhd % 4
      let win? :=
        if single == 1 then some (0, 5)
        else if src.size > 5 then
          let wd := bget src 5
          let base := 2 ^ (10 + wd / 8)
          some (base + base / 8 * (wd % 8), 6)
        else none
      match win? with
      | none => none
      | some (win0, pos) =>
        let didSize := if didFlag == 0 then 0 else if didFlag == 1 then 1
          else if didFlag == 2 then 2 else 4
        if pos + didSize > src.size then none
        else
          let dictId := Id.run do
            let mut id := 0
            for k in [:didSize] do
              id := id + bget src (pos + k) * 2 ^ (8 * k)
            id
          if dictId != 0 then none
          else
            let pos := pos + didSize
            let fcsSize := if fcsFlag == 0 then (if single == 1 then 1 else 0)
              else if fcsFlag == 1 then 2 else if fcsFlag == 2 then 4 else 8
            if pos + fcsSize > src.size then none
            else
              let contentSize := Id.run do
                let mut v := 0
                for k in [:fcsSize] do
                  v := v + bget src (pos + k) * 2 ^ (8 * k)
                if fcsSize == 2 then v + 256 else v
              let window := if single == 1 then contentSize else win0
              let iend := src.size - checksum * 4
              if pos + fcsSize > iend then none
              else
                match decodeBlocks {} src (pos + fcsSize) iend #[] window dstCap with
                | none => none
                | some (_, out) =>
                  if fcsSize != 0 && out.size != contentSize then none
                  else if checksum == 1 then
                    if (xxh64 out 0) % 4294967296 == rdLE32 src iend
                    then some out else none
                  else some out

end NanoZstd
