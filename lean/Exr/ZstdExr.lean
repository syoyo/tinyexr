/-
  TinyEXR - OpenEXR ZSTD chunk layout (compression 13).

  Wire layout (exr_zstd_exr.c):
    header: u64 magic "zstd-exr", u32 format (1|2), u32 flags, u64 frame size
    inner stream: optional segment 0 (16-bit samples), optional segment 1
                  (32-bit samples); each segment is a u64 byte length followed
                  by byte planes (all low bytes, then next plane, ...).

  Flat rows are sampled per line/channel, grouped by sample width, delta-coded
  within each row (format 2, flag bit 0), then byte-plane transposed.  This
  module models the header and the inner transform/segmentation.  The zstd
  codec frame between the header and this stream is modelled separately in
  the bundled codecs and is deliberately opaque here.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Exr.Bytes
import Mathlib.Tactic

namespace Exr.ZstdExr

open Exr

def magic : UInt64 := 8248453963162350458

/-- 24-byte little-endian OpenEXR ZSTD chunk header. -/
def emitHeader (format flags : UInt32) (frameSize : UInt64) : Bytes :=
  putU64LE magic ByteArray.empty ++
  (putU32LE format ByteArray.empty ++
   (putU32LE flags ByteArray.empty ++ putU64LE frameSize ByteArray.empty))

/-- Parse the 24-byte chunk header, rejecting bad magic or short input. -/
def parseHeader (b : Bytes) : Option (UInt32 × UInt32 × UInt64) :=
  if b.size < 24 then none
  else
    match getU64LE b 0 with
    | none => none
    | some m =>
      if m != magic then none
      else
        match getU32LE b 8, getU32LE b 12, getU64LE b 16 with
        | some format, some flags, some frameSize => some (format, flags, frameSize)
        | _, _, _ => none

/-- Flat sample layout parameters used by the vectors (positive sampling). -/
structure Chan where
  xs : Nat
  ys : Nat
  es : Nat -- 2 or 4 bytes per sample
  deriving Repr, DecidableEq

structure Layout where
  width : Nat
  lines : Nat
  chans : List Chan
  x : Int := 0
  y : Int := 0
  -- Deep sample data: for each line the total deep samples across its pixels.
  deep : Bool := false
  deepTotals : List Nat := []
  -- Deep sample-count table layout (channels = NULL in C).
  table : Bool := false
  deriving Repr, DecidableEq

/-- Inclusive sample count for `lo..hi` at positive sampling `s` (C
    `exr_num_samples` via floor division). -/
def numSamples (lo hi : Int) (s : Nat) : Nat :=
  if s == 0 || hi < lo then 0 else
    let si := Int.ofNat s
    let n := hi.fdiv si - (lo - 1).fdiv si
    if n > 0 then n.toNat else 0

/-- Deep sample totals derived from the cumulative count table: the last entry
    of each line's `width` cumulative offsets (C `zx_line_total` cum branch). -/
def cumLineTotals (w lines : Nat) (cum : List Nat) : List Nat :=
  (List.range lines).map fun line => cum.getD (line * w + (w - 1)) 0

theorem cumLineTotals_length (w lines : Nat) (cum : List Nat) :
    (cumLineTotals w lines cum).length = lines := by
  simp [cumLineTotals]

/-- Rows of a chunk in the C iteration order (line, then channel),
    as `(sample count, sample size)`. -/
def rowSpecs (l : Layout) : List (Nat × Nat) :=
  if l.table then
    (List.range l.lines).map fun _ => (l.width, 4)
  else if l.deep then
    (List.range l.lines).flatMap fun line =>
      let cnt := l.deepTotals.getD line 0
      l.chans.map fun ch => (cnt, ch.es)
  else
    (List.range l.lines).flatMap fun line =>
      l.chans.filterMap fun ch =>
        if ch.ys != 0 &&
            ((l.y + Int.ofNat line) % Int.ofNat ch.ys) == 0 then
          some (numSamples l.x (l.x + Int.ofNat l.width - 1) ch.xs, ch.es)
        else none

def countOfSize : List (Nat × Nat) → Nat → Nat
  | [], _ => 0
  | (cnt, es) :: specs, target =>
      (if es == target then cnt else 0) + countOfSize specs target

def bytesOfSize (specs : List (Nat × Nat)) (es : Nat) : Nat :=
  countOfSize specs es * es

/-! ## Little-endian sample conversion and per-row delta coding -/

def decode16 : List UInt8 → List UInt16
  | lo :: hi :: rest =>
      (lo.toUInt16 ||| (hi.toUInt16 <<< 8)) :: decode16 rest
  | _ => []

def encode16 : List UInt16 → List UInt8
  | [] => []
  | v :: rest =>
      ((v &&& 0xff).toUInt8) :: (((v >>> 8) &&& 0xff).toUInt8) :: encode16 rest

def decode32 : List UInt8 → List UInt32
  | a :: b :: c :: d :: rest =>
      (a.toUInt32 ||| (b.toUInt32 <<< 8) ||| (c.toUInt32 <<< 16) |||
       (d.toUInt32 <<< 24)) :: decode32 rest
  | _ => []

def encode32 : List UInt32 → List UInt8
  | [] => []
  | v :: rest =>
      ((v &&& 0xff).toUInt8) :: (((v >>> 8) &&& 0xff).toUInt8) ::
      (((v >>> 16) &&& 0xff).toUInt8) :: (((v >>> 24) &&& 0xff).toUInt8) ::
      encode32 rest

def delta16Go (prev : UInt16) : List UInt16 → List UInt16
  | [] => []
  | v :: rest => (v - prev) :: delta16Go v rest
def delta16 (xs : List UInt16) : List UInt16 := delta16Go 0 xs

def undelta16Go (prev : UInt16) : List UInt16 → List UInt16
  | [] => []
  | w :: rest =>
      let v := w + prev
      v :: undelta16Go v rest
def undelta16 (xs : List UInt16) : List UInt16 := undelta16Go 0 xs

def delta32Go (prev : UInt32) : List UInt32 → List UInt32
  | [] => []
  | v :: rest => (v - prev) :: delta32Go v rest
def delta32 (xs : List UInt32) : List UInt32 := delta32Go 0 xs

def undelta32Go (prev : UInt32) : List UInt32 → List UInt32
  | [] => []
  | w :: rest =>
      let v := w + prev
      v :: undelta32Go v rest
def undelta32 (xs : List UInt32) : List UInt32 := undelta32Go 0 xs

/-! ## Plane transpose and segment framing -/

def plane16 (ws : List UInt16) : List UInt8 :=
  ws.map (fun (w : UInt16) => ((w &&& 0xff).toUInt8)) ++
  ws.map (fun (w : UInt16) => (((w >>> 8) &&& 0xff).toUInt8))

