/-
  nanojpxl - model of the encoder (src/nanojpxl_encode.c), byte for byte:
  gradient predictor, one-leaf MA tree, prefix codes, run-length LZ77 and, when
  it is smaller, a palette over the sample values.

  Proved: the residual transform is undone for any causal predictor, also with
  32-bit wraparound, every 32-bit pattern survives its signed reading, run
  expansion undoes the run-length tokens, and a prefix-free code decodes what
  it encodes. Not proved: that the canonical code built from the lengths is
  prefix-free (the checker tests it on every vector), nor
  `decode (encode img) = img`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import NanoJpxl.Modular

namespace NanoJpxl.Enc

open NanoJpxl

/-! ## Residuals -/

/-- Residuals of `vs` after the history `hist`, for a predictor that sees only
    what came before. -/
def residuals (p : List Int → Int) (hist : List Int) : List Int → List Nat
  | [] => []
  | v :: vs => packSigned (v - p hist) :: residuals p (hist ++ [v]) vs

def reconstruct (p : List Int → Int) (hist : List Int) : List Nat → List Int
  | [] => []
  | r :: rs =>
    let v := p hist + unpackSigned r
    v :: reconstruct p (hist ++ [v]) rs

theorem reconstruct_residuals (p : List Int → Int) (hist vs : List Int) :
    reconstruct p hist (residuals p hist vs) = vs := by
  induction vs generalizing hist with
  | nil => rfl
  | cons v vs ih =>
    have h : p hist + (v - p hist) = v := by omega
    simp only [residuals, reconstruct, unpackSigned_packSigned, h, ih]

/-! ## Residuals of 32-bit patterns

Float samples are their bit patterns, read as signed 32-bit integers. The
differences wrap. -/

def residuals32 (p : List Int → Int) (hist : List Int) : List Int → List Nat
  | [] => []
  | v :: vs => packSigned (wrap32 (v - p hist)) :: residuals32 p (hist ++ [v]) vs

def reconstruct32 (p : List Int → Int) (hist : List Int) : List Nat → List Int
  | [] => []
  | r :: rs =>
    let v := wrap32 (p hist + unpackSigned r)
    v :: reconstruct32 p (hist ++ [v]) rs

def Fits32 (v : Int) : Prop := -2147483648 ≤ v ∧ v < 2147483648

theorem wrap32_add_wrap32_sub {p v : Int} (h : Fits32 v) :
    wrap32 (p + wrap32 (v - p)) = v := by
  unfold Fits32 at h
  unfold wrap32
  omega

theorem reconstruct32_residuals32 (p : List Int → Int) (hist vs : List Int)
    (hv : ∀ v ∈ vs, Fits32 v) :
    reconstruct32 p hist (residuals32 p hist vs) = vs := by
  induction vs generalizing hist with
  | nil => rfl
  | cons v vs ih =>
    have h := wrap32_add_wrap32_sub (p := p hist) (hv v (by simp))
    simp only [residuals32, reconstruct32, unpackSigned_packSigned, h,
      ih _ fun w hw => hv w (by simp [hw])]

/-- A bit pattern as the signed integer the codec works on. -/
def toSigned32 (u : Nat) : Int := wrap32 (Int.ofNat u)

theorem toSigned32_fits (u : Nat) : Fits32 (toSigned32 u) := by
  unfold Fits32 toSigned32 wrap32
  omega

/-- Every pattern comes back, whatever float it stands for. -/
theorem toSigned32_emod {u : Nat} (h : u < 4294967296) :
    (toSigned32 u % 4294967296).toNat = u := by
  unfold toSigned32 wrap32
  simp only [Int.ofNat_eq_natCast]
  omega

/-! ## Run-length tokens -/

inductive Tok where
  | lit (v : Nat)
  | copy (len : Nat)
  deriving Repr, DecidableEq

/-- Shortest run worth a copy. -/
def minRun : Nat := 4

