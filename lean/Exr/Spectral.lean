/-
  TinyEXR - spectral OpenEXR layout (Fichet, Pacanowski, Wilkie:
  "An OpenEXR Layout for Spectral Images", JCGT 10(3), 2021;
  reference implementation github.com/afichet/spectral-exr).

  Channel names (bytes):
    emissive / polarised  "S" s "." wavelength "nm"   s ∈ {0,1,2,3}
    reflective            "T"   "." wavelength "nm"
  with wavelength = digits ["," digits], at least one digit overall.
  The reference reader's regex additionally admits SI prefixes other than
  "n", "Hz" and an exponent; tinyexr (and this model) accept only "nm" and
  no exponent, which is the form every known writer, including the reference
  writer, produces. That narrowing is a documented boundary.

  Header: a string attribute `spectralLayoutVersion` = "1.0"; emissive and
  polarised images carry a string `emissiveUnits`; polarised images carry
  `polarisationHandedness` ∈ {"left","right"}; an optional float `EV`.

  The model has three parts:
  * `parseName` (the C `name_wavelength` / `name_stokes` grammar) and
    `emitName` (the C `exr_spectral_channel_name` writer), with the proved
    round trip `parseName_emitName` and value lemma `emitName_value`;
  * `typeOf` (the C `exr_spectrum_type_of` classifier);
  * `conformance`, a list of layout violations for a parsed header.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Mathlib.Data.Nat.Digits.Lemmas
import Mathlib.Tactic.FinCases
import Exr.Parse

namespace Exr.Spectral

/-! ## Channel-name grammar -/

/-- Kind of a spectral channel: reflective `T`, or Stokes component `S0..S3`. -/
inductive Kind where
  | reflective
  | stokes (n : Fin 4)
  deriving DecidableEq, Repr

/-- A parsed channel name: kind plus the integer and fractional digit
    strings (most significant first, each digit < 10). -/
structure Name where
  kind : Kind
  intDigits : List Nat
  fracDigits : List Nat
  deriving DecidableEq, Repr

def isDigit (c : Nat) : Bool := 48 ≤ c && c ≤ 57

/-- Byte code of a digit value. -/
def digitByte (d : Nat) : Nat := 48 + d

def prefixBytes : Kind → List Nat
  | .reflective => [84, 46]            -- "T."
  | .stokes n => [83, 48 + n.val, 46]  -- "S" n "."

def parsePrefix : List Nat → Option (Kind × List Nat)
  | 84 :: 46 :: r => some (.reflective, r)
  | 83 :: 48 :: 46 :: r => some (.stokes 0, r)
  | 83 :: 49 :: 46 :: r => some (.stokes 1, r)
  | 83 :: 50 :: 46 :: r => some (.stokes 2, r)
  | 83 :: 51 :: 46 :: r => some (.stokes 3, r)
  | _ => none

/-- `"nm"` then end of name. -/
def nmEnd : List Nat := [110, 109]

def parseBody (r : List Nat) : Option (List Nat × List Nat) :=
  let ip := r.takeWhile isDigit
  match r.dropWhile isDigit with
  | 44 :: r2 =>
    let fp := r2.takeWhile isDigit
    if r2.dropWhile isDigit = nmEnd then some (ip.map (· - 48), fp.map (· - 48)) else none
  | r1 => if r1 = nmEnd then some (ip.map (· - 48), []) else none

/-- The strict name grammar shared by the C reader and this model. -/
def parseName (s : List Nat) : Option Name :=
  match parsePrefix s with
  | none => none
  | some (k, r) =>
    match parseBody r with
    | none => none
    | some (i, f) => if i.isEmpty && f.isEmpty then none else some ⟨k, i, f⟩

/-- Big-endian digit value. -/
def digitsValue (ds : List Nat) : Nat := Nat.ofDigits 10 ds.reverse

/-- Wavelength in nm as an exact rational. -/
def Name.wavelength (n : Name) : ℚ :=
  (digitsValue n.intDigits : ℚ) + (digitsValue n.fracDigits : ℚ) / 10 ^ n.fracDigits.length

def Name.stokes : Name → Int
  | ⟨.reflective, _, _⟩ => -1
  | ⟨.stokes s, _, _⟩ => s.val

/-- C acceptance: the grammar plus `wavelength ≤ 1e7` (`EXR_SPECTRAL_MAX_NM`). -/
def acceptName (s : List Nat) : Option Name :=
  match parseName s with
  | some n => if n.wavelength ≤ 10 ^ 7 then some n else none
  | none => none

/-! ## Canonical writer (`exr_spectral_channel_name`) -/

/-- Decimal digits of `n`, most significant first; `[0]` for zero. -/
def decDigits (n : Nat) : List Nat := if n = 0 then [0] else (Nat.digits 10 n).reverse

