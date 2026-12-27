/-
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Tocio.ProcessorModel
open Tocio

def check (name : String) (result : Except String (List COp × Nat)) (expected : Option Nat) : IO Unit := do
  match result, expected with
  | .ok (ops, left), some want =>
    unless ops.isEmpty && left == want do throw (IO.userError s!"{name}: unexpected output or remaining budget {left}")
  | .error "PARSE", none => pure ()
  | _, _ => throw (IO.userError s!"{name}: wrong result")

def main : IO Unit := do
  let empty : YTree := .scalar none ""
  let root : YTree := .map none []
  let text := "ocio_profile_version: 2\ncolorspaces:\n  - !<ColorSpace> {name: lin}\nlooks:\n  - !<Look>\n    name: simple\n    process_space: lin\n    transform: !<GroupTransform> {children: []}\ndisplays:\n  screen:\n    - !<View> {name: view, colorspace: lin, looks: simple}\n"
  let some config := yamlParse text | throw (IO.userError "config parse")
  for invert in [false, true] do
    for children in [99997, 99998, 99999] do
      let inner : YTree := .map (some "GroupTransform") [("children", .seq none (List.replicate children empty))]
      let outer : YTree := .map (some "GroupTransform") [("children", .seq none [inner])]
      let expected := if children ≤ 99998 then some (100000 - children - 2) else none
      check s!"nested group {children} inverse {invert}" ((pWalk [] root 0 procFuel outer invert).run 100000) expected
    for remaining in [3, 2, 1] do
      let expected := if remaining ≥ 2 then some (remaining - 2) else none
      check s!"look {remaining} inverse {invert}" ((pApplyLooks [] config 0 procFuel [("simple", invert)] (some "lin")).run remaining) expected
      check s!"display {remaining} inverse {invert}" ((pDisplayView [] config 0 procFuel "lin" "screen" "view" invert false true).run remaining) expected
  IO.println "shared budget matches nested group, look and display boundaries"
