/-
  TinyEXR - verified JPEG XL entropy-model primitives.

  Models the integer-config header (`int_config_parse`), clustered token
  integer expansion (`nj_read_uint`), canonical prefix-code table builder
  (`pfx_build`), prefix-code lookup (`pfx_read`), and simple prefix-code
  header parser (`pfx_parse_simple`) from
  `deps/nanojpxl/src/nanojpxl_entropy.c`.  ANS distribution parsing and
  modular image headers remain separate payload-internal boundaries.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.JxlBits

namespace Exr.JxlEntropy

open Exr Exr.JxlBits

/-- Number of bits needed for a nonnegative integer (`nj_bitlen`, uint32
    domain). -/
def bitlen (x : Nat) : Nat :=
  let rec go : Nat → Nat → Nat
    | 0, _ => 0
    | fuel + 1, v => if v == 0 then 0 else go fuel (v / 2) + 1
  go 64 x

/-- Decoded integer configuration (`nj_int_config`). -/
structure IntConfig where
  splitExponent : Nat
  split : Nat
  msbInToken : Nat
  lsbInToken : Nat
  deriving Repr, DecidableEq

/-- Parse an integer config (`int_config_parse`). -/
def intConfigParse (b : Bytes) (pos logAlphabetSize : Nat) :
    Option (IntConfig × Nat) :=
  let splitBits := bitlen logAlphabetSize
  match readBits b pos splitBits with
  | none => none
  | some (splitExponent, p1) =>
      if splitExponent != logAlphabetSize then
        let msbBits := bitlen splitExponent
        match readBits b p1 msbBits with
        | none => none
        | some (msb, p2) =>
            if msb > splitExponent then none
            else
              match readBits b p2 (bitlen (splitExponent - msb)) with
              | none => none
              | some (lsb, p3) =>
                  if lsb + msb > splitExponent then none
                  else some ({ splitExponent, split := 1 <<< splitExponent,
                               msbInToken := msb, lsbInToken := lsb }, p3)
      else
        some ({ splitExponent, split := 1 <<< splitExponent,
                msbInToken := 0, lsbInToken := 0 }, p1)

/-- Expand a clustered integer token (`nj_read_uint`), truncating to uint32
    like the C return value. -/
def readUint (b : Bytes) (pos : Nat) (cfg : IntConfig) (token : Nat) :
    Option (Nat × Nat) :=
  if token < cfg.split then some (token, pos)
  else
    let msb := cfg.msbInToken
    let lsb := cfg.lsbInToken
    let shift := (token - cfg.split) / 2 ^ (msb + lsb)
    let n := ((cfg.splitExponent % 32) + (shift % 32) + 32 -
              ((msb + lsb) % 32)) % 32
    match readBits b pos n with
    | none => none
    | some (rest, p1) =>
        let lowBits := token % 2 ^ lsb
        let tok := ((token / 2 ^ lsb) % 2 ^ msb) + 2 ^ msb
        let result := (((tok * 2 ^ n + rest) * 2 ^ lsb) + lowBits) % 2 ^ 32
        some (result, p1)

/-- Packed prefix-table entry (`pfx_entry`): `sym | len << 16 | nested << 24`. -/
def pfxEntry (sym len nested : Nat) : Nat :=
  sym + len * 65536 + nested * 16777216

/-- Reverse the low `n` bits of `v`. -/
def reverseBits (v n : Nat) : Nat :=
  let rec go : Nat → Nat → Nat → Nat
    | 0, _, r => r
    | fuel + 1, i, r => go fuel (i + 1) (r * 2 + ((v / 2 ^ i) % 2))
  go n 0 0

/-- Prefix-code history/table (`nj_pfx_hist`), entries stored as packed raw
    `pfx_entry` values. -/
structure PfxHist where
  root : List Nat
  sub : List Nat
  rootBits : Nat
  rootMask : Nat
  subLen : Nat
  singleSymbol : Option Nat
  deriving Repr, DecidableEq

/-- Single-symbol prefix code (`pfx_single_into`). -/
def pfxSingle (sym : Nat) : PfxHist :=
  { root := [pfxEntry sym 0 0], sub := [], rootBits := 0, rootMask := 0,
    subLen := 0, singleSymbol := some sym }

