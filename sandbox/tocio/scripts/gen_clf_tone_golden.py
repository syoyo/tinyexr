#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's CLF `GradingTone` golden fixtures with
OpenColorIO 2.5.2. Run with a Python that has PyOpenColorIO installed."""
import os
import tempfile
import PyOpenColorIO as ocio

PIXEL = [0.5, 0.4, 0.3, 1.0]

CASES = [
    ('<GradingTone inBitDepth="32f" outBitDepth="32f" style="log">'
     '<Shadows rgb="1.1 1.0 0.9" master="1.0" start="0.5" pivot="-7"/>'
     '</GradingTone>', 2.0),
    ('<GradingTone inBitDepth="32f" outBitDepth="32f" style="linear">'
     '<Midtones rgb="1.2 1.1 1.0" master="1.0" center="0.4" width="0.6"/>'
     '</GradingTone>', 2.0),
    ('<GradingTone inBitDepth="32f" outBitDepth="32f" style="videoRev">'
     '<Highlights rgb="1.1 1.2 1.0" master="1.0" start="0.3" pivot="1"/>'
     '<SContrast master="1.2"/></GradingTone>', 2.0),
    ('<GradingTone inBitDepth="32f" outBitDepth="32f" style="log">'
     '<Whites rgb="1.1 1.1 1.1" master="1.0" start="0.4" width="0.5"/>'
     '<Blacks rgb="0.9 0.95 1.0" master="1.0" start="0.4" width="0.5"/>'
     '</GradingTone>', 2.0),
]

tmp = tempfile.mkdtemp(prefix="ocio_clf_tone_")
out = []
out.append("/* Made by scripts/gen_clf_tone_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("static const struct { const char *xml; float rgb[3]; } CLF_TONE_GOLDEN[] = {")
for ci, (body, ver) in enumerate(CASES):
    ctf = ('<?xml version="1.0" encoding="UTF-8"?>\n'
           '<ProcessList id="gt" name="gt" version="%.1f">\n%s\n</ProcessList>\n') % (ver, body)
    path = os.path.join(tmp, "t_%d.ctf" % ci)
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
open("sandbox/tocio/tests/golden/clf_tone_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases" % len(CASES))