def runLength (p : Nat) (l : List Nat) : Nat := (l.takeWhile (· == p)).length

def rle (prev : Option Nat) (l : List Nat) : List Tok :=
  match l with
  | [] => []
  | v :: rest =>
    let run := if prev = some v then runLength v (v :: rest) else 0
    if _h : minRun ≤ run then .copy run :: rle prev ((v :: rest).drop run)
    else .lit v :: rle (some v) rest
termination_by l.length
decreasing_by
  all_goals simp only [List.length_drop, List.length_cons, minRun] at *
  all_goals omega

def expand (prev : Option Nat) : List Tok → List Nat
  | [] => []
  | .lit v :: ts => v :: expand (some v) ts
  | .copy n :: ts => List.replicate n (prev.getD 0) ++ expand prev ts

theorem replicate_runLength (v : Nat) (l : List Nat) :
    List.replicate (runLength v l) v ++ l.drop (runLength v l) = l := by
  unfold runLength
  induction l with
  | nil => rfl
  | cons a tl ih =>
    by_cases h : a = v
    · subst h
      simp [List.replicate_succ, ih]
    · simp [h]

theorem expand_rle (prev : Option Nat) (l : List Nat) :
    expand prev (rle prev l) = l := by
  induction hn : l.length using Nat.strongRecOn generalizing prev l with
  | ind n ih =>
    cases l with
    | nil => simp [rle, expand]
    | cons v rest =>
      rw [rle]
      by_cases hp : prev = some v
      · by_cases hr : minRun ≤ runLength v (v :: rest)
        · rw [ite_eq_left hp, dite_eq_left hr, expand]
          have hlen : ((v :: rest).drop (runLength v (v :: rest))).length < n := by
            simp only [minRun] at hr
            simp only [List.length_drop, List.length_cons] at hn ⊢
            omega
          rw [ih _ hlen _ _ rfl, hp, Option.getD_some]
          exact replicate_runLength v (v :: rest)
        · rw [ite_eq_left hp, dite_eq_right hr, expand,
            ih rest.length (by simp at hn; omega) _ _ rfl]
      · rw [ite_eq_right hp, dite_eq_right (by simp [minRun]), expand,
          ih rest.length (by simp at hn; omega) _ _ rfl]

/-! ## Prefix codes -/

/-- No codeword is a prefix of another symbol's codeword. -/
def PrefixFree (code : Nat → List Bool) (syms : List Nat) : Prop :=
  ∀ a ∈ syms, ∀ b ∈ syms, code a <+: code b → a = b

def decodeOne (code : Nat → List Bool) (syms : List Nat) (bs : List Bool) :
    Option (Nat × List Bool) :=
  (syms.find? fun s => (code s).isPrefixOf bs).map fun s => (s, bs.drop (code s).length)

theorem decodeOne_code {code : Nat → List Bool} {syms : List Nat}
    (hf : PrefixFree code syms) {s : Nat} (hs : s ∈ syms) (rest : List Bool) :
    decodeOne code syms (code s ++ rest) = some (s, rest) := by
  unfold decodeOne
  have hex : (syms.find? fun t => (code t).isPrefixOf (code s ++ rest)).isSome := by
    rw [List.find?_isSome]
    exact ⟨s, hs, by simp⟩
  obtain ⟨t, ht⟩ := Option.isSome_iff_exists.1 hex
  have htm := List.mem_of_find?_eq_some ht
  have htp : code t <+: code s ++ rest := by
    have := List.find?_some ht
    simpa using this
  have hsp : code s <+: code s ++ rest := List.prefix_append _ _
  have hts : t = s := by
    rcases Nat.le_total (code t).length (code s).length with h | h
    · exact hf t htm s hs (List.prefix_of_prefix_length_le htp hsp h)
    · exact (hf s hs t htm (List.prefix_of_prefix_length_le hsp htp h)).symm
  rw [ht]
  simp [hts]

