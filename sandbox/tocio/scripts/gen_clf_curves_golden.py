#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's CLF `GradingRGBCurve` / `GradingHueCurve` golden fixtures
with OpenColorIO 2.5.2. Run with a Python that has PyOpenColorIO installed."""
import os
import tempfile
import PyOpenColorIO as ocio

PIXEL = [0.5, 0.4, 0.3, 1.0]

CASES = [
    ('<GradingRGBCurve inBitDepth="32f" outBitDepth="32f" style="log">'
     '<Red><ControlPoints>0 0 0.5 0.6 1 1</ControlPoints></Red>'
     '<Green><ControlPoints>0 0 1 1</ControlPoints><Slopes>1 1</Slopes></Green>'
     '<Master><ControlPoints>0 0 0.25 0.2 0.75 0.8 1 1</ControlPoints></Master>'
     '</GradingRGBCurve>', 2.0),
    ('<GradingRGBCurve inBitDepth="32f" outBitDepth="32f" style="linearRev">'
     '<Blue><ControlPoints>0 0 0.5 0.7 1 1</ControlPoints></Blue>'
     '</GradingRGBCurve>', 2.0),
    ('<GradingRGBCurve inBitDepth="32f" outBitDepth="32f" style="video" '
     'bypassLinToLog="true">'
     '<Red><ControlPoints>0 0 1 1.2</ControlPoints></Red>'
     '</GradingRGBCurve>', 2.0),
    ('<GradingHueCurve inBitDepth="32f" outBitDepth="32f" style="log">'
     '<HueSat><ControlPoints>0 1 0.25 1.3 0.5 0.8 0.75 1.1 1 1</ControlPoints></HueSat>'
     '<SatLum><ControlPoints>0 0 0.5 0.1 1 0</ControlPoints></SatLum>'
     '</GradingHueCurve>', 2.5),
    ('<GradingHueCurve inBitDepth="32f" outBitDepth="32f" style="video">'
     '<HueHue><ControlPoints>0 0 0.5 0.5 1 1</ControlPoints></HueHue>'
     '<HueSat><ControlPoints>0 0.8 0.5 1.2 1 0.8</ControlPoints></HueSat>'
     '</GradingHueCurve>', 2.5),
]

tmp = tempfile.mkdtemp(prefix="ocio_clf_curves_")
out = []
out.append("/* Made by scripts/gen_clf_curves_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("static const struct { const char *xml; float rgb[3]; } CLF_CURVES_GOLDEN[] = {")
for ci, (body, ver) in enumerate(CASES):
    ctf = ('<?xml version="1.0" encoding="UTF-8"?>\n'
           '<ProcessList id="gc" name="gc" version="%.1f">\n%s\n</ProcessList>\n') % (ver, body)
    path = os.path.join(tmp, "c_%d.ctf" % ci)
    with open(path, "w") as f:
        f.write(ctf)
    try:
        p = ocio.Config.CreateRaw().getProcessor(ocio.FileTransform(src=path))
        px = p.getDefaultCPUProcessor().applyRGBA(PIXEL)
        vals = ", ".join("%.9gf" % v for v in px[:3])
        out.append('    {"%s", {%s}},' % (body.replace('"', '\\"'), vals))
    except Exception as e:
        print("skip case", ci, str(e).splitlines()[0][:120])
out.append("};")
open("sandbox/tocio/tests/golden/clf_curves_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases" % len(CASES))
