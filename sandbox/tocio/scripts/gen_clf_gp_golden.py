#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's CLF `GradingPrimary` golden fixtures with
OpenColorIO 2.5.2. Run with a Python that has PyOpenColorIO installed."""
import struct
import tempfile
import os
import PyOpenColorIO as ocio

PIXEL = [0.5, 0.4, 0.3, 1.0]

CASES = [
    ("linear", '<Contrast rgb="1.1 1.1 1.1" master="1.1"/>'
               '<Exposure rgb="0.5 0.5 0.5" master="0.5"/><Pivot contrast="0.18"/>'),
    ("linearRev", '<Contrast rgb="1.1 1.1 1.1" master="1.1"/>'
                  '<Exposure rgb="0.5 0.5 0.5" master="0.5"/>'),
    ("video", '<Contrast rgb="1.2 1.1 1.0" master="1.15"/>'
              '<Gain rgb="1.1 1.0 0.9" master="1.0"/><Lift rgb="0.02 0.01 0.0" master="0.01"/>'
              '<Saturation master="1.2"/>'),
    ("videoRev", '<Contrast rgb="1.2 1.1 1.0" master="1.15"/>'
                 '<Gain rgb="1.1 1.0 0.9" master="1.0"/><Lift rgb="0.02 0.01 0.0" master="0.01"/>'),
    ("log", '<Brightness rgb="0.1 0.05 0.0" master="0.05"/>'
            '<Contrast rgb="1.05 1.05 1.05" master="1.05"/>'
            '<Gamma rgb="1.1 1.0 0.9" master="1.0"/>'
            '<Saturation master="0.8"/><Clamp black="0.0" white="1.0"/>'),
    ("logRev", '<Brightness rgb="0.1 0.05 0.0" master="0.05"/>'
               '<Contrast rgb="1.05 1.05 1.05" master="1.05"/>'
               '<Gamma rgb="1.1 1.0 0.9" master="1.0"/>'),
    ("linear", '<Offset rgb="0.02 -0.01 0.0" master="0.0"/>'
               '<Exposure rgb="0.3 0.2 0.1" master="0.1"/>'
               '<Pivot contrast="0.18" black="0.0" white="1.0"/>'),
    ("log", ''),
]

def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]

tmp = tempfile.mkdtemp(prefix="ocio_clf_gp_")
out = []
out.append("/* Made by scripts/gen_clf_gp_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("static const struct { const char *style; const char *body; float rgb[3]; } CLF_GP_GOLDEN[] = {")
for ci, (style, body) in enumerate(CASES):
    ctf = ('<?xml version="1.0" encoding="UTF-8"?>\n'
           '<ProcessList id="gp" name="gp" version="2.0">\n'
           '<GradingPrimary inBitDepth="32f" outBitDepth="32f" style="%s">\n'
           '%s\n</GradingPrimary>\n</ProcessList>\n') % (style, body)
    path = os.path.join(tmp, "gp_%d.ctf" % ci)
    with open(path, "w") as f:
        f.write(ctf)
    try:
        p = ocio.Config.CreateRaw().getProcessor(ocio.FileTransform(src=path))
        px = p.getDefaultCPUProcessor().applyRGBA(PIXEL)
        vals = ", ".join("%.9gf" % v for v in px[:3])
        out.append('    {"%s", "%s", {%s}},' % (style, body.replace('"', '\\"'), vals))
    except Exception as e:
        print("skip case", style, str(e).splitlines()[0][:100])
out.append("};")
open("sandbox/tocio/tests/golden/clf_gp_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases" % len(out))