private def fillRootAux (root : Array Nat) (start step rootSize sym len : Nat) :
    Nat → Array Nat
  | 0 => root
  | fuel + 1 =>
      if start < rootSize then
        fillRootAux (root.set! start (pfxEntry sym len 0))
          (start + step) step rootSize sym len fuel
      else root

private def fillSubAux (sub : Array Nat) (off start step subSize sym len : Nat) :
    Nat → Array Nat
  | 0 => sub
  | fuel + 1 =>
      if start < subSize then
        fillSubAux (sub.set! (off + start) (pfxEntry sym len 0))
          off (start + step) step subSize sym len fuel
      else sub

/-- Build the two-level prefix-code lookup tables (`pfx_build`). -/
def pfxBuild (lens : List Nat) : Option PfxHist := Id.run do
  let la := lens.toArray
  let n := la.size
  let mut count := Array.replicate 16 0
  let mut maxLen := 0
  for sym in [0:n] do
    let l := la.getD sym 0
    if l > 15 then return none
    if l != 0 then
      count := count.set! l (count.getD l 0 + 1)
      if l > maxLen then maxLen := l
  if maxLen == 0 then return none
  let mut total := 0
  for len in [1:maxLen + 1] do
    total := total + count.getD len 0 * (1 <<< (15 - len))
  if total != 32768 then return none
  let mut nextCode := Array.replicate 17 0
  let mut code := 0
  for len in [1:maxLen + 1] do
    nextCode := nextCode.set! len code
    code := (code + count.getD len 0) * 2
  let rootBits := if maxLen < 8 then maxLen else 8
  let rootSize := 1 <<< rootBits
  let rootMask := rootSize - 1
  let mut nc := nextCode
  let mut subMax := Array.replicate rootSize 0
  for len in [1:maxLen + 1] do
    for sym in [0:n] do
      if la.getD sym 0 == len then
        let rev := reverseBits (nc.getD len 0) len
        nc := nc.set! len (nc.getD len 0 + 1)
        if len > rootBits then
          let pfxPrefix := rev % rootSize
          if len > subMax.getD pfxPrefix 0 then
            subMax := subMax.set! pfxPrefix len
  let mut subOff := Array.replicate rootSize 0
  let mut subTotal := 0
  for i in [0:rootSize] do
    subOff := subOff.set! i subTotal
    let ml := subMax.getD i 0
    if ml != 0 then subTotal := subTotal + (1 <<< (ml - rootBits))
  let mut root := Array.replicate rootSize 0
  for i in [0:rootSize] do
    let ml := subMax.getD i 0
    if ml != 0 then
      root := root.set! i (pfxEntry (subOff.getD i 0)
        ((1 <<< (ml - rootBits)) - 1) 1)
  let mut sub := Array.replicate subTotal 0
  let mut nc2 := nextCode
  for len in [1:maxLen + 1] do
    for sym in [0:n] do
      if la.getD sym 0 == len then
        let rev := reverseBits (nc2.getD len 0) len
        nc2 := nc2.set! len (nc2.getD len 0 + 1)
        if len ≤ rootBits then
          let step := 1 <<< len
          root := fillRootAux root rev step rootSize sym len (rootSize + 1)
        else
          let pfxPrefix := rev % rootSize
          let hi := rev / rootSize
          let ml := subMax.getD pfxPrefix 0
          let subSize := 1 <<< (ml - rootBits)
          let step := 1 <<< (len - rootBits)
          sub := fillSubAux sub (subOff.getD pfxPrefix 0) hi step subSize
            sym len (subSize + 1)
  return some { root := root.toList, sub := sub.toList, rootBits, rootMask,
                subLen := subTotal, singleSymbol := none }

/-- Decode one prefix-coded symbol (`pfx_read`).  Requires the consumed bits
    to fit in the byte array; caller-side bit-reader error states are rejected
    by the checker/model boundary. -/
