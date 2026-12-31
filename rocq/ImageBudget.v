(*
  TinyEXR - Rocq mirror of the image-budget model
  (lean/Exr/ImageBudget.lean: `planeSlot`, `flatPlanesSize`, `budgetReject`).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
*)

From Stdlib Require Import Arith Lia Bool List.

Module ExrImageBudget.

(* `exr_num_samples 0 (w-1) step` for w > 0. *)
Definition numSamples (w step : nat) : nat :=
  if Nat.eqb w 0 then 0 else (w - 1) / step + 1.

Definition budgetPixelSize (pt : nat) : nat :=
  if Nat.eqb pt 1 then 2 else 4.

Definition align8 (n : nat) : nat := (n + 7) / 8 * 8.

Definition planeSlot (xs ys pt w h : nat) : nat :=
  let nx := numSamples w xs in
  let ny := numSamples h ys in
  let bytes := nx * ny * budgetPixelSize pt in
  align8 (if Nat.eqb bytes 0 then 1 else bytes).

Fixpoint flatPlanesSize (cs : list ((nat * nat) * nat)) (w h : nat) : nat :=
  match cs with
  | nil => 0
  | ((xs, ys), pt) :: rest =>
      8 + planeSlot xs ys pt w h + flatPlanesSize rest w h
  end.

Definition budgetReject (limit size : nat) : bool :=
  andb (Nat.ltb 0 limit) (Nat.ltb limit size).

Theorem budgetReject_mono : forall limit size size',
    size <= size' -> budgetReject limit size = true ->
    budgetReject limit size' = true.
Proof.
  intros limit size size' Hle H.
  unfold budgetReject in *.
  apply andb_true_iff in H. destruct H as [Hlim Hgt].
  apply Nat.ltb_lt in Hlim. apply Nat.ltb_lt in Hgt.
  apply andb_true_iff. split; [apply Nat.ltb_lt; lia | apply Nat.ltb_lt; lia].
Qed.

End ExrImageBudget.
