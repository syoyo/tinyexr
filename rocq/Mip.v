(*
  TinyEXR - Rocq (Coq) mirror of the mipmap geometry model in lean/Exr/Mip.lean.

  Models `level_dim_step` and the box-downsample source spans used by
  `downsample_rows` in `src/exr_mip.c`.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
*)

From Stdlib Require Import Arith Lia List.
Import ListNotations.

Module ExrMip.

Definition levelDimStep (s : nat) (up : bool) : nat :=
  let n := if up then (s + 1) / 2 else s / 2 in
  if n <? 1 then 1 else n.

Lemma levelDimStep_pos : forall s up, 0 < levelDimStep s up.
Proof.
  intros s up. unfold levelDimStep.
  destruct (Nat.ltb (if up then (s + 1) / 2 else s / 2) 1) eqn:E.
  - lia.
  - apply Nat.ltb_ge in E. lia.
Qed.

Lemma levelDimStep_le : forall s up, 1 <= s -> levelDimStep s up <= s.
Proof.
  intros s up Hs. unfold levelDimStep.
  destruct (Nat.ltb (if up then (s + 1) / 2 else s / 2) 1) eqn:E.
  - exact Hs.
  - apply Nat.ltb_ge in E. destruct up.
    + change ((s + 1) / 2 <= s). apply Nat.Div0.div_le_upper_bound. lia.
    + change (s / 2 <= s). apply Nat.Div0.div_le_upper_bound. lia.
Qed.

Lemma levelDimStep_lt : forall s up, 1 < s -> levelDimStep s up < s.
Proof.
  intros s up Hs. unfold levelDimStep.
  destruct (Nat.ltb (if up then (s + 1) / 2 else s / 2) 1) eqn:E.
  - lia.
  - apply Nat.ltb_ge in E. destruct up.
    + change ((s + 1) / 2 < s). apply Nat.Div0.div_lt_upper_bound. lia.
    + change (s / 2 < s). apply Nat.Div0.div_lt_upper_bound. lia.
Qed.

Fixpoint mipDimsAux (w h : nat) (up : bool) (fuel : nat) {struct fuel}
    : list (nat * nat) :=
  match fuel with
  | O => []
  | S f =>
      (w, h) :: (if andb (w <=? 1) (h <=? 1) then []
                 else mipDimsAux (levelDimStep w up) (levelDimStep h up) up f)
  end.

Definition mipDims (w h : nat) (up : bool) : list (nat * nat) :=
  mipDimsAux w h up (w + h + 1).

Definition spanStart (i s d : nat) : nat := i * s / d.

Definition spanEndRaw (i s d : nat) : nat := (i + 1) * s / d.

Definition spanEnd (i s d : nat) : nat :=
  let a := spanStart i s d in
  let b := spanEndRaw i s d in
  let b := if Nat.leb b a then a + 1 else b in
  Nat.min b s.

Lemma span_step : forall i s d,
    0 < d ->
    (i * s + d) / d = i * s / d + 1.
Proof.
  intros i s d Hd.
  replace (i * s + d) with (i * s + 1 * d) by lia.
  rewrite Nat.div_add by lia.
  reflexivity.
Qed.

Lemma spanEndRaw_gt_start : forall s d i,
    0 < d -> d <= s -> spanStart i s d < spanEndRaw i s d.
Proof.
  intros s d i Hd Hds.
  unfold spanStart, spanEndRaw.
  replace ((i + 1) * s) with (i * s + s) by ring.
  pose proof span_step i s d Hd as Hstep.
  pose proof @Nat.Div0.div_le_mono (i * s + d) (i * s + s) d ltac:(lia) as Hle.
  lia.
Qed.

Lemma spanEndRaw_le : forall s d i,
    0 < d -> i < d -> spanEndRaw i s d <= s.
Proof.
  intros s d i Hd Hid.
  unfold spanEndRaw.
  assert (Hle : (i + 1) * s <= s * d) by nia.
  pose proof @Nat.Div0.div_le_mono ((i + 1) * s) (s * d) d Hle as Hdiv.
  rewrite Nat.div_mul in Hdiv by lia.
  exact Hdiv.
Qed.

Lemma spanEnd_eq_raw : forall s d i,
    0 < d -> d <= s -> i < d -> spanEnd i s d = spanEndRaw i s d.
Proof.
  intros s d i Hd Hds Hid.
  unfold spanEnd.
  pose proof spanEndRaw_gt_start s d i Hd Hds as Hgt.
  pose proof spanEndRaw_le s d i Hd Hid as Hle.
  destruct (Nat.leb (spanEndRaw i s d) (spanStart i s d)) eqn:E.
  - apply Nat.leb_le in E. lia.
  - apply Nat.leb_gt in E.
    apply Nat.min_l. lia.
Qed.

Lemma spanEnd_eq_next : forall s d i,
    0 < d -> d <= s -> i < d -> spanEnd i s d = spanStart (i + 1) s d.
Proof.
  intros s d i Hd Hds Hid.
  rewrite spanEnd_eq_raw by lia.
  unfold spanEndRaw, spanStart. reflexivity.
Qed.

Lemma spanStart_zero : forall s d, spanStart 0 s d = 0.
Proof. intros s d. unfold spanStart. rewrite Nat.mul_0_l. apply Nat.Div0.div_0_l. Qed.

Lemma spanEnd_last : forall s d,
    0 < d -> d <= s -> spanEnd (d - 1) s d = s.
Proof.
  intros s d Hd Hds.
  rewrite spanEnd_eq_raw by lia.
  unfold spanEndRaw.
  replace (d - 1 + 1) with d by lia.
  rewrite Nat.mul_comm. apply Nat.div_mul. lia.
Qed.

Lemma span_nonempty : forall s d i,
    0 < d -> d <= s -> i < d -> spanStart i s d < spanEnd i s d.
Proof.
  intros s d i Hd Hds Hid.
  rewrite spanEnd_eq_raw by lia.
  apply spanEndRaw_gt_start; lia.
Qed.

End ExrMip.