def decodeMany (code : Nat → List Bool) (syms : List Nat) :
    Nat → List Bool → Option (List Nat × List Bool)
  | 0, bs => some ([], bs)
  | n + 1, bs => do
    let (s, bs) ← decodeOne code syms bs
    let (ss, bs) ← decodeMany code syms n bs
    some (s :: ss, bs)

/-- A prefix-free code decodes what it encodes. -/
theorem decodeMany_encode {code : Nat → List Bool} {syms : List Nat}
    (hf : PrefixFree code syms) (msg : List Nat) (hm : ∀ s ∈ msg, s ∈ syms)
    (rest : List Bool) :
    decodeMany code syms msg.length (msg.flatMap code ++ rest) = some (msg, rest) := by
  induction msg with
  | nil => rfl
  | cons s ms ih =>
    have hs : s ∈ syms := hm s (by simp)
    have := ih (fun t ht => hm t (by simp [ht]))
    simp [decodeMany, List.append_assoc, decodeOne_code hf hs, this]

/-! ## The encoder -/

abbrev Writer := Array Bool

def put (w : Writer) (v n : Nat) : Writer := w ++ (bitsOf v n).toArray

def pad (w : Writer) : Writer := w ++ Array.replicate ((8 - w.size % 8) % 8) false

def group : Nat := 256
def lzSymbol : Nat := 224
def lzMin : Nat := 3
def nsym : Nat := 272
def maxColours : Nat := 16384
def maxLen : Nat := 15

/-- Index and weight of the two lightest live nodes; ties go to the older. -/
def twoLightest (weight : Array Nat) (dead : Array Bool) : Nat × Nat := Id.run do
  let mut a : Option Nat := none
  let mut b : Option Nat := none
  for k in [0:weight.size] do
    if dead[k]! then continue
    match a with
    | none => a := some k
    | some x =>
      if weight[k]! < weight[x]! then
        b := some x
        a := some k
      else
        match b with
        | none => b := some k
        | some y => if weight[k]! < weight[y]! then b := some k
  return (a.getD 0, b.getD 0)

/-- Depth of every used symbol in the Huffman tree of the scaled counts. -/
def treeDepths (count : Array Nat) (scale : Nat) : Array (Nat × Nat) := Id.run do
  let mut weight : Array Nat := #[]
  let mut dead : Array Bool := #[]
  let mut leaf : Array Nat := #[]
  for i in [0:count.size] do
    if count[i]! == 0 then continue
    weight := weight.push (max (count[i]! / 2 ^ scale) 1)
    dead := dead.push false
    leaf := leaf.push i
  let used := leaf.size
  if used < 2 then return #[]
  let mut parent : Array Nat := Array.replicate (2 * used) 0
  for _ in [0:used - 1] do
    let (a, b) := twoLightest weight dead
    let node := weight.size
    weight := weight.push (weight[a]! + weight[b]!)
    dead := (dead.set! a true).set! b true |>.push false
    parent := (parent.set! a node).set! b node
  let root := weight.size - 1
  let mut out := #[]
  for i in [0:used] do
    let mut k := i
    let mut d := 0
    for _ in [0:2 * used] do
      if k == root then break
      k := parent[k]!
      d := d + 1
    out := out.push (leaf[i]!, d)
  return out

def codeLengths (count : Array Nat) : Array Nat := Id.run do
  let mut len := Array.replicate count.size 0
  for scale in [0:64] do
    let depths := treeDepths count scale
    if depths.all (·.2 ≤ maxLen) then
      for (s, d) in depths do
        len := len.set! s d
      break
  return len

