# `rocq/` — Rocq (Coq) formalization mirror

Small, self-contained Rocq mirror of the Lean models in `lean/Exr/`. These
files are independently machine-checked; they are not wired into the C
differential gates (the Lean models carry the C-vs-model vector gates).

Build:

```sh
make rocq-check        # rocq compile (or coqc fallback) if a toolchain exists
make rocq-mip-diff     # check C exr_mip_generate vectors against the Rocq model
make rocq-tile-diff    # check C exr_ceil_div_pos vectors against the Rocq model
make rocq-budget-diff  # check C exr_flat_planes_size vectors against the Rocq model
```

`rocq-mip-diff` reads the same `test/v3/mip_vectors.c` vectors as the Lean
`mip-diff` gate, emits one Rocq `Example ... := eq_refl` per vector via
`gen_mip_vectors.py`, and compiles it. Both provers therefore validate the
same C output.

| File | Mirrors | Proved |
| --- | --- | --- |
| `Mip.v` | `lean/Exr/Mip.lean` | `level_dim_step` positivity, `≤ s`, strict decrease for `s > 1`; downsample spans are non-empty, contiguous, start at 0 and end at `s` under `0 < d ≤ s` (a partition of `[0, s)`). |
| `TileGeom.v` | `lean/Exr/TileGeom.lean` | 64-bit ceil-division positivity and coverage (`v ≤ d * ceilDivPos v d`). |
| `ImageBudget.v` | `lean/Exr/ImageBudget.lean` | Plane-slot byte budget (`flatPlanesSize`) and budget rejection monotonicity (`budgetReject_mono`). |

Compiled artifacts (`*.vo`, `*.vos`, `*.vok`, `*.glob`, `.*.aux`) are ignored.
