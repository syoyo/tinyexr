/-
  nanojpxl - Lean 4 model of the TinyEXR profile of JPEG XL.

  Self-contained package: no dependencies beyond the Lean core library
  bundled with the toolchain.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Lake
open Lake DSL

package nanojpxl where
  leanOptions := #[⟨`warningAsError, true⟩]

@[default_target]
lean_lib NanoJpxl where
  globs := #[.andSubmodules `NanoJpxl]

/-- Differential checker: decoder model against libjxl output. -/
lean_exe njcheck where
  root := `NjCheck