/-- Canonical codewords, most significant bit first. -/
def canonical (len : Array Nat) : Array (List Bool) := Id.run do
  let mut count := Array.replicate (maxLen + 1) 0
  for l in len do
    if l > 0 then count := count.set! l (count[l]! + 1)
  let mut next := Array.replicate (maxLen + 1) 0
  let mut c := 0
  for l in [1:maxLen + 1] do
    c := (c + count[l - 1]!) * 2
    next := next.set! l c
  let mut code := Array.replicate len.size ([] : List Bool)
  for i in [0:len.size] do
    let l := len[i]!
    if l == 0 then continue
    let v := next[l]!
    next := next.set! l (v + 1)
    code := code.set! i (bitsOf v l).reverse
  return code

structure Huff where
  alphabet : Nat
  used : Nat
  only : Nat
  len : Array Nat
  code : Array (List Bool)

def Huff.build (count : Array Nat) : Huff := Id.run do
  let mut alphabet := 1
  let mut used := 0
  let mut only := 0
  for i in [0:count.size] do
    if count[i]! == 0 then continue
    alphabet := i + 1
    only := i
    used := used + 1
  let len := codeLengths count
  return { alphabet, used, only, len, code := canonical len }

def putSymbol (w : Writer) (h : Huff) (s : Nat) : Writer :=
  if h.used > 1 then w ++ h.code[s]!.toArray else w

def putAlphabetSize (w : Writer) (n : Nat) : Writer :=
  if n == 1 then put w 0 1
  else
    let b := (n - 1).log2
    put (put (put w 1 1) b 4) (n - 1 - 2 ^ b) b

def codeLengthOrder : List Nat := [1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15]

def putPrefixCode (w : Writer) (h : Huff) : Writer := Id.run do
  if h.alphabet == 1 then return w
  if h.used ≤ 1 then
    return put (put (put w 1 2) 0 2) h.only ((h.alphabet - 1).log2 + 1)
  let mut w := put w 0 2
  for o in codeLengthOrder do
    w := put w (if o < 16 then 1 else 0) 2
  let mut space := 0
  for i in [0:h.alphabet] do
    if space ≥ 2 ^ maxLen then break
    let l := h.len[i]!
    w := w ++ (bitsOf l 4).reverse.toArray
    if l > 0 then space := space + 2 ^ (maxLen - l)
  return w

structure Tile where
  data : Array Int
  width : Nat

/-- Packed gradient residuals of a tile divided by `2 ^ shift`, in scan order. -/
def tileResiduals (shift : Nat) (t : Tile) : List Nat :=
  (List.range t.data.size).map fun i =>
    let nb := neighbours t.data t.width (i % t.width) (i / t.width)
    packSigned (wrap32 (t.data[i]! - gradient nb.n nb.w nb.nw)) / 2 ^ shift

/-- Entropy symbol, raw bit count and raw bits of a token. -/
def symbol : Tok → Nat × Nat × Nat
  | .lit v => literalToken v
  | .copy n =>
    let (t, nbits, extra) := lengthToken (n - lzMin)
    (lzSymbol + t, nbits, extra)

def tileSymbols (shift : Nat) (t : Tile) : List (Nat × Nat × Nat) :=
  (rle none (tileResiduals shift t)).map symbol

/-- The number of low zero bits all samples share, at most 15. -/
def commonShift (px : Array Nat) : Nat :=
  let all := px.foldl (· ||| ·) 0
  if all == 0 then 0
  else ((List.range 15).find? fun s => all / 2 ^ s % 2 == 1).getD 15

