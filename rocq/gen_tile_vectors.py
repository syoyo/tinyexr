#!/usr/bin/env python3
"""Turn exr_ceil_div_pos vectors into Rocq equalities checked by conversion.

Input line format (from test/v3/tile_geom_vectors.c):
    <value> <divisor> <result>
"""
import sys


def main() -> int:
    path = sys.argv[1] if len(sys.argv) > 1 else "build/lean-gen/tile_geom_vectors.txt"
    print("From Stdlib Require Import Arith.")
    print("Require Import TileGeom.")
    print()
    n = 0
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            fields = line.split()
            if len(fields) != 3:
                continue
            v, d, res = (int(x) for x in fields)
            if v <= 0 or d <= 0:
                continue
            # Coq nat division reduces in unary; keep the proof-relevant
            # vectors small. Large-boundary coverage stays in the Lean gate
            # and in the proved theorem above.
            if v > 100000 or d > 100000:
                continue
            print(f"Example tile_v{n} : ExrTileGeom.ceilDivPos {v} {d} = {res} "
                  ":= eq_refl.")
            n += 1
    print(f"(* {n} vectors *)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