def plane32 (ws : List UInt32) : List UInt8 :=
  ws.map (fun (w : UInt32) => ((w &&& 0xff).toUInt8)) ++
  (ws.map (fun (w : UInt32) => (((w >>> 8) &&& 0xff).toUInt8)) ++
   (ws.map (fun (w : UInt32) => (((w >>> 16) &&& 0xff).toUInt8)) ++
    ws.map (fun (w : UInt32) => (((w >>> 24) &&& 0xff).toUInt8))))

def u64Bytes (n : Nat) : List UInt8 :=
  let v := n.toUInt64
  [ (v &&& 0xff).toUInt8
  , ((v >>> 8) &&& 0xff).toUInt8
  , ((v >>> 16) &&& 0xff).toUInt8
  , ((v >>> 24) &&& 0xff).toUInt8
  , ((v >>> 32) &&& 0xff).toUInt8
  , ((v >>> 40) &&& 0xff).toUInt8
  , ((v >>> 48) &&& 0xff).toUInt8
  , ((v >>> 56) &&& 0xff).toUInt8 ]

def readU64LE : List UInt8 → Option UInt64
  | a :: b :: c :: d :: e :: f :: g :: h :: _ =>
      some ((a.toUInt64 ||| (b.toUInt64 <<< 8) ||| (c.toUInt64 <<< 16) |||
            (d.toUInt64 <<< 24) ||| (e.toUInt64 <<< 32) |||
            (f.toUInt64 <<< 40) ||| (g.toUInt64 <<< 48) |||
            (h.toUInt64 <<< 56) : UInt64))
  | _ => none

def segment16 (ws : List UInt16) : List UInt8 :=
  if ws.isEmpty then [] else u64Bytes (ws.length * 2) ++ plane16 ws

def segment32 (ws : List UInt32) : List UInt8 :=
  if ws.isEmpty then [] else u64Bytes (ws.length * 4) ++ plane32 ws

/-! ## Executable encoder/decoder over row specifications -/

def splitRows : List (Nat × Nat) → List UInt8 → Option (List (List UInt8))
  | [], xs => if xs.isEmpty then some [] else none
  | (cnt, es) :: rest, xs =>
      let nb := cnt * es
      if xs.length < nb then none
      else
        match splitRows rest (xs.drop nb) with
        | none => none
        | some rows => some (xs.take nb :: rows)

def encodeSegs (delta : Bool) :
    List (Nat × Nat) → List (List UInt8) →
      List UInt16 × List UInt32
  | (_, es) :: specs, row :: rows =>
      let (w16, w32) := encodeSegs delta specs rows
      if es == 2 then
        let ws := decode16 row
        ((if delta then delta16 ws else ws) ++ w16, w32)
      else if es == 4 then
        let ws := decode32 row
        (w16, (if delta then delta32 ws else ws) ++ w32)
      else (w16, w32)
  | _, _ => ([], [])

def encodeInner (delta : Bool) (l : Layout) (src : List UInt8) :
    Option (List UInt8) := do
  let specs := rowSpecs l
  let rows ← splitRows specs src
  let (w16, w32) := encodeSegs delta specs rows
  pure (segment16 w16 ++ segment32 w32)

def takeSegment (expected : Nat) (present : Bool) :
    List UInt8 → Option (List UInt8 × List UInt8)
  | inp =>
      if !present then
        if expected == 0 then some ([], inp) else none
      else
        match readU64LE inp with
        | none => none
        | some len =>
            if len != expected.toUInt64 || inp.length < 8 + expected then
              none
            else
              let body := (inp.drop 8).take expected
              let rest := (inp.drop 8).drop expected
              some (body, rest)

def zipLow16 (p0 p1 : List UInt8) : List UInt16 :=
  List.zipWith (fun (a b : UInt8) => (a.toUInt16 ||| (b.toUInt16 <<< 8) : UInt16)) p0 p1

def unplane16 (bs : List UInt8) : Option (List UInt16) :=
  let n := bs.length / 2
  if bs.length % 2 != 0 then none
  else
    let p0 := bs.take n
    let p1 := (bs.drop n).take n
    if p0.length != n || p1.length != n then none
    else some (zipLow16 p0 p1)

def zipPlane32 (p0 p1 p2 p3 : List UInt8) : List UInt32 :=
  let lo := List.zipWith (fun (a b : UInt8) =>
    (a.toUInt32 ||| (b.toUInt32 <<< 8) : UInt32)) p0 p1
  let mid := lo.zipWith (fun (ab : UInt32) (c : UInt8) =>
    (ab ||| (c.toUInt32 <<< 16) : UInt32)) p2
  mid.zipWith (fun (abc : UInt32) (d : UInt8) =>
    (abc ||| (d.toUInt32 <<< 24) : UInt32)) p3

def unplane32 (bs : List UInt8) : Option (List UInt32) :=
  let n := bs.length / 4
  if bs.length % 4 != 0 then none
  else
    let p0 := bs.take n
    let p1 := (bs.drop n).take n
    let p2 := (bs.drop (2 * n)).take n
    let p3 := (bs.drop (3 * n)).take n
    if p0.length != n || p1.length != n || p2.length != n || p3.length != n then
      none
    else some (zipPlane32 p0 p1 p2 p3)

def takeCount {α : Type} (n : Nat) (xs : List α) : Option (List α × List α) :=
  if n ≤ xs.length then some (xs.take n, xs.drop n) else none