/-- Shifting a packed residual divides the residual, when it is a multiple. -/
theorem packSigned_mul_div (e : Int) (s : Nat) :
    packSigned (e * 2 ^ s) / 2 ^ s = packSigned e := by
  have hn : 0 < 2 ^ s := Nat.two_pow_pos s
  have hc : (2 : Int) ^ s = ((2 ^ s : Nat) : Int) := by simp
  rw [hc]
  unfold packSigned
  cases e with
  | ofNat n =>
    have h : (Int.ofNat n * ((2 ^ s : Nat) : Int)) = ((n * 2 ^ s : Nat) : Int) := by
      simp
    have hz : (0 : Int) ≤ Int.ofNat n := Int.natCast_nonneg n
    have hm : (0 : Int) ≤ ((n * 2 ^ s : Nat) : Int) := Int.natCast_nonneg _
    rw [h, ite_eq_left hm, ite_eq_left hz, Int.toNat_natCast,
      show (Int.ofNat n).toNat = n from rfl, ← Nat.mul_assoc, Nat.mul_div_cancel _ hn]
  | negSucc n =>
    have h : (Int.negSucc n * ((2 ^ s : Nat) : Int)) = -(((n + 1) * 2 ^ s : Nat) : Int) := by
      rw [Int.negSucc_eq]
      simp [Int.neg_mul]
    have hpos : 0 < (n + 1) * 2 ^ s := Nat.mul_pos (by omega) hn
    have hm : ¬ (0 : Int) ≤ -(((n + 1) * 2 ^ s : Nat) : Int) := by omega
    have hz : ¬ (0 : Int) ≤ Int.negSucc n := by omega
    have hz2 : (-(Int.negSucc n)).toNat = n + 1 := by omega
    rw [h, ite_eq_right hm, ite_eq_right hz, Int.neg_neg, Int.toNat_natCast, hz2]
    have e1 : 2 * ((n + 1) * 2 ^ s) - 1 = (2 ^ s - 1) + (2 * (n + 1) - 1) * 2 ^ s := by
      have h1 : (2 * (n + 1) - 1) * 2 ^ s = 2 * (n + 1) * 2 ^ s - 2 ^ s := by
        rw [Nat.sub_mul, Nat.one_mul]
      have h2 : 2 ^ s ≤ 2 * (n + 1) * 2 ^ s := Nat.le_mul_of_pos_left _ (by omega)
      rw [h1, ← Nat.mul_assoc]
      omega
    rw [e1, Nat.add_mul_div_right _ _ hn, Nat.div_eq_of_lt (Nat.sub_lt hn (by omega)),
      Nat.zero_add]

def putTile (w : Writer) (h : Huff) (syms : List (Nat × Nat × Nat)) : Writer :=
  syms.foldl (init := w) fun w (s, nbits, extra) => put (putSymbol w h s) extra nbits

def putU32Size (w : Writer) (v : Nat) : Writer :=
  let x := v - 1
  if x < 2 ^ 9 then put (put w 0 2) x 9
  else if x < 2 ^ 13 then put (put w 1 2) x 13
  else put (put w 2 2) x 18

/-- A list of (value, bit count) fields. -/
def putFields (w : Writer) (fs : List (Nat × Nat)) : Writer :=
  fs.foldl (init := w) fun w (v, n) => put w v n

def putHeaders (w : Writer) (width height : Nat) (type : SampleType) : Writer :=
  let w := putFields w [(0x0aff, 16), (0, 1)]
  let w := putU32Size w height
  let w := putU32Size (put w 0 3) width
  -- image metadata: gray, D65, linear
  let w := putFields w [(0, 1), (0, 1)]
  let w := match type with
    | .uint16 => putFields w [(0, 1), (3, 2), (15, 6)]
    | .float16 => putFields w [(1, 1), (1, 2), (4, 4)]
    | .float32 => putFields w [(1, 1), (0, 2), (7, 4)]
  let w := putFields w [(0, 1), (0, 2), (0, 1),
    (0, 1), (0, 1), (1, 2), (1, 2), (0, 1), (2, 2), (6, 4), (1, 2), (0, 2), (1, 1)]
  -- frame header: one Modular frame, groups of 256, no filters
  putFields (pad w) [(0, 1), (0, 2), (1, 1), (0, 2), (0, 1), (0, 2), (1, 2), (0, 2), (0, 1),
    (0, 2), (1, 1), (0, 2), (0, 1), (0, 1), (0, 2), (0, 2), (0, 2)]

/-- Stream header: global tree, default weighted predictor, and the palette
    transform for `colours` entries. -/
