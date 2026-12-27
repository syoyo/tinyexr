#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's CLF halfDomain LUT1D golden pixels with
OpenColorIO 2.5.2. The 65536-entry table is generated analytically as
(i % 1000) / 1000.0 (single channel) so no large fixture is stored."""
import os
import tempfile
import PyOpenColorIO as ocio

PIXELS = [0.5, -0.5, 1.0, 65504.0, -65504.0, 70000.0, 0.0, -0.0, 1e-8, 0.3]

def table():
    return " ".join("%.7g" % ((i % 1000) / 1000.0) for i in range(65536))

body = ('<LUT1D inBitDepth="16f" outBitDepth="32f" halfDomain="true">'
        '<Array dim="65536 1">' + table() + '</Array></LUT1D>')
ctf = ('<?xml version="1.0" encoding="UTF-8"?>\n'
       '<ProcessList id="hd" name="hd" version="2.0">\n' + body + '\n</ProcessList>\n')
tmp = tempfile.mkdtemp(prefix="ocio_clf_halfdomain_")
path = os.path.join(tmp, "hd.clf")
open(path, "w").write(ctf)
p = ocio.Config.CreateRaw().getProcessor(ocio.FileTransform(src=path)).getDefaultCPUProcessor()
out = []
out.append("/* Made by scripts/gen_clf_halfdomain_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("/* Table: data[i] = (i % 1000) / 1000.0, i = binary16 bits of input. */")
out.append("static const struct { float in, out; } CLF_HALFDOMAIN_GOLDEN[] = {")
for x in PIXELS:
    y = p.applyRGBA([x, 0.0, 0.0, 1.0])[0]
    out.append("    {%.9ff, %.9ff}," % (x, y))
out.append("};")
open("sandbox/tocio/tests/golden/clf_halfdomain_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d pixels" % len(PIXELS))