def decodeRows (delta : Bool) :
    List (Nat × Nat) → List UInt16 → List UInt32 → Option (List (List UInt8))
  | [], w16, w32 =>
      if w16.isEmpty && w32.isEmpty then some [] else none
  | (cnt, es) :: rest, w16, w32 =>
      if es == 2 then
        match takeCount cnt w16 with
        | none => none
        | some (row, w16') =>
            match decodeRows delta rest w16' w32 with
            | none => none
            | some rows =>
                some (encode16 (if delta then undelta16 row else row) :: rows)
      else if es == 4 then
        match takeCount cnt w32 with
        | none => none
        | some (row, w32') =>
            match decodeRows delta rest w16 w32' with
            | none => none
            | some rows =>
                some (encode32 (if delta then undelta32 row else row) :: rows)
      else none

def decodeInner (delta : Bool) (l : Layout) (inner : List UInt8) :
    Option (List UInt8) :=
  let specs := rowSpecs l
  let half := bytesOfSize specs 2
  let four := bytesOfSize specs 4
  match takeSegment half (half != 0) inner with
  | none => none
  | some (b16, rest) =>
      match takeSegment four (four != 0) rest with
      | none => none
      | some (b32, rest2) =>
          if !rest2.isEmpty then none
          else
            match unplane16 b16, unplane32 b32 with
            | some w16, some w32 =>
                match decodeRows delta specs w16 w32 with
                | none => none
                | some rows => some rows.flatten
            | _, _ => none

/-! ## Basic proofs -/

private theorem u16_sub_add (a b : UInt16) : (a - b) + b = a := by bv_decide
private theorem u32_sub_add (a b : UInt32) : (a - b) + b = a := by bv_decide

theorem undelta16_delta16 (xs : List UInt16) : undelta16 (delta16 xs) = xs := by
  unfold undelta16 delta16
  have h : ∀ (prev : UInt16) (ys : List UInt16),
      undelta16Go prev (delta16Go prev ys) = ys := by
    intro prev ys
    induction ys generalizing prev with
    | nil => rfl
    | cons v rest ih =>
        simp [delta16Go, undelta16Go, ih]
  exact h 0 xs

theorem undelta32_delta32 (xs : List UInt32) : undelta32 (delta32 xs) = xs := by
  unfold undelta32 delta32
  have h : ∀ (prev : UInt32) (ys : List UInt32),
      undelta32Go prev (delta32Go prev ys) = ys := by
    intro prev ys
    induction ys generalizing prev with
    | nil => rfl
    | cons v rest ih =>
        simp [delta32Go, undelta32Go, ih]
  exact h 0 xs

private theorem u16_reassemble (v : UInt16) :
    (((v &&& 0xff).toUInt8).toUInt16 |||
      ((((v >>> 8) &&& 0xff).toUInt8).toUInt16 <<< 8)) = v := by
  bv_decide

private theorem u32_reassemble (v : UInt32) :
    (((v &&& 0xff).toUInt8).toUInt32 |||
      ((((v >>> 8) &&& 0xff).toUInt8).toUInt32 <<< 8) |||
      ((((v >>> 16) &&& 0xff).toUInt8).toUInt32 <<< 16) |||
      ((((v >>> 24) &&& 0xff).toUInt8).toUInt32 <<< 24)) = v := by
  bv_decide

theorem decode16_encode16 (xs : List UInt16) : decode16 (encode16 xs) = xs := by
  induction xs with
  | nil => rfl
  | cons v rest ih =>
      simp only [encode16, decode16, List.cons.injEq]
      exact ⟨u16_reassemble v, ih⟩

theorem decode32_encode32 (xs : List UInt32) : decode32 (encode32 xs) = xs := by
  induction xs with
  | nil => rfl
  | cons v rest ih =>
      simp only [encode32, decode32, List.cons.injEq]
      exact ⟨u32_reassemble v, ih⟩

private theorem zipLow16_map (ws : List UInt16) :
    zipLow16 (ws.map (fun v : UInt16 => ((v &&& 0xff).toUInt8)))
             (ws.map (fun v : UInt16 => (((v >>> 8) &&& 0xff).toUInt8))) = ws := by
  induction ws with
  | nil => rfl
  | cons v rest ih =>
      unfold zipLow16
      simp only [List.map_cons, List.zipWith_cons_cons, List.cons.injEq]
      exact ⟨u16_reassemble v, ih⟩

private theorem zipPlane32_map (ws : List UInt32) :
    zipPlane32
      (ws.map (fun v : UInt32 => ((v &&& 0xff).toUInt8)))
      (ws.map (fun v : UInt32 => (((v >>> 8) &&& 0xff).toUInt8)))
      (ws.map (fun v : UInt32 => (((v >>> 16) &&& 0xff).toUInt8)))
      (ws.map (fun v : UInt32 => (((v >>> 24) &&& 0xff).toUInt8))) = ws := by
  induction ws with
  | nil => rfl
  | cons v rest ih =>
      unfold zipPlane32
      simp only [List.map_cons, List.zipWith_cons_cons, List.cons.injEq]
      exact ⟨u32_reassemble v, ih⟩

private theorem length_plane16 (ws : List UInt16) : (plane16 ws).length = 2 * ws.length := by
  simp [plane16, List.length_append]
  omega

private theorem length_plane32 (ws : List UInt32) : (plane32 ws).length = 4 * ws.length := by
  simp [plane32, List.length_append]
  omega

theorem unplane16_plane16 (ws : List UInt16) :
    unplane16 (plane16 ws) = some ws := by
  let m0 : List UInt8 := ws.map (fun v : UInt16 => ((v &&& 0xff).toUInt8))
  let m1 : List UInt8 := ws.map (fun v : UInt16 => (((v >>> 8) &&& 0xff).toUInt8))
  have hp : plane16 ws = m0 ++ m1 := rfl
  have h0 : m0.length = ws.length := by simp [m0]
  have h1 : m1.length = ws.length := by simp [m1]
  have hlen : (plane16 ws).length % 2 = 0 := by
    rw [hp, List.length_append, h0, h1]; omega
  unfold unplane16
  simp only [hlen]
  have hn : (plane16 ws).length / 2 = ws.length := by
    rw [hp, List.length_append, h0, h1]; omega
  rw [hn]
  have htake : (plane16 ws).take ws.length = m0 := by
    rw [hp]
    have : (m0 ++ m1).take ws.length = m0 := by
      rw [← h0]; exact List.take_left
    exact this
  have hdrop : ((plane16 ws).drop ws.length).take ws.length = m1 := by
    rw [hp]
    have hd : (m0 ++ m1).drop ws.length = m1 := by
      rw [← h0]; exact List.drop_left
    rw [hd]
    have : m1.take ws.length = m1 := by rw [← h1]; exact List.take_length
    exact this
  rw [htake, hdrop]
  have h0' : m0.length = ws.length := h0
  have h1' : m1.length = ws.length := h1
  have hm : zipLow16 m0 m1 = ws := zipLow16_map ws
  simp only [h0', h1', bne_self_eq_false, Bool.false_eq_true, ite_false]
  exact congrArg some hm

theorem unplane32_plane32 (ws : List UInt32) :
    unplane32 (plane32 ws) = some ws := by
  let m0 : List UInt8 := ws.map (fun v : UInt32 => ((v &&& 0xff).toUInt8))
  let m1 : List UInt8 := ws.map (fun v : UInt32 => (((v >>> 8) &&& 0xff).toUInt8))
  let m2 : List UInt8 := ws.map (fun v : UInt32 => (((v >>> 16) &&& 0xff).toUInt8))
  let m3 : List UInt8 := ws.map (fun v : UInt32 => (((v >>> 24) &&& 0xff).toUInt8))
  have h0 : m0.length = ws.length := by simp [m0]
  have h1 : m1.length = ws.length := by simp [m1]
  have h2 : m2.length = ws.length := by simp [m2]
  have h3 : m3.length = ws.length := by simp [m3]
  have hp : plane32 ws = m0 ++ (m1 ++ (m2 ++ m3)) := rfl
  have hlen : (plane32 ws).length % 4 = 0 := by
    rw [hp, List.length_append, List.length_append, List.length_append, h0, h1, h2, h3]
    omega
  unfold unplane32
  simp only [hlen]
  have hn : (plane32 ws).length / 4 = ws.length := by
    rw [hp, List.length_append, List.length_append, List.length_append, h0, h1, h2, h3]
    omega
  rw [hn]
  have hd0 : (m0 ++ (m1 ++ (m2 ++ m3))).drop ws.length = m1 ++ (m2 ++ m3) := by
    rw [show ws.length = m0.length by omega]
    exact List.drop_left
  have hd1 : (m0 ++ (m1 ++ (m2 ++ m3))).drop (2 * ws.length) = m2 ++ m3 := by
    rw [show 2 * ws.length = ws.length + ws.length by omega, ← List.drop_drop]
    rw [hd0, show ws.length = m1.length by omega]
    exact List.drop_left
  have hd2 : (m0 ++ (m1 ++ (m2 ++ m3))).drop (3 * ws.length) = m3 := by
    rw [show 3 * ws.length = 2 * ws.length + ws.length by omega, ← List.drop_drop]
    rw [hd1, show ws.length = m2.length by omega]
    exact List.drop_left
  have ht0 : (m0 ++ (m1 ++ (m2 ++ m3))).take ws.length = m0 := by
    rw [show ws.length = m0.length by omega]
    exact List.take_left
  have ht1 : ((m0 ++ (m1 ++ (m2 ++ m3))).drop ws.length).take ws.length = m1 := by
    rw [hd0, show ws.length = m1.length by omega]
    exact List.take_left
  have ht2 : ((m0 ++ (m1 ++ (m2 ++ m3))).drop (2 * ws.length)).take ws.length = m2 := by
    rw [hd1, show ws.length = m2.length by omega]
    exact List.take_left
  have ht3 : ((m0 ++ (m1 ++ (m2 ++ m3))).drop (3 * ws.length)).take ws.length = m3 := by
    rw [hd2, show ws.length = m3.length by omega]
    exact List.take_length
  rw [hp, ht0, ht1, ht2, ht3]
  have h0' : m0.length = ws.length := h0
  have h1' : m1.length = ws.length := h1
  have h2' : m2.length = ws.length := h2
  have h3' : m3.length = ws.length := h3
  simp only [h0', h1', h2', h3', bne_self_eq_false, Bool.false_eq_true, ite_false]
  exact congrArg some (zipPlane32_map ws)


private theorem getU64LE_u64Bytes_append (x : UInt64) (v : Bytes) :
    getU64LE (putU64LE x ByteArray.empty ++ v) 0 = some x := by
  have h := getU64LE_append_left (a := putU64LE x ByteArray.empty) (b := v)
    (i := 0) (by simp [putU64LE])
  rw [h]
  simpa [putU64LE] using getU64LE_putU64LE (acc := ByteArray.empty) x

theorem parseHeader_emitHeader (format flags : UInt32) (frameSize : UInt64) :
    parseHeader (emitHeader format flags frameSize) = some (format, flags, frameSize) := by
  unfold parseHeader
  have hsize : (emitHeader format flags frameSize).size = 24 := by
    simp [emitHeader, putU64LE, putU32LE]
  rw [hsize]
  simp only [Nat.lt_irrefl, ite_false]
  unfold emitHeader
  let A := putU64LE magic ByteArray.empty
  let B := putU32LE format ByteArray.empty
  let C := putU32LE flags ByteArray.empty
  let D := putU64LE frameSize ByteArray.empty
  have hA : A.size = 8 := by simp [A, putU64LE]
  have hB : B.size = 4 := by simp [B, putU32LE]
  have hC : C.size = 4 := by simp [C, putU32LE]
  have hD : D.size = 8 := by simp [D, putU64LE]
  have hmagic : getU64LE (A ++ (B ++ (C ++ D))) 0 = some magic :=
    getU64LE_u64Bytes_append magic (B ++ (C ++ D))
  rw [hmagic]
  simp only [bne_self_eq_false, Bool.false_eq_true, ite_false]
  have hformat : getU32LE (A ++ (B ++ (C ++ D))) 8 = some format := by
    rw [show (8 : Nat) = A.size + 0 by omega]
    rw [getU32LE_append_right' (a := A) (b := B ++ (C ++ D)) (j := 0)]
    exact getU32LE_u32Bytes_append format (C ++ D)
  have hflags : getU32LE (A ++ (B ++ (C ++ D))) 12 = some flags := by
    rw [show (12 : Nat) = A.size + 4 by omega]
    rw [getU32LE_append_right' (a := A) (b := B ++ (C ++ D)) (j := 4)]
    rw [show (4 : Nat) = B.size by omega]
    rw [getU32LE_append_right (a := B) (b := C ++ D)]
    exact getU32LE_u32Bytes_append flags D
  have hframe : getU64LE (A ++ (B ++ (C ++ D))) 16 = some frameSize := by
    rw [show (16 : Nat) = A.size + 8 by omega]
    rw [getU64LE_append_right' (a := A) (b := B ++ (C ++ D)) (j := 8)]
    rw [show (8 : Nat) = B.size + 4 by omega]
    rw [getU64LE_append_right' (a := B) (b := C ++ D) (j := 4)]
    rw [show (4 : Nat) = C.size + 0 by omega]
    rw [getU64LE_append_right' (a := C) (b := D) (j := 0)]
    exact getU64LE_u64Bytes_append frameSize ByteArray.empty
  dsimp only [A, B, C, D] at hformat hflags hframe
  rw [hformat, hflags, hframe]


theorem readU64LE_u64Bytes (n : Nat) :
    readU64LE (u64Bytes n) = some n.toUInt64 := by
  unfold readU64LE u64Bytes
  simp only [Option.some.injEq]
  bv_decide

theorem readU64LE_u64Bytes_append (n : Nat) (tl : List UInt8) :
    readU64LE (u64Bytes n ++ tl) = some n.toUInt64 := by
  have h := readU64LE_u64Bytes n
  simp only [readU64LE] at h
  simp only [readU64LE, u64Bytes, List.cons_append, List.nil_append]
  exact h

theorem length_u64Bytes (n : Nat) : (u64Bytes n).length = 8 := by
  simp [u64Bytes]

private theorem takeSegment16_cons (v : UInt16) (vs : List UInt16)
    (rest : List UInt8) :
    takeSegment ((v :: vs).length * 2) true
        (segment16 (v :: vs) ++ rest) =
      some (plane16 (v :: vs), rest) := by
  have hseg : segment16 (v :: vs) = u64Bytes ((v :: vs).length * 2) ++ plane16 (v :: vs) := by
    simp [segment16]
  have hinp : segment16 (v :: vs) ++ rest =
      u64Bytes ((v :: vs).length * 2) ++ (plane16 (v :: vs) ++ rest) := by
    rw [hseg, List.append_assoc]
  rw [hinp]
  have hlenp : (plane16 (v :: vs)).length = (v :: vs).length * 2 := by
    rw [length_plane16]; omega
  unfold takeSegment
  simp only [Bool.not_true, Bool.false_eq_true, ite_false]
  rw [readU64LE_u64Bytes_append]
  have hlenlist : 8 + (v :: vs).length * 2 ≤
      (u64Bytes ((v :: vs).length * 2) ++
        (plane16 (v :: vs) ++ rest)).length := by
    rw [List.length_append, length_u64Bytes, List.length_append, hlenp]; omega
  have hne : (((v :: vs).length * 2).toUInt64 != ((v :: vs).length * 2).toUInt64) = false :=
    bne_self_eq_false _
  simp only [hne, Bool.false_or, decide_eq_true_eq]
  rw [ite_eq_right (by omega : ¬ (u64Bytes ((v :: vs).length * 2) ++
      (plane16 (v :: vs) ++ rest)).length < 8 + (v :: vs).length * 2)]
  simp only [Option.some.injEq]
  have h8 : (8 : Nat) = (u64Bytes ((v :: vs).length * 2)).length := by
    rw [length_u64Bytes]
  have hdrop : (u64Bytes ((v :: vs).length * 2) ++
      (plane16 (v :: vs) ++ rest)).drop 8 = plane16 (v :: vs) ++ rest := by
    rw [h8]
    exact List.drop_left
  rw [hdrop]
  have ht : (plane16 (v :: vs) ++ rest).take ((v :: vs).length * 2) =
      plane16 (v :: vs) := by
    rw [← hlenp]; exact List.take_left
  have hd : (plane16 (v :: vs) ++ rest).drop ((v :: vs).length * 2) = rest := by
    rw [← hlenp]; exact List.drop_left
  rw [ht, hd]

theorem takeSegment16 (ws : List UInt16) (rest : List UInt8) :
    takeSegment (ws.length * 2) (ws.length != 0) (segment16 ws ++ rest) =
      some (plane16 ws, rest) := by
  cases ws with
  | nil => simp [segment16, plane16, takeSegment]
  | cons v vs => simpa using takeSegment16_cons v vs rest


private theorem takeSegment32_cons (v : UInt32) (vs : List UInt32)
    (rest : List UInt8) :
    takeSegment ((v :: vs).length * 4) true
        (segment32 (v :: vs) ++ rest) =
      some (plane32 (v :: vs), rest) := by
  have hseg : segment32 (v :: vs) = u64Bytes ((v :: vs).length * 4) ++ plane32 (v :: vs) := by
    simp [segment32]
  have hinp : segment32 (v :: vs) ++ rest =
      u64Bytes ((v :: vs).length * 4) ++ (plane32 (v :: vs) ++ rest) := by
    rw [hseg, List.append_assoc]
  rw [hinp]
  have hlenp : (plane32 (v :: vs)).length = (v :: vs).length * 4 := by
    rw [length_plane32]; omega
  unfold takeSegment
  simp only [Bool.not_true, Bool.false_eq_true, ite_false]
  rw [readU64LE_u64Bytes_append]
  have hlenlist : 8 + (v :: vs).length * 4 ≤
      (u64Bytes ((v :: vs).length * 4) ++
        (plane32 (v :: vs) ++ rest)).length := by
    rw [List.length_append, length_u64Bytes, List.length_append, hlenp]; omega
  have hne : (((v :: vs).length * 4).toUInt64 != ((v :: vs).length * 4).toUInt64) = false :=
    bne_self_eq_false _
  simp only [hne, Bool.false_or, decide_eq_true_eq]
  rw [ite_eq_right (by omega : ¬ (u64Bytes ((v :: vs).length * 4) ++
      (plane32 (v :: vs) ++ rest)).length < 8 + (v :: vs).length * 4)]
  simp only [Option.some.injEq]
  have h8 : (8 : Nat) = (u64Bytes ((v :: vs).length * 4)).length := by
    rw [length_u64Bytes]
  have hdrop : (u64Bytes ((v :: vs).length * 4) ++
      (plane32 (v :: vs) ++ rest)).drop 8 = plane32 (v :: vs) ++ rest := by
    rw [h8]
    exact List.drop_left
  rw [hdrop]
  have ht : (plane32 (v :: vs) ++ rest).take ((v :: vs).length * 4) =
      plane32 (v :: vs) := by
    rw [← hlenp]; exact List.take_left
  have hd : (plane32 (v :: vs) ++ rest).drop ((v :: vs).length * 4) = rest := by
    rw [← hlenp]; exact List.drop_left
  rw [ht, hd]

theorem takeSegment32 (ws : List UInt32) (rest : List UInt8) :
    takeSegment (ws.length * 4) (ws.length != 0) (segment32 ws ++ rest) =
      some (plane32 ws, rest) := by
  cases ws with
  | nil => simp [segment32, plane32, takeSegment]
  | cons v vs => simpa using takeSegment32_cons v vs rest

private theorem bytes16_roundtrip (lo hi : UInt8)
    (b0 b1 : UInt8)
    (h0 : b0 = ((lo.toUInt16 ||| (hi.toUInt16 <<< 8)) &&& 0xff).toUInt8)
    (h1 : b1 = (((lo.toUInt16 ||| (hi.toUInt16 <<< 8)) >>> 8) &&& 0xff).toUInt8) :
    b0 = lo ∧ b1 = hi := by
  subst h0; subst h1
  constructor <;> bv_decide

private theorem bytes32_roundtrip (a b c d : UInt8)
    (b0 b1 b2 b3 : UInt8)
    (h0 : b0 = ((a.toUInt32 ||| (b.toUInt32 <<< 8) ||| (c.toUInt32 <<< 16) |||
      (d.toUInt32 <<< 24)) &&& 0xff).toUInt8)
    (h1 : b1 = (((a.toUInt32 ||| (b.toUInt32 <<< 8) ||| (c.toUInt32 <<< 16) |||
      (d.toUInt32 <<< 24)) >>> 8) &&& 0xff).toUInt8)
    (h2 : b2 = (((a.toUInt32 ||| (b.toUInt32 <<< 8) ||| (c.toUInt32 <<< 16) |||
      (d.toUInt32 <<< 24)) >>> 16) &&& 0xff).toUInt8)
    (h3 : b3 = (((a.toUInt32 ||| (b.toUInt32 <<< 8) ||| (c.toUInt32 <<< 16) |||
      (d.toUInt32 <<< 24)) >>> 24) &&& 0xff).toUInt8) :
    b0 = a ∧ b1 = b ∧ b2 = c ∧ b3 = d := by
  subst h0; subst h1; subst h2; subst h3
  constructor
  · bv_decide
  constructor
  · bv_decide
  constructor <;> bv_decide

theorem length_decode16 (bs : List UInt8) : (decode16 bs).length = bs.length / 2 := by
  induction bs using decode16.induct with
  | case1 lo hi rest ih => rw [decode16.eq_def]; simp [ih]; omega
  | case2 t h =>
      rcases t with _ | ⟨a, _ | ⟨b, c⟩⟩
      · rw [decode16.eq_def]; simp
      · rw [decode16.eq_def]; simp
      · exact absurd rfl (h a b c)

theorem length_encode16 (xs : List UInt16) : (encode16 xs).length = 2 * xs.length := by
  induction xs with
  | nil => rfl
  | cons v rest ih => simp [encode16, ih]; omega

theorem encode16_decode16 (bs : List UInt8) (h : bs.length % 2 = 0) :
    encode16 (decode16 bs) = bs := by
  induction bs using decode16.induct with
  | case1 lo hi rest ih =>
      rw [decode16.eq_def]
      simp only [encode16, List.cons.injEq]
      constructor
      · exact (bytes16_roundtrip lo hi _ _ rfl rfl).1
      · constructor
        · exact (bytes16_roundtrip lo hi _ _ rfl rfl).2
        · apply ih
          simp only [List.length_cons] at h
          omega
  | case2 t hn =>
      rcases t with _ | ⟨a, _ | ⟨b, c⟩⟩
      · rw [decode16.eq_def]; rfl
      · exact absurd h (by simp)
      · exact absurd rfl (hn a b c)

theorem length_decode32 (bs : List UInt8) : (decode32 bs).length = bs.length / 4 := by
  induction bs using decode32.induct with
  | case1 a b c d rest ih => rw [decode32.eq_def]; simp [ih]; omega
  | case2 t h =>
      rcases t with _ | ⟨a, _ | ⟨b, _ | ⟨c, _ | ⟨d, e⟩⟩⟩⟩
      · rw [decode32.eq_def]; simp
      · rw [decode32.eq_def]; simp
      · rw [decode32.eq_def]; simp
      · rw [decode32.eq_def]; simp
      · exact absurd rfl (h a b c d e)

theorem length_encode32 (xs : List UInt32) : (encode32 xs).length = 4 * xs.length := by
  induction xs with
  | nil => rfl
  | cons v rest ih => simp [encode32, ih]; omega

theorem encode32_decode32 (bs : List UInt8) (h : bs.length % 4 = 0) :
    encode32 (decode32 bs) = bs := by
  induction bs using decode32.induct with
  | case1 a b c d rest ih =>
      rw [decode32.eq_def]
      simp only [encode32, List.cons.injEq]
      obtain ⟨e0, e1, e2, e3⟩ := bytes32_roundtrip a b c d _ _ _ _ rfl rfl rfl rfl
      exact ⟨e0, e1, e2, e3, by
        apply ih
        simp only [List.length_cons] at h
        omega⟩
  | case2 t hn =>
      rcases t with _ | ⟨a, _ | ⟨b, _ | ⟨c, _ | ⟨d, e⟩⟩⟩⟩
      · rw [decode32.eq_def]; rfl
      · exact absurd h (by simp)
      · exact absurd h (by simp)
      · exact absurd h (by simp)
      · exact absurd rfl (hn a b c d e)

def RowsFit : List (Nat × Nat) → List (List UInt8) → Prop
  | [], [] => True
  | (cnt, es) :: specs, row :: rows => row.length = cnt * es ∧ RowsFit specs rows
  | _, _ => False

def SpecsValid (specs : List (Nat × Nat)) : Prop :=
  ∀ p ∈ specs, p.2 = 2 ∨ p.2 = 4

theorem splitRows_fit : ∀ (specs : List (Nat × Nat)) (src : List UInt8)
    (rows : List (List UInt8)), splitRows specs src = some rows → RowsFit specs rows := by
  intro specs
  induction specs with
  | nil =>
      intro src rows h
      unfold splitRows at h
      split at h
      · injection h with hrow
        subst hrow
        trivial
      · simp at h
  | cons p specs ih =>
      intro src rows h
      rcases p with ⟨cnt, es⟩
      unfold splitRows at h
      dsimp only at h
      split at h
      · simp at h
      · rename_i hge
        split at h
        · simp at h
        · rename_i rowsT hsome
          injection h with hrow
          subst hrow
          have ht := ih (src.drop (cnt * es)) rowsT hsome
          refine ⟨?_, ht⟩
          have hlen : (src.take (cnt * es)).length = cnt * es := by
            rw [List.length_take]
            omega
          exact hlen

theorem splitRows_flatten : ∀ (specs : List (Nat × Nat)) (src : List UInt8)
    (rows : List (List UInt8)), splitRows specs src = some rows → rows.flatten = src := by
  intro specs
  induction specs with
  | nil =>
      intro src rows h
      unfold splitRows at h
      split at h
      · injection h with hrow
        subst hrow
        simp at *
        simpa using ‹_›
      · simp at h
  | cons p specs ih =>
      intro src rows h
      rcases p with ⟨cnt, es⟩
      unfold splitRows at h
      dsimp only at h
      split at h
      · simp at h
      · rename_i hge
        split at h
        · simp at h
        · rename_i rowsT hsome
          injection h with hrow
          subst hrow
          have ht := ih (src.drop (cnt * es)) rowsT hsome
          simp only [List.flatten_cons, ht]
          exact List.take_append_drop (cnt * es) src


theorem length_delta16Go (prev : UInt16) (xs : List UInt16) :
    (delta16Go prev xs).length = xs.length := by
  induction xs generalizing prev with
  | nil => rfl
  | cons v rest ih => simp [delta16Go, ih]

theorem length_delta32Go (prev : UInt32) (xs : List UInt32) :
    (delta32Go prev xs).length = xs.length := by
  induction xs generalizing prev with
  | nil => rfl
  | cons v rest ih => simp [delta32Go, ih]

theorem length_delta16 (xs : List UInt16) : (delta16 xs).length = xs.length :=
  length_delta16Go 0 xs

theorem length_delta32 (xs : List UInt32) : (delta32 xs).length = xs.length :=
  length_delta32Go 0 xs

theorem encodeSegs_counts (delta : Bool) :
    ∀ (specs : List (Nat × Nat)) (rows : List (List UInt8))
      (w16 : List UInt16) (w32 : List UInt32),
      RowsFit specs rows → encodeSegs delta specs rows = (w16, w32) →
      w16.length = countOfSize specs 2 ∧ w32.length = countOfSize specs 4 := by
  intro specs
  induction specs with
  | nil =>
      intro rows w16 w32 hfit henc
      cases rows with
      | nil =>
          simp [encodeSegs] at henc
          rcases henc with ⟨rfl, rfl⟩
          simp [countOfSize]
      | cons r rs => simp [RowsFit] at hfit
  | cons p specs ih =>
      intro rows w16 w32 hfit henc
      rcases p with ⟨cnt, es⟩
      cases rows with
      | nil => simp [RowsFit] at hfit
      | cons row rest =>
          obtain ⟨hrowlen, hfitT⟩ := hfit
          unfold encodeSegs at henc
          dsimp only at henc
          cases hrec : encodeSegs delta specs rest with
          | mk t16 t32 =>
            rw [hrec] at henc
            dsimp only at henc
            have ht16 := (ih rest t16 t32 hfitT hrec).1
            have ht32 := (ih rest t16 t32 hfitT hrec).2
            split at henc
            · rename_i hes2
              simp only [Prod.mk.injEq] at henc
              obtain ⟨h16, h32⟩ := henc
              subst w16
              subst w32
              have hes2n : es = 2 := by simpa using hes2
              have hd16 : (decode16 row).length = cnt := by
                rw [length_decode16, hrowlen, hes2n]
                omega
              have hrowW : (if delta = true then delta16 (decode16 row) else decode16 row).length = cnt := by
                split
                · simp [length_delta16, hd16]
                · exact hd16
              have hc2 : countOfSize ((cnt, es) :: specs) 2 = cnt + countOfSize specs 2 := by
                simp [countOfSize, hes2n]
              have hc4 : countOfSize ((cnt, es) :: specs) 4 = countOfSize specs 4 := by
                simp [countOfSize, hes2n]
              constructor
              · simp only [List.length_append, hrowW, ht16, hc2]
              · simp only [ht32, hc4]
            · rename_i hnot2
              split at henc
              · rename_i hes4
                simp only [Prod.mk.injEq] at henc
                obtain ⟨h16, h32⟩ := henc
                subst w16
                subst w32
                have hes4n : es = 4 := by simpa using hes4
                have hg2 : ¬ es = 2 := by omega
                have hd32 : (decode32 row).length = cnt := by
                  rw [length_decode32, hrowlen, hes4n]
                  omega
                have hrowW : (if delta = true then delta32 (decode32 row) else decode32 row).length = cnt := by
                  split
                  · simp [length_delta32, hd32]
                  · exact hd32
                have hc2 : countOfSize ((cnt, es) :: specs) 2 = countOfSize specs 2 := by
                  simp [countOfSize, hg2]
                have hc4 : countOfSize ((cnt, es) :: specs) 4 = cnt + countOfSize specs 4 := by
                  simp [countOfSize, hes4n]
                constructor
                · simp only [ht16, hc2]
                · simp only [List.length_append, hrowW, ht32, hc4]
              · rename_i hnot4
                simp only [Prod.mk.injEq] at henc
                obtain ⟨h16, h32⟩ := henc
                subst w16
                subst w32
                -- Neither size is 2 or 4: won't match valid specs in practice.
                have hnot2b : ¬ es = 2 := by
                  intro he
                  apply hnot2
                  simpa using he
                have hnot4n : ¬ es = 4 := by
                  intro he
                  apply hnot4
                  simpa using he
                constructor
                · rw [ht16]
                  simp [countOfSize, hnot2b]
                · rw [ht32]
                  simp [countOfSize, hnot4n]

theorem decodeRows_encodeSegs (delta : Bool) :
    ∀ (specs : List (Nat × Nat)) (rows : List (List UInt8))
      (w16 : List UInt16) (w32 : List UInt32),
      RowsFit specs rows → SpecsValid specs →
      encodeSegs delta specs rows = (w16, w32) →
      decodeRows delta specs w16 w32 = some rows := by
  intro specs
  induction specs with
  | nil =>
      intro rows w16 w32 hfit hvalid henc
      cases rows with
      | nil =>
          simp [encodeSegs] at henc
          rcases henc with ⟨rfl, rfl⟩
          rfl
      | cons r rs => simp [RowsFit] at hfit
  | cons p specs ih =>
      intro rows w16 w32 hfit hvalid henc
      rcases p with ⟨cnt, es⟩
      cases rows with
      | nil => simp [RowsFit] at hfit
      | cons row rest =>
          obtain ⟨hrowlen, hfitT⟩ := hfit
          have hvHead : es = 2 ∨ es = 4 := hvalid (cnt, es) (by simp)
          have hvTail : SpecsValid specs := by
            intro q hq; exact hvalid q (by simp [hq])
          unfold encodeSegs at henc
          dsimp only at henc
          cases hrec : encodeSegs delta specs rest with
          | mk t16 t32 =>
            rw [hrec] at henc
            dsimp only at henc
            have ihT := ih rest t16 t32 hfitT hvTail hrec
            split at henc
            · rename_i hes2
              simp only [Prod.mk.injEq] at henc
              obtain ⟨h16, h32⟩ := henc
              subst w16
              subst w32
              have hes2n : es = 2 := by simpa using hes2
              have hrowWlen :
                  (if delta = true then delta16 (decode16 row) else decode16 row).length = cnt := by
                have hd16 : (decode16 row).length = cnt := by
                  rw [length_decode16, hrowlen, hes2n]; omega
                split
                · simp [length_delta16, hd16]
                · exact hd16
              have htc : takeCount cnt
                  ((if delta = true then delta16 (decode16 row) else decode16 row) ++ t16) =
                  some ((if delta = true then delta16 (decode16 row) else decode16 row), t16) := by
                unfold takeCount
                have hle : cnt ≤
                    ((if delta = true then delta16 (decode16 row) else decode16 row) ++ t16).length := by
                  simp [hrowWlen]
                rw [ite_eq_left hle]
                simp only [Option.some.injEq, Prod.mk.injEq]
                constructor
                · rw [show cnt = (if delta = true then delta16 (decode16 row) else decode16 row).length by omega]
                  exact List.take_left
                · rw [show cnt = (if delta = true then delta16 (decode16 row) else decode16 row).length by omega]
                  exact List.drop_left
              have hmod : row.length % 2 = 0 := by
                rw [hrowlen, hes2n]; simp
              have hback :
                  encode16 (if delta = true then
                    undelta16 (if delta = true then delta16 (decode16 row) else decode16 row)
                    else (if delta = true then delta16 (decode16 row) else decode16 row)) = row := by
                cases delta with
                | false => simp [encode16_decode16 row hmod]
                | true => simp [undelta16_delta16, encode16_decode16 row hmod]
              unfold decodeRows
              simp [hes2n, htc, ihT]
              exact hback
            · rename_i hnot2
              split at henc
              · rename_i hes4
                simp only [Prod.mk.injEq] at henc
                obtain ⟨h16, h32⟩ := henc
                subst w16
                subst w32
                have hes4n : es = 4 := by simpa using hes4
                have hrowWlen :
                    (if delta = true then delta32 (decode32 row) else decode32 row).length = cnt := by
                  have hd32 : (decode32 row).length = cnt := by
                    rw [length_decode32, hrowlen, hes4n]; omega
                  split
                  · simp [length_delta32, hd32]
                  · exact hd32
                have htc : takeCount cnt
                    ((if delta = true then delta32 (decode32 row) else decode32 row) ++ t32) =
                    some ((if delta = true then delta32 (decode32 row) else decode32 row), t32) := by
                  unfold takeCount
                  have hle : cnt ≤
                      ((if delta = true then delta32 (decode32 row) else decode32 row) ++ t32).length := by
                    simp [hrowWlen]
                  rw [ite_eq_left hle]
                  simp only [Option.some.injEq, Prod.mk.injEq]
                  constructor
                  · rw [show cnt = (if delta = true then delta32 (decode32 row) else decode32 row).length by omega]
                    exact List.take_left
                  · rw [show cnt = (if delta = true then delta32 (decode32 row) else decode32 row).length by omega]
                    exact List.drop_left
                have hmod : row.length % 4 = 0 := by
                  rw [hrowlen, hes4n]; simp
                have hback :
                    encode32 (if delta = true then
                      undelta32 (if delta = true then delta32 (decode32 row) else decode32 row)
                      else (if delta = true then delta32 (decode32 row) else decode32 row)) = row := by
                  cases delta with
                  | false => simp [encode32_decode32 row hmod]
                  | true => simp [undelta32_delta32, encode32_decode32 row hmod]
                unfold decodeRows
                simp [hes4n, htc, ihT]
                exact hback
              · rename_i hnot4
                cases hvHead with
                | inl h2 => exact absurd (by simpa using h2) hnot2
                | inr h4 => exact absurd (by simpa using h4) hnot4

theorem specsValid_rowSpecs (l : Layout)
    (h : ∀ ch ∈ l.chans, ch.es = 2 ∨ ch.es = 4) :
    SpecsValid (rowSpecs l) := by
  intro p hp
  unfold rowSpecs at hp
  by_cases ht : l.table = true
  · simp only [ht, ite_true, List.mem_map] at hp
    obtain ⟨line, hline, rfl⟩ := hp
    exact Or.inr rfl
  · have htf : l.table = false := by
      cases hv : l.table <;> simp_all
    simp only [htf, Bool.false_eq_true, ite_false] at hp
    by_cases hd : l.deep = true
    · simp only [hd, ite_true, List.mem_flatMap] at hp
      obtain ⟨line, hline, hp⟩ := hp
      rw [List.mem_map] at hp
      obtain ⟨ch, hch, hEq⟩ := hp
      rw [← hEq]
      exact h ch hch
    · have hdf : l.deep = false := by
        cases hv : l.deep <;> simp_all
      simp only [hdf, Bool.false_eq_true, ite_false, List.mem_flatMap] at hp
      obtain ⟨line, hline, hp⟩ := hp
      rw [List.mem_filterMap] at hp
      obtain ⟨ch, hch, hsome⟩ := hp
      split at hsome
      · injection hsome with hpeq
        subst hpeq
        exact h ch hch
      · simp at hsome

theorem bool_mul2_ne : ∀ n : Nat, (n * 2 != 0) = (n != 0)
  | 0 => rfl
  | Nat.succ _ => rfl

theorem bool_mul4_ne : ∀ n : Nat, (n * 4 != 0) = (n != 0)
  | 0 => rfl
  | Nat.succ _ => rfl

theorem decodeInner_encodeInner (delta : Bool) (l : Layout) (src : List UInt8)
    (hvalid : ∀ ch ∈ l.chans, ch.es = 2 ∨ ch.es = 4) :
    ∀ inner : List UInt8, encodeInner delta l src = some inner →
      decodeInner delta l inner = some src := by
  intro inner h
  unfold encodeInner at h
  dsimp only at h
  cases hs : splitRows (rowSpecs l) src with
  | none => simp [hs] at h
  | some rows =>
    simp only [hs, Option.bind_eq_bind, Option.bind_some] at h
    cases henc : encodeSegs delta (rowSpecs l) rows with
    | mk w16 w32 =>
      simp only [henc] at h
      injection h with hinner
      subst hinner
      have hfit : RowsFit (rowSpecs l) rows := splitRows_fit _ _ _ hs
      have hflat : rows.flatten = src := splitRows_flatten _ _ _ hs
      have hsv : SpecsValid (rowSpecs l) := specsValid_rowSpecs l hvalid
      have hcounts := encodeSegs_counts delta (rowSpecs l) rows w16 w32 hfit henc
      have hlen16 : w16.length = countOfSize (rowSpecs l) 2 := hcounts.1
      have hlen32 : w32.length = countOfSize (rowSpecs l) 4 := hcounts.2
      have hrows : decodeRows delta (rowSpecs l) w16 w32 = some rows :=
        decodeRows_encodeSegs delta (rowSpecs l) rows w16 w32 hfit hsv henc
      have ht1 := takeSegment16 w16 (segment32 w32)
      have ht2 : takeSegment (w32.length * 4) (w32.length != 0) (segment32 w32) =
          some (plane32 w32, []) := by
        simpa using takeSegment32 w32 []
      unfold decodeInner
      dsimp only
      rw [show bytesOfSize (rowSpecs l) 2 = w16.length * 2 by
            unfold bytesOfSize; rw [hlen16]]
      rw [bool_mul2_ne]
      rw [ht1]
      dsimp only
      rw [show bytesOfSize (rowSpecs l) 4 = w32.length * 4 by
            unfold bytesOfSize; rw [hlen32]]
      rw [bool_mul4_ne]
      rw [ht2]
      dsimp only
      rw [unplane16_plane16, unplane32_plane32]
      dsimp only
      rw [hrows]
      dsimp only
      simp [hflat]

end Exr.ZstdExr