def pfxRead (h : PfxHist) (b : Bytes) (pos : Nat) : Option (Nat × Nat) :=
  let peeked := peekBits b pos 15
  let rootSize := 1 <<< h.rootBits
  let idx := if rootSize == 0 then 0 else peeked % rootSize
  let e0 := h.root.getD idx 0
  let e :=
    if e0 / 16777216 != 0 then
      let sym := e0 % 65536
      let mask := (e0 / 65536) % 256
      let subIdx := sym +
        (((peeked / (1 <<< h.rootBits)) % (mask + 1)))
      h.sub.getD subIdx 0
    else e0
  let len := (e / 65536) % 256
  if pos + len ≤ 8 * b.size then some (e % 65536, pos + len) else none

private def readSyms (b : Bytes) (alphabetBits : Nat) :
    Nat → Nat → List Nat → Option (List Nat × Nat)
  | 0, pos, acc => some (acc.reverse, pos)
  | k + 1, pos, acc =>
      match readBits b pos alphabetBits with
      | none => none
      | some (s, pos1) => readSyms b alphabetBits k pos1 (s :: acc)

/-- Parse a simple prefix-code description (`pfx_parse_simple`). -/
def pfxParseSimple (b : Bytes) (pos alphabetSize : Nat) :
    Option (PfxHist × Nat) :=
  let alphabetBits := bitlen (alphabetSize - 1)
  match readBits b pos 2 with
  | none => none
  | some (nsymCode, p1) =>
      let nsym := nsymCode + 1
      if nsym == 1 then
        match readBits b p1 alphabetBits with
        | none => none
        | some (s, p2) =>
            if s ≥ alphabetSize then none else
            some (pfxSingle s, p2)
      else
        match readSyms b alphabetBits nsym p1 [] with
        | none => none
        | some (syms, p2) =>
            if nsym == 4 then
              match readBits b p2 1 with
              | none => none
              | some (sel, p3) =>
                  let codeLens :=
                    if sel == 1 then [1, 2, 3, 3] else [2, 2, 2, 2]
                  if syms.any (fun s => s ≥ alphabetSize) then none
                  else
                    let lens := syms.zip codeLens |>.foldl
                      (fun arr (s, l) =>
                        if s < alphabetSize then arr.set! s l else arr)
                      (Array.replicate alphabetSize 0)
                    match pfxBuild lens.toList with
                    | none => none
                    | some h => some (h, p3)
            else
              let codeLens := if nsym == 2 then [1, 1] else [1, 2, 2]
              if syms.any (fun s => s ≥ alphabetSize) then none
              else
                let lens := syms.zip codeLens |>.foldl
                  (fun arr (s, l) =>
                    if s < alphabetSize then arr.set! s l else arr)
                  (Array.replicate alphabetSize 0)
                match pfxBuild lens.toList with
                | none => none
                | some h => some (h, p2)

/-- Code-length-code order in complex prefix headers (`pfx_code_length_order`). -/
def pfxCodeLengthOrder : List Nat :=
  [1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15]

private def readU32ConstSel (b : Bytes) (pos : Nat)
    (c0 c1 c2 c3 : Nat) : Option (Nat × Nat) :=
  match readBits b pos 2 with
  | none => none
  | some (sel, p1) =>
      let v := match sel with | 0 => c0 | 1 => c1 | 2 => c2 | _ => c3
      some (v, p1)

