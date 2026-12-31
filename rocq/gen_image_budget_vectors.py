#!/usr/bin/env python3
"""Turn exr_flat_planes_size vectors into Rocq equalities.

Input line format (from test/v3/image_budget_vectors.c):
    <w> <h> <nc> <xs,ys,pt>... <size>
"""
import sys


def main() -> int:
    path = sys.argv[1] if len(sys.argv) > 1 else "build/lean-gen/image_budget_vectors.txt"
    print("From Stdlib Require Import List.")
    print("Import ListNotations.")
    print("Require Import ImageBudget.")
    print()
    n = 0
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            v = [int(x) for x in line.split()]
            if len(v) < 4:
                continue
            w, h, nc = v[0], v[1], v[2]
            if w <= 0 or h <= 0 or len(v) != 3 + nc * 3 + 1:
                continue
            chans = []
            for c in range(nc):
                xs, ys, pt = v[3 + c * 3 : 6 + c * 3]
                chans.append(f"(({xs},{ys}),{pt})")
            want = v[-1]
            clist = "[" + "; ".join(chans) + "]"
            print(f"Example ib_v{n} : ExrImageBudget.flatPlanesSize {clist} {w} {h} "
                  f"= {want} := eq_refl.")
            n += 1
    print(f"(* {n} vectors *)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
