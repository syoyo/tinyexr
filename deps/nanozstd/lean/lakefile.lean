/-
  nanozstd - Lean 4 model of the Zstandard frame decoder.

  Self-contained package: no external dependencies beyond the Lean core
  library bundled with the toolchain.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Lake
open Lake DSL

package nanozstd where
  leanOptions := #[⟨`warningAsError, true⟩]

@[default_target]
lean_lib NanoZstd where
  globs := #[`NanoZstd]

/-- Differential vector checker: decodes hard-coded zstd frames and compares
    the result with the bytes produced by libzstd. -/
lean_exe nzcheck where
  root := `NzCheck