/-- Parse a complex prefix-code description (`pfx_parse_complex`). -/
def pfxParseComplex (b : Bytes) (pos alphabetSize hskip : Nat) :
    Option (PfxHist × Nat) := Id.run do
  let mut clcl := Array.replicate 18 0
  let mut bitacc := 0
  let mut nonzeroCount := 0
  let mut nonzeroSym := 0
  let mut i := hskip
  let mut pos := pos
  let mut done := false
  while i < 18 && !done do
    let idx := pfxCodeLengthOrder.getD i 0
    let (base, p1) ← match readU32ConstSel b pos 0 4 3 8 with
      | none => return none
      | some v => v
    pos := p1
    let len ←
      if base == 8 then
        let (f1, p2) ← match readBits b pos 1 with
          | none => return none
          | some v => v
        pos := p2
        if f1 == 1 then
          let (f2, p3) ← match readBits b pos 1 with
            | none => return none
            | some v => v
          pos := p3
          pure (if f2 == 1 then 5 else 1)
        else pure 2
      else pure base
    clcl := clcl.set! idx len
    if len != 0 then
      nonzeroCount := nonzeroCount + 1
      nonzeroSym := idx
      bitacc := bitacc + (32 / 2 ^ len)
      if bitacc == 32 then done := true
      else if bitacc > 32 then return none
    i := i + 1
  let clh ←
    if nonzeroCount == 1 then
      pure (pfxSingle nonzeroSym)
    else if bitacc != 32 then
      return none
    else
      match pfxBuild clcl.toList with
      | none => return none
      | some h => pure h
  let mut lens := Array.replicate alphabetSize 0
  let mut repeatCount := 0
  let mut repeatSym := 0
  let mut prevSym := 8
  let mut lastNonzeroSym := 8
  let mut lastRepeatCount := 0
  bitacc := 0
  let mut j := 0
  let mut done2 := false
  while j < alphabetSize && !done2 do
    if repeatCount > 0 then
      lens := lens.set! j repeatSym
      repeatCount := repeatCount - 1
    else
      let (sym, p2) ← match pfxRead clh b pos with
        | none => return none
        | some v => v
      pos := p2
      if sym == 0 then
        pure ()
      else if sym <= 15 then
        lens := lens.set! j sym
        lastNonzeroSym := sym
      else if sym == 16 then
        let (rv, p3) ← match readBits b pos 2 with
          | none => return none
          | some v => v
        pos := p3
        repeatCount := rv + 3
        if prevSym == 16 then
          repeatCount := repeatCount + lastRepeatCount * 3 - 8
          lastRepeatCount := lastRepeatCount + repeatCount
        else
          lastRepeatCount := repeatCount
        repeatSym := lastNonzeroSym
        lens := lens.set! j repeatSym
        repeatCount := repeatCount - 1
      else
        let (rv, p3) ← match readBits b pos 3 with
          | none => return none
          | some v => v
        pos := p3
        repeatCount := rv + 3
        if prevSym == 17 then
          repeatCount := repeatCount + lastRepeatCount * 7 - 16
          lastRepeatCount := lastRepeatCount + repeatCount
        else
          lastRepeatCount := repeatCount
        repeatSym := 0
        lens := lens.set! j repeatSym
        repeatCount := repeatCount - 1
      prevSym := sym
    let li := lens.getD j 0
    if li != 0 then
      let shift := if li >= 15 then 0 else 15 - li
      bitacc := bitacc + 2 ^ shift
      if bitacc > 32768 then return none
      if bitacc == 32768 && repeatCount == 0 then done2 := true
    j := j + 1
  if bitacc != 32768 || repeatCount > 0 then return none
  match pfxBuild lens.toList with
  | none => return none
  | some h => return some (h, pos)

/-- Full prefix-code description parser (`pfx_parse`): single alphabet,
    simple headers (`hskip == 1`) and complex headers. -/
def pfxParse (b : Bytes) (pos alphabetSize : Nat) :
    Option (PfxHist × Nat) :=
  if alphabetSize == 1 then some (pfxSingle 0, pos)
  else if alphabetSize > 32768 then none
  else
    match readBits b pos 2 with
    | none => none
    | some (hskip, p1) =>
        if hskip == 1 then pfxParseSimple b p1 alphabetSize
        else pfxParseComplex b p1 alphabetSize hskip

theorem bitlen_zero : bitlen 0 = 0 := by decide

theorem pfxParse_single_alphabet (b : Bytes) (pos : Nat) :
    pfxParse b pos 1 = some (pfxSingle 0, pos) := by
  simp [pfxParse]

theorem readUint_below_split (b : Bytes) (pos : Nat) (cfg : IntConfig)
    (token : Nat) (h : token < cfg.split) :
    readUint b pos cfg token = some (token, pos) := by
  unfold readUint
  simp [h]

theorem pfxSingle_singleSymbol (sym : Nat) :
    (pfxSingle sym).singleSymbol = some sym := rfl

theorem pfxSingle_rootBits (sym : Nat) :
    (pfxSingle sym).rootBits = 0 := rfl

theorem pfxEntry_zero_len (sym : Nat) : pfxEntry sym 0 0 = sym := by
  unfold pfxEntry
  omega

end Exr.JxlEntropy