/-- Six fractional digits, zero padded on the left. -/
def frac6 (f : Nat) : List Nat := List.replicate (6 - (decDigits f).length) 0 ++ decDigits f

/-- `prefix whole "," frac6 "nm"`, as written by tinyexr and the reference
    writer (`std::to_string` of the nm value, `.` replaced by `,`). -/
def emitName (k : Kind) (whole frac : Nat) : List Nat :=
  prefixBytes k ++ (decDigits whole).map digitByte ++ [44] ++ (frac6 frac).map digitByte ++ nmEnd

/-! ### Proofs -/

theorem decDigits_lt (n : Nat) : ∀ d ∈ decDigits n, d < 10 := by
  intro d hd
  unfold decDigits at hd
  split at hd
  · simp at hd; omega
  · rw [List.mem_reverse] at hd
    exact Nat.digits_lt_base (by norm_num) hd

theorem decDigits_ne_nil (n : Nat) : decDigits n ≠ [] := by
  unfold decDigits; split
  · simp
  · rename_i h; simp [Nat.digits_ne_nil_iff_ne_zero, h]

theorem decDigits_value (n : Nat) : digitsValue (decDigits n) = n := by
  unfold digitsValue decDigits; split
  · simp_all
  · simp [Nat.ofDigits_digits]

theorem decDigits_length_le {f : Nat} (hf : f < 10 ^ 6) : (decDigits f).length ≤ 6 := by
  unfold decDigits; split
  · simp
  · simp only [List.length_reverse]
    exact (Nat.digits_length_le_iff (by norm_num) f).2 hf

theorem frac6_length {f : Nat} (hf : f < 10 ^ 6) : (frac6 f).length = 6 := by
  have := decDigits_length_le hf
  simp [frac6]; omega

theorem frac6_lt (f : Nat) : ∀ d ∈ frac6 f, d < 10 := by
  intro d hd
  simp only [frac6, List.mem_append, List.mem_replicate] at hd
  rcases hd with h | h
  · rw [h.2]; norm_num
  · exact decDigits_lt f d h

theorem ofDigits_zeros (l : List Nat) (z : Nat) :
    Nat.ofDigits 10 (l ++ List.replicate z 0) = Nat.ofDigits 10 l := by
  rw [Nat.ofDigits_append]
  have : Nat.ofDigits 10 (List.replicate z 0) = 0 := by
    induction z with
    | zero => rfl
    | succ k ih => simp [List.replicate_succ, Nat.ofDigits_cons, ih]
  simp [this]

theorem frac6_value (f : Nat) : digitsValue (frac6 f) = f := by
  unfold digitsValue frac6
  rw [List.reverse_append, List.reverse_replicate, ofDigits_zeros]
  exact decDigits_value f

private theorem isDigit_byte {d : Nat} (h : d < 10) : isDigit (digitByte d) = true := by
  unfold isDigit digitByte; simp only [Bool.and_eq_true, decide_eq_true_eq]; omega

private theorem takeWhile_digits (ds r : List Nat) (hd : ∀ d ∈ ds, d < 10)
    (hr : ∀ c ∈ r.head?, isDigit c = false) :
    (ds.map digitByte ++ r).takeWhile isDigit = ds.map digitByte ∧
    (ds.map digitByte ++ r).dropWhile isDigit = r := by
  induction ds with
  | nil =>
    cases r with
    | nil => simp
    | cons c r' => simp at hr; simp [hr]
  | cons d ds ih =>
    have h0 : isDigit (digitByte d) = true := isDigit_byte (hd d (by simp))
    have ih' := ih (fun x hx => hd x (by simp [hx]))
    simp [h0, ih'.1, ih'.2]

private theorem map_sub_digitByte (ds : List Nat) : (ds.map digitByte).map (· - 48) = ds := by
  simp [List.map_map, Function.comp_def, digitByte]

/-- The canonical writer's output parses back to its own digits. -/
theorem parseName_emitName (k : Kind) (whole frac : Nat) :
    parseName (emitName k whole frac) = some ⟨k, decDigits whole, frac6 frac⟩ := by
  have h1 := takeWhile_digits (decDigits whole) ([44] ++ (frac6 frac).map digitByte ++ nmEnd)
    (decDigits_lt whole) (by simp [isDigit])
  have h2 := takeWhile_digits (frac6 frac) nmEnd (frac6_lt frac) (by simp [nmEnd, isDigit])
  have hne : (decDigits whole).isEmpty = false := by
    cases h : decDigits whole with
    | nil => exact absurd h (decDigits_ne_nil whole)
    | cons _ _ => rfl
  have body : parseBody ((decDigits whole).map digitByte ++ [44] ++ (frac6 frac).map digitByte ++ nmEnd)
      = some (decDigits whole, frac6 frac) := by
    unfold parseBody
    simp only [List.append_assoc, List.cons_append, List.nil_append] at h1 ⊢
    rw [h1.2]
    simp only [h2.1, h2.2, h1.1, map_sub_digitByte, ite_true]
  cases k with
  | reflective =>
    simp only [List.append_assoc, List.cons_append, List.nil_append] at body
    simp only [emitName, prefixBytes, List.append_assoc, List.cons_append, List.nil_append]
    simp [parseName, parsePrefix, body, hne]
  | stokes n =>
    simp only [List.append_assoc, List.cons_append, List.nil_append] at body
    fin_cases n <;>
      simp [emitName, prefixBytes, parseName, parsePrefix, body, hne, List.cons_append]

