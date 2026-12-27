#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's look-alternative (`a | b`) golden fixtures with
OpenColorIO 2.5.2. Run with a Python that has PyOpenColorIO installed."""
import os
import struct
import tempfile
import PyOpenColorIO as ocio

SPI = ("Version 1\nFrom 0.0 1.0\nLength 2\nComponents 3\n{\n"
       "0 0 0\n1 1 1\n}\n")

CFG = """ocio_profile_version: 2.5
strictparsing: true
search_path: "%s"
roles: {default: lin, scene_linear: lin}
displays:
  sRGB:
    - !<View> {name: v_alt, colorspace: out, looks: "%s"}
looks:
  - !<Look>
    name: file_look
    process_space: lin
    transform: !<FileTransform> {src: %s}
  - !<Look>
    name: missing_look
    process_space: lin
    transform: !<FileTransform> {src: missing.spi1d}
  - !<Look>
    name: good
    process_space: lin
    transform: !<ExponentTransform> {value: [2, 1, 1, 1]}
  - !<Look>
    name: bad
    process_space: lin
    transform: !<ExponentTransform> {value: [0.5, 1, 1, 1]}
colorspaces:
  - !<ColorSpace>
    name: lin
  - !<ColorSpace>
    name: out
    from_scene_reference: !<ExponentTransform> {value: [0.5, 1, 1, 1]}
"""

# (looks string, file_look's src, direction)
CASES = [
    ("file_look", "ok.spi1d", "FORWARD"),
    ("file_look", "missing.spi1d", "FORWARD"),
    ("file_look | good", "missing.spi1d", "FORWARD"),
    ("file_look | good", "ok.spi1d", "FORWARD"),
    ("missing_look | good", "ok.spi1d", "FORWARD"),
    ("missing_look | missing_look", "ok.spi1d", "FORWARD"),
    ("good | file_look", "missing.spi1d", "FORWARD"),
    ("missing | good", "ok.spi1d", "FORWARD"),
]

def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]

tmp = tempfile.mkdtemp(prefix="ocio_look_alt_")
with open(os.path.join(tmp, "ok.spi1d"), "w") as f:
    f.write(SPI)

out = []
out.append("/* Made by scripts/gen_look_alt_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("static const struct { const char *looks; const char *src; int inverse; "
           "int ok; float rgb[3]; } LOOK_ALT_GOLDEN[] = {")
for looks, src, direction in CASES:
    try:
        c = ocio.Config.CreateFromStream(CFG % (tmp, looks, src))
        d = (ocio.TRANSFORM_DIR_INVERSE if direction == "INVERSE"
             else ocio.TRANSFORM_DIR_FORWARD)
        p = c.getProcessor("lin", "sRGB", "v_alt", d)
        px = p.getDefaultCPUProcessor().applyRGBA([0.5, 0.4, 0.3, 1.0])
        vals = ", ".join("%.9gf" % v for v in px[:3])
        out.append('    {"%s", "%s", %d, 1, {%s}},' %
                   (looks, src, int(direction == "INVERSE"), vals))
    except Exception as e:
        out.append('    {"%s", "%s", %d, 0, {0, 0, 0}}, /* %s */' %
                   (looks, src, int(direction == "INVERSE"),
                    str(e).splitlines()[0][:60].replace("*/", "")))
out.append("};")
open("sandbox/tocio/tests/golden/look_alt_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases to %s" % (len(CASES), tmp))