def putStreamHeader (w : Writer) (colours : Option Nat) : Writer :=
  let w := putFields w [(1, 1), (1, 1)]
  match colours with
  | none => put w 0 2
  | some n =>
    let w := putFields w [(1, 2), (1, 2), (0, 2), (0, 3), (0, 2)]
    let w :=
      if n < 256 then putFields w [(0, 2), (n, 8)]
      else if n < 1280 then putFields w [(1, 2), (n - 256, 10)]
      else if n < 5376 then putFields w [(2, 2), (n - 1280, 12)]
      else putFields w [(3, 2), (n - 5376, 16)]
    putFields w [(0, 2), (0, 4)]

/-- The code of the tree and its one leaf: gradient predictor, offset 0,
    multiplier `2 ^ shift`. -/
def putTree (w : Writer) (shift : Nat) : Writer :=
  let top := max shift 5
  let width := top.log2 + 1
  let extra := shift != 0 && shift != 5
  let w := putFields w [(0, 1), (1, 1), (0, 2), (1, 1), (4, 4), (0, 3), (0, 3)]
  let w := putAlphabetSize w (top + 1)
  let w := putFields w [(1, 2), (if extra then 2 else 1, 2), (0, width), (5, width)]
  if extra then
    putFields w [(shift, width), (0, 1), (if shift < 5 then 3 else 1, 2), (0, 1),
      (if shift < 5 then 1 else 3, 2), (0, 1)]
  else
    putFields w [(0, 1), (1, 1), (0, 1), (if shift == 5 then 1 else 0, 1), (0, 1)]

def putGlobal (w : Writer) (h : Huff) (colours : Option Nat) (shift : Nat) : Writer :=
  let w := putTree (putFields w [(1, 1), (1, 1)]) shift
  let w := putFields w [
    -- code of the residuals: LZ77 and two clusters
    (1, 1), (0, 2), (0, 2), (4, 4), (0, 3), (0, 3), (1, 1), (1, 2), (0, 1), (1, 1),
    (1, 1), (4, 4), (2, 3), (0, 2), (4, 4), (0, 3), (0, 3)]
  let w := putAlphabetSize (putAlphabetSize w h.alphabet) 2
  let w := putPrefixCode w h
  -- distances: always the previous value
  putStreamHeader (putFields w [(1, 2), (0, 2), (1, 1)]) colours

def putTocSize (w : Writer) (v : Nat) : Writer :=
  if v < 1024 then put (put w 0 2) v 10
  else if v < 17408 then put (put w 1 2) (v - 1024) 14
  else if v < 4211712 then put (put w 2 2) (v - 17408) 22
  else put (put w 3 2) (v - 4211712) 30

def tileAt (px : Array Nat) (width height nx g : Nat) : Tile := Id.run do
  -- the patterns of 32-bit floats are signed; smaller ones are unchanged
  let x0 := (g % nx) * group
  let y0 := (g / nx) * group
  let w := min (width - x0) group
  let h := min (height - y0) group
  let mut data := Array.mkEmpty (w * h)
  for y in [0:h] do
    for x in [0:w] do
      data := data.push (toSigned32 px[(y0 + y) * width + x0 + x]!)
  return { data, width := w }

/-! ### Palette -/

/-- The sample values that occur, ascending. -/
def colourTable (px : Array Nat) : Array Nat := Id.run do
  let mut used := Array.replicate 65536 false
  for v in px do
    used := used.set! v true
  let mut table := #[]
  for v in [0:65536] do
    if used[v]! then table := table.push v
  return table

/-- Each sample replaced by its rank among the values. -/
def ranks (table px : Array Nat) : Array Nat := Id.run do
  let mut rank := Array.replicate 65536 0
  for i in [0:table.size] do
    rank := rank.set! table[i]! i
  return px.map (rank[·]!)