/-- The canonical name of `whole + frac/10^6` nm denotes exactly that wavelength. -/
theorem emitName_value (k : Kind) (whole : Nat) {frac : Nat} (hf : frac < 10 ^ 6) :
    ((parseName (emitName k whole frac)).map Name.wavelength) =
      some ((whole : ℚ) + (frac : ℚ) / 10 ^ 6) := by
  rw [parseName_emitName k whole frac]
  simp [Name.wavelength, decDigits_value, frac6_value, frac6_length hf]

/-! ## Header-level model -/

inductive SpecType where
  | none | reflective | emissive | polarised
  deriving DecidableEq, Repr

def SpecType.code : SpecType → Nat
  | .none => 0 | .reflective => 1 | .emissive => 2 | .polarised => 3

/-- Mirrors `exr_spectrum_type_of`: classification by name prefix only. -/
def typeOf (names : List (List Nat)) : SpecType :=
  let refl := names.any fun n => n.take 2 == [84, 46]
  let stok := names.filter fun n => (parsePrefix n).isSome && n.take 2 != [84, 46]
  if refl then .reflective
  else if stok.any (fun n => n.take 2 != [83, 48]) then .polarised
  else if !stok.isEmpty then .emissive
  else .none

def bytesOf (s : String) : List Nat := s.toUTF8.toList.map UInt8.toNat

def findAttr (h : Header) (name : String) : Option RawAttr :=
  h.attrs.find? fun a => a.name.toList.map UInt8.toNat == bytesOf name

def isStringAttr (a : RawAttr) (v : Option String) : Bool :=
  a.typeName.toList.map UInt8.toNat == bytesOf "string" &&
    match v with
    | some s => a.value.toList.map UInt8.toNat == bytesOf s
    | none => true

def channelNames (h : Header) : List (List Nat) :=
  h.channels.map fun c => c.name.toList.map UInt8.toNat

/-- Names that look spectral (`T.`/`S0.`..`S3.` prefix). -/
def looksSpectral (n : List Nat) : Bool := (parsePrefix n).isSome

/-- Spectral layout violations of one header (empty = conformant). -/
def conformance (h : Header) : List String :=
  let names := channelNames h
  let ty := typeOf names
  let spectral := names.filter looksSpectral
  let parsed := spectral.filterMap parseName
  let wlOf (s : Int) := (parsed.filter (·.stokes == s)).map Name.wavelength
  let e1 := match findAttr h "spectralLayoutVersion" with
    | some a => if isStringAttr a (some "1.0") then [] else ["spectralLayoutVersion is not string \"1.0\""]
    | none => ["missing spectralLayoutVersion"]
  let e2 := if spectral.isEmpty then ["no spectral channels"] else []
  let e3 := if parsed.length = spectral.length then [] else ["malformed spectral channel name"]
  let e4 := if ty == .emissive || ty == .polarised then
      match findAttr h "emissiveUnits" with
      | some a => if isStringAttr a none then [] else ["emissiveUnits is not a string"]
      | none => ["missing emissiveUnits"]
    else []
  let e5 := if ty == .polarised then
      (match findAttr h "polarisationHandedness" with
        | some a => if isStringAttr a (some "left") || isStringAttr a (some "right") then []
                    else ["bad polarisationHandedness"]
        | none => ["missing polarisationHandedness"]) ++
      (if [(1 : Int), 2, 3].all (fun s => (wlOf s).mergeSort (· ≤ ·) == (wlOf 0).mergeSort (· ≤ ·))
       then [] else ["Stokes components have different wavelengths"])
    else []
  let e6 := match findAttr h "EV" with
    | some a => if a.typeName.toList.map UInt8.toNat == bytesOf "float" then [] else ["EV is not a float"]
    | none => []
  let e7 := if ty == .polarised || ty == .emissive then
      (if [(0 : Int), 1, 2, 3].all (fun s => (wlOf s).Nodup) then [] else ["duplicate wavelength"])
    else if ty == .reflective then
      (if (wlOf (-1)).Nodup then [] else ["duplicate wavelength"])
    else []
  e1 ++ e2 ++ e3 ++ e4 ++ e5 ++ e6 ++ e7

end Exr.Spectral
