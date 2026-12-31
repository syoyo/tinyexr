#!/usr/bin/env python3
"""Turn exr_mip_generate vectors into Rocq equalities checked by conversion.

Input line format (from test/v3/mip_vectors.c):
    dims <w> <h> <round_up:0|1> <nlevels> <w0> <h0> ...
Output: a Rocq file with one `Example` per vector proved by `eq_refl`.
"""
import sys


def main() -> int:
    path = sys.argv[1] if len(sys.argv) > 1 else "build/lean-gen/mip_vectors.txt"
    print("From Stdlib Require Import List.")
    print("Import ListNotations.")
    print("Require Import Mip.")
    print()
    n = 0
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            fields = line.split()
            if not fields or fields[0] != "dims":
                continue
            w, h, up, nlev = (int(x) for x in fields[1:5])
            nums = [int(x) for x in fields[5:]]
            pairs = [(nums[2 * i], nums[2 * i + 1]) for i in range(len(nums) // 2)]
            expected = "[" + "; ".join(f"({a},{b})" for a, b in pairs) + "]"
            up_bool = "true" if up else "false"
            print(f"Example mip_v{n} : ExrMip.mipDims {w} {h} {up_bool} = {expected} "
                  ":= eq_refl.")
            n += 1
    print(f"(* {n} vectors *)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
