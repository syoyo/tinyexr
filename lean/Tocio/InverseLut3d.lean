/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause

  Model of lut3d_invert in toc_processor.c for CLF's unit input cube.
  Arithmetic follows the scalar C path with FP contraction disabled.
-/
import Tocio.LutFile
import Tocio.ProcessorParams

namespace Tocio.InverseLut3d

abbrev RGB := Float32 × Float32 × Float32

def zip (f : Float32 → Float32 → Float32) (a b : RGB) : RGB :=
  (f a.1 b.1, f a.2.1 b.2.1, f a.2.2 b.2.2)

def norm2 (v : RGB) : Float32 :=
  let (x, y, z) := v
  x*x + y*y + z*z

def column (f : RGB → RGB) (fx : RGB) (eps x : Float32)
    (replace : Float32 → RGB) : RGB :=
  let d := if x + eps > 1 then -eps else eps
  let u := x + d
  let fp := f (replace (if u < 0 then 0 else u))
  zip (fun a b => (a - b) / d) fp fx

/-- Finite differences step back at the upper boundary. The three columns
    are packed into the same homogeneous matrix as the C solver. -/
def step (f : RGB → RGB) (eps : Float32) (x fx residual : RGB) : Option RGB := do
  let (r, g, b) := x
  let (a0, a1, a2) := column f fx eps r (fun t => (t, g, b))
  let (b0, b1, b2) := column f fx eps g (fun t => (r, t, b))
  let (c0, c1, c2) := column f fx eps b (fun t => (r, g, t))
  let m : List Float32 := [a0,b0,c0,0, a1,b1,c1,0, a2,b2,c2,0, 0,0,0,1]
  let inv ← inv4x4 (m.map fbits)
  let atIdx := fun i => f32of (fuget inv i)
  let (dr, dg, db) := residual
  let update := fun (i : Nat) (v : Float32) =>
    let dx := atIdx i * dr + atIdx (i+1) * dg + atIdx (i+2) * db
    let u := v + dx
    if u < 0 then 0 else if u > 1 then 1 else u
  return (update 0 r, update 4 g, update 8 b)

/-- Count residual evaluations. Singular steps and the iteration cap both
    return the best evaluated point, never an untested Newton update. -/
def solve (f : RGB → RGB) (eps tol2 : Float32) (y : RGB)
    (x best : RGB) (err : Float32) : Nat → RGB × Nat
  | 0 => (best, 0)
  | fuel + 1 =>
    let fx := f x
    let residual := zip (· - ·) y fx
    let rr := norm2 residual
    let best' := if rr < err then x else best
    if rr ≤ tol2 then (best', 1)
    else match step f eps x fx residual with
      | none => (best', 1)
      | some next =>
        let sol := solve f eps tol2 y next best' (if rr < err then rr else err) fuel
        (sol.1, sol.2 + 1)

theorem solve_bound (f : RGB → RGB) (eps tol2 : Float32) (y x best : RGB)
    (err : Float32) (fuel : Nat) :
    (solve f eps tol2 y x best err fuel).2 ≤ fuel := by
  induction fuel generalizing x best err with
  | zero => simp [solve]
  | succ n ih =>
    rw [solve]
    dsimp only
    split
    · simp
    · split
      · simp
      · exact Nat.succ_le_succ (ih _ _ _)

def cells : Nat := 48 * 48 * 48

/-- Row starts use the previous blue plane when available, otherwise the
    previous green row. All other points use their immediate predecessor. -/
def back (i : Nat) : Nat :=
  if i % 48 = 0 then (if i ≥ 2304 then 2304 else 48) else 1

theorem seed_bounds (i : Nat) (h : 0 < i) : back i ≤ i ∧ i - back i < i := by
  unfold back
  split
  · split <;> omega
  · omega

theorem grid_bounds (i : Nat) (h : i < cells) :
    i % 48 < 48 ∧ i / 48 % 48 < 48 ∧ i / 2304 < 48 ∧
    (i / 2304 * 48 + i / 48 % 48) * 48 + i % 48 = i := by
  unfold cells at h
  omega

def target (lo hi : RGB) (i : Nat) : RGB :=
  let coord := fun (a b : Float32) (j : Nat) => a + (b-a) * Float32.ofNat j / 47
  (coord lo.1 hi.1 (i % 48), coord lo.2.1 hi.2.1 (i / 48 % 48),
   coord lo.2.2 hi.2.2 (i / 2304))

def walk (point : Nat → RGB → RGB) (grid : Array RGB) : Nat → Array RGB
  | 0 => grid
  | left + 1 =>
    let i := grid.size
    let seed := if h : i = 0 then (0.5, 0.5, 0.5)
                else grid[i - back i]'(seed_bounds i (by omega)).2
    walk point (grid.push (point i seed)) left

theorem walk_size (point : Nat → RGB → RGB) (grid : Array RGB) (n : Nat) :
    (walk point grid n).size = grid.size + n := by
  induction n generalizing grid with
  | zero => simp [walk]
  | succ n ih => rw [walk, ih, Array.size_push]; omega

def flatten (v : RGB) : List Float32 := [v.1, v.2.1, v.2.2]

def table (point : Nat → RGB → RGB) : List Float32 :=
  (walk point #[] cells).toList.flatMap flatten

theorem table_length (point : Nat → RGB → RGB) : (table point).length = cells * 3 := by
  have h (l : List RGB) : (l.flatMap flatten).length = l.length * 3 := by
    induction l with
    | nil => rfl
    | cons a l ih => simp [flatten, ih, Nat.add_mul]
  rw [table, h, Array.length_toList, walk_size]
  simp

def bake (n : Nat) (data : Array Float32) (tetra : Bool) :
    Option (List Float32 × List Float32 × List Float32) := Id.run do
  let mut lo : RGB := (1e30, 1e30, 1e30)
  let mut hi : RGB := (-1e30, -1e30, -1e30)
  for i in [0:n*n*n] do
    let v : RGB := (data.getD (3*i) 0, data.getD (3*i+1) 0, data.getD (3*i+2) 0)
    lo := zip (fun a b => if b < a then b else a) lo v
    hi := zip (fun a b => if b > a then b else a) hi v
  if !(hi.1 > lo.1 && hi.2.1 > lo.2.1 && hi.2.2 > lo.2.2) then return none
  let interp := if tetra then applyLut3dTetArray else applyLut3dTrilinearArray
  let f := interp n [0,0,0] [1,1,1] data
  let eps := 1 / Float32.ofNat (n - 1) * 0.125
  let tol2 := norm2 (zip (fun a b => 1e-6 * (b - a)) lo hi)
  let point := fun i seed => (solve f eps tol2 (target lo hi i) seed seed 1e30 12).1
  return some (flatten lo, flatten hi, table point)

end Tocio.InverseLut3d
