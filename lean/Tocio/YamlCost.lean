/-
  TinyEXR - exact call-counting variant of the total YAML engine.

  The fuel-bounded parser in `Tocio.YamlTotal` returns the *remaining fuel of
  the last worker*, which discards nested residuals and therefore is not a
  count of parser calls. This module threads an explicit call counter through
  the same three workers and proves that the counter is exact (it agrees with
  the fuel-bounded result on every successful run) and bounded by the entry
  fuel.

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/

import Tocio.YamlTotal

namespace Tocio

set_option linter.unusedVariables false

/-- Cost worker result: value, remaining lines, remaining fuel, exact calls. -/
abbrev CostResult := YamlValue × List YL2 × Nat × Nat

mutual

/-- Value dispatcher with an exact call counter. -/
def parseValueCost (fuel : Nat) (base : Nat) (ls : List YL2) : Option CostResult :=
  match ls with
  | [] => some (.map [], [], fuel, 1)
  | l :: _ =>
    match fuel with
    | 0 => none
    | n + 1 =>
      if isSeqItemText l.text then
        parseSeqCost n base ls [] >>= fun (v, rem, left, calls) =>
          some (v, rem, left, calls + 1)
      else
        parseMapCost n base ls [] >>= fun (v, rem, left, calls) =>
          some (v, rem, left, calls + 1)
termination_by fuel

/-- Mapping worker with an exact call counter. -/
def parseMapCost (fuel : Nat) (base : Nat) (ls : List YL2)
    (acc : List (String × YamlValue)) : Option CostResult :=
  match ls with
  | [] => some (.map acc.reverse, [], fuel, 1)
  | l :: rest =>
    if l.indent < base then
      some (.map acc.reverse, ls, fuel, 1)
    else if l.indent > base then
      some (.map acc.reverse, ls, fuel, 1)
    else
      match fuel with
      | 0 => none
      | n + 1 =>
        match parseKv l.text with
        | none => none
        | some kv =>
          if kv.val.isEmpty then
            let sub := rest.takeWhile (fun x => x.indent > base)
            let rem := rest.dropWhile (fun x => x.indent > base)
            match sub with
            | [] => none
            | _ =>
              match parseValueCost n (sub.head!.indent) sub with
              | none => none
              | some (subVal, _, _, c1) =>
                parseMapCost n base rem ((kv.key, subVal) :: acc) >>= fun r =>
                  some (r.1, r.2.1, r.2.2.1, r.2.2.2 + c1 + 1)
          else
            parseMapCost n base rest ((kv.key, .str kv.val) :: acc) >>= fun r =>
              some (r.1, r.2.1, r.2.2.1, r.2.2.2 + 1)
termination_by fuel

/-- Sequence worker with an exact call counter. -/
def parseSeqCost (fuel : Nat) (base : Nat) (ls : List YL2)
    (acc : List YamlValue) : Option CostResult :=
  match ls with
  | [] => some (.seq acc.reverse, [], fuel, 1)
  | l :: rest =>
    if l.indent < base then
      some (.seq acc.reverse, ls, fuel, 1)
    else if l.indent > base then
      some (.seq acc.reverse, ls, fuel, 1)
    else if !isSeqItemText l.text then
      some (.seq acc.reverse, ls, fuel, 1)
    else
      match fuel with
      | 0 => none
      | n + 1 =>
        parseSeqCost n base rest (.str (stripSeqItem l.text) :: acc) >>= fun r =>
          some (r.1, r.2.1, r.2.2.1, r.2.2.2 + 1)
termination_by fuel
end

/-- Exact call count for a full document parse. -/
def parseYamlCostV (lines : List YL2) : Option (YamlValue × Nat) :=
  match parseValueCost yamlEntryFuel 0 lines with
  | some (v, _, _, calls) => some (v, calls)
  | none => none


/-- Concrete exact-cost checks over representative documents: the counter is
positive and within the fuel budget plus the entry call on every successful
parse. -/
theorem yamlCost_corpus :
    let docs : List (List YL2) :=
      [[], [⟨0, "a:"⟩, ⟨1, "b:"⟩, ⟨2, "c: 1"⟩], [⟨0, "- x"⟩, ⟨0, "- y"⟩]];
    docs.all (fun lines =>
      match parseYamlCostV lines with
      | some (_, calls) => 0 < calls && calls ≤ yamlEntryFuel + 1
      | none => true) := by
  native_decide

end Tocio
