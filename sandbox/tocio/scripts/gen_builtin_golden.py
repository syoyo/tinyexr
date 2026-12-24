#!/usr/bin/env python3
"""
gen_builtin_golden.py - reference values for every OpenColorIO built-in transform.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_builtin_golden.py [out.tsv]

Writes one line per style and direction: `fwd|inv`, the style, then pixels of six
float bit patterns (RGB in, RGB out), tab separated. The inputs suit the side they
enter: scene values up to 100, code values from -0.1 to 1.2, and for an inverse
output transform what the forward one produced. The optimizer is off, so that OCIO
does not replace the maths by a lookup table of its own.

tests/toc_builtin_check.c and lean/BuiltinCheck.lean read the result.
"""
import os
import random
import struct
import sys

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "builtin_golden.tsv")
LINEAR_INPUT = ("ACES-OUTPUT", "ACES-LMT", "UTILITY", "DISPLAY", "CURVE - LINEAR",
                "IDENTITY")
SCENE = [(0.18, 0.18, 0.18), (0.0, 0.0, 0.0), (1.0, 1.0, 1.0), (0.9, 0.1, 0.05),
         (0.02, 0.3, 0.6), (-0.01, 0.05, 0.02), (16.0, 12.0, 9.0)]
CODE = [(0.0, 0.0, 0.0), (0.4, 0.4, 0.4), (1.0, 1.0, 1.0), (0.7, 0.3, 0.2),
        (0.05, 0.1, 0.02), (-0.05, 0.5, 1.1)]
PIXELS = 12


def processor(config, style, inverse):
    t = ocio.BuiltinTransform(style)
    if inverse:
        t.setDirection(ocio.TRANSFORM_DIR_INVERSE)
    return config.getProcessor(t).getOptimizedCPUProcessor(ocio.OPTIMIZATION_NONE)


def f32(rgb):
    return struct.unpack("3f", struct.pack("3f", *rgb))


def scene(rng):
    base = 10 ** rng.uniform(-3, 1.7)
    return [base * 10 ** rng.uniform(-0.6, 0.6) for _ in range(3)]


def main():
    rng = random.Random(7)
    config = ocio.Config.CreateRaw()
    out = ["# OpenColorIO %s built-in transforms; see scripts/gen_builtin_golden.py"
           % ocio.__version__]
    for style, _ in ocio.BuiltinTransformRegistry().getBuiltins():
        linear = style.startswith(LINEAR_INPUT) or style == "CURVE - HLG-OETF"
        for inverse in (False, True):
            cpu = processor(config, style, inverse)
            if linear != inverse or style.startswith("ACES-OUTPUT"):
                pts = SCENE + [scene(rng) for _ in range(PIXELS - len(SCENE))]
            else:
                pts = CODE + [[rng.uniform(-0.1, 1.2) for _ in range(3)]
                              for _ in range(PIXELS - len(CODE))]
            if inverse and style.startswith("ACES-OUTPUT"):
                fwd = processor(config, style, False)
                pts = [[0.97 * v for v in fwd.applyRGB(list(f32(p)))] for p in pts]
            row = ["inv" if inverse else "fwd", style]
            for p in map(f32, pts):
                bits = struct.pack("6f", *p, *cpu.applyRGB(list(p)))
                row.append(" ".join("%08x" % u for u in struct.unpack("6I", bits)))
            out.append("\t".join(row))
    with open(sys.argv[1] if len(sys.argv) > 1 else OUT, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
