(*
  TinyEXR - Rocq mirror of the 64-bit ceil-division used by tile geometry
  (lean/Exr/TileGeom.lean: `ceilDivPos_pos`, `ceilDivPos_covers`).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
*)

From Stdlib Require Import Arith Lia.

Module ExrTileGeom.

Definition ceilDivPos (v d : nat) : nat := (v + d - 1) / d.

Theorem ceilDivPos_pos : forall v d,
    0 < v -> 0 < d -> 0 < ceilDivPos v d.
Proof.
  intros v d Hv Hd.
  unfold ceilDivPos.
  apply Nat.div_str_pos.
  lia.
Qed.

Theorem ceilDivPos_covers : forall v d,
    0 < v -> 0 < d -> v <= d * ceilDivPos v d.
Proof.
  intros v d Hv Hd.
  unfold ceilDivPos.
  pose proof Nat.div_mod_eq (v + d - 1) d as Hq.
  destruct (Nat.mod_bound_pos (v + d - 1) d ltac:(lia) ltac:(lia)) as [_ Hm].
  lia.
Qed.

End ExrTileGeom.