/-- The table is a one-row channel predicted by the previous value. -/
def tableSymbols (table : Array Nat) : List (Nat × Nat × Nat) :=
  (residuals (fun hist => hist.getLast?.getD 0) [] (table.toList.map Int.ofNat)).map
    literalToken

def fileHead : List UInt8 :=
  [0, 0, 0, 0x0c, 0x4a, 0x58, 0x4c, 0x20, 0x0d, 0x0a, 0x87, 0x0a,
   0, 0, 0, 0x14, 0x66, 0x74, 0x79, 0x70, 0x6a, 0x78, 0x6c, 0x20,
   0, 0, 0, 0, 0x6a, 0x78, 0x6c, 0x20,
   0, 0, 0, 0x09, 0x6a, 0x78, 0x6c, 0x6c, 10]

def be32 (v : Nat) : List UInt8 :=
  [UInt8.ofNat (v / 2 ^ 24), UInt8.ofNat (v / 2 ^ 16), UInt8.ofNat (v / 2 ^ 8), UInt8.ofNat v]

structure Encoded where
  file : ByteArray
  code : Huff

/-- The codestream; with a `table` the samples are already ranks. -/
def codestream (type : SampleType) (width height : Nat) (px : Array Nat)
    (table : Option (Array Nat)) :
    List UInt8 × Huff := Id.run do
  let nx := (width + group - 1) / group
  let ny := (height + group - 1) / group
  let lfGroups := (((width + 7) / 8 + group - 1) / group) *
    (((height + 7) / 8 + group - 1) / group)
  let groups := nx * ny
  let shift := if table.isSome then 0 else commonShift px
  let tiles := (Array.range groups).map fun g =>
    tileSymbols shift (tileAt px width height nx g)
  let head := (table.map tableSymbols).getD []
  let mut count := Array.replicate nsym 0
  for (s, _, _) in head do
    count := count.modify s (· + 1)
  for t in tiles do
    for (s, _, _) in t do
      count := count.modify s (· + 1)
  let h := Huff.build count
  let single := groups == 1
  let global := putTile (putGlobal #[] h (table.map (·.size)) shift) h head
  let global := pad (if single then putTile global h tiles[0]! else global)
  let sections := if single then #[] else
    tiles.map fun t => pad (putTile (putStreamHeader #[] none) h t)
  let mut w := pad (put (putHeaders #[] width height type) 0 1)
  w := putTocSize w (global.size / 8)
  if !single then
    for _ in [0:lfGroups + 1] do
      w := putTocSize w 0
    for s in sections do
      w := putTocSize w (s.size / 8)
  w := pad w ++ global
  for s in sections do
    w := w ++ s
  return (packBytes w.toList, h)

/-- Encode `width` × `height` samples (row major); floats as bit patterns.
    Only 16-bit samples can use a palette. -/
def encodeWith (width height : Nat) (px : Array Nat)
    (type : SampleType := .uint16) : Encoded := Id.run do
  let table := if type == .float32 then #[] else colourTable px
  let mut best := codestream type width height px none
  if type != .float32 && table.size ≤ maxColours && table.size * 4 ≤ width * height then
    let ranked := codestream type width height (ranks table px) (some table)
    if ranked.1.length < best.1.length then best := ranked
  let (stream, h) := best
  let file := fileHead ++ be32 (stream.length + 8) ++ [0x6a, 0x78, 0x6c, 0x63] ++ stream
  return { file := ⟨file.toArray⟩, code := h }

def encode (width height : Nat) (px : Array Nat) (type : SampleType := .uint16) :
    ByteArray :=
  (encodeWith width height px type).file

/-- Is the generated code prefix-free? (Tested per vector, not proved.) -/
def Huff.check (h : Huff) : Bool :=
  let syms := (List.range h.len.size).filter fun i => h.len[i]! > 0
  h.used ≤ 1 || syms.all fun a => syms.all fun b =>
    a == b || !(h.code[a]!.isPrefixOf h.code[b]!)

end NanoJpxl.Enc
