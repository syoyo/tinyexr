#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's YAML 1.1 special-float (.inf/.nan) golden fixtures with
OpenColorIO 2.5.2. Run with a Python that has PyOpenColorIO installed."""
import struct
import PyOpenColorIO as ocio

CFG = """ocio_profile_version: 2.5
strictparsing: true
roles: {default: Linear, scene_linear: Ref}
displays: {sRGB: [{name: Raw, colorspace: Linear}]}
colorspaces:
  - !<ColorSpace>
    name: Linear
    to_reference: %s
  - !<ColorSpace>
    name: Ref
"""

PIXEL = [0.5, 0.4, 0.3, 1.0]

IDENTITY_MATRIX = ("matrix: [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1], ")

CASES = [
    ("ExponentTransform", "value: [.nan, 1, 1, 1]"),
    ("ExponentTransform", "value: [.NaN, 1, 1, 1]"),
    ("ExponentTransform", "value: [.NAN, 1, 1, 1]"),
    ("ExponentTransform", "value: [.inf, 1, 1, 1]"),
    ("ExponentTransform", "value: [+.inf, 1, 1, 1]"),
    ("ExponentTransform", "value: [-.inf, 1, 1, 1]"),
    ("ExponentTransform", "value: [.INF, 1, 1, 1]"),
    ("ExponentTransform", "value: [-.INF, 1, 1, 1]"),
    ("ExponentTransform", "value: [+.INF, 1, 1, 1]"),
    ("ExponentTransform", "value: [-.nan, 1, 1, 1]"),
    ("MatrixTransform", IDENTITY_MATRIX + "offset: [.inf, 0, 0, 0]"),
    ("MatrixTransform", IDENTITY_MATRIX + "offset: [-.inf, 0, 0, 0]"),
    ("MatrixTransform", IDENTITY_MATRIX + "offset: [.nan, 0, 0, 0]"),
    ("CDLTransform", "slope: [.inf, 1, 1]"),
    ("CDLTransform", "slope: [.nan, 1, 1]"),
    ("ExponentTransform", "value: [2, 1, 1, 1]"),
]

def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]

out = []
out.append("/* Made by scripts/gen_special_float_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("#define SPECIAL_FLOAT_CFG_HEAD \\\n"
           '    "ocio_profile_version: 2.5\\n" \\\n'
           '    "strictparsing: true\\n" \\\n'
           '    "roles: {default: Linear, scene_linear: Ref}\\n" \\\n'
           '    "displays: {sRGB: [{name: Raw, colorspace: Linear}]}\\n" \\\n'
           '    "colorspaces:\\n" \\\n'
           '    "  - !<ColorSpace>\\n" \\\n'
           '    "    name: Linear\\n" \\\n'
           '    "    to_reference: "')
out.append('#define SPECIAL_FLOAT_CFG_TAIL \\\n'
           '    "\\n" \\\n'
           '    "  - !<ColorSpace>\\n" \\\n'
           '    "    name: Ref\\n"')
out.append("static const struct { const char *transform; int ok; uint32_t rgb[3]; } SPECIAL_FLOAT_GOLDEN[] = {")
for tag, params in CASES:
    transform = "!<" + tag + "> { " + params + " }"
    try:
        cfg = ocio.Config.CreateFromStream(CFG % transform)
        px = cfg.getProcessor("Linear", "Ref").getDefaultCPUProcessor().applyRGBA(PIXEL)
        vals = ", ".join("0x%08xu" % bits(v) for v in px[:3])
        out.append('    {"%s", 1, {%s}},' % (transform.replace('"', '\\"'), vals))
    except Exception:
        out.append('    {"%s", 0, {0, 0, 0}},' % transform.replace('"', '\\"'))
out.append("};")
open("sandbox/tocio/tests/golden/special_float_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases" % len(CASES))
