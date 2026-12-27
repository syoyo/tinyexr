#!/usr/bin/env python3
"""
gen_clf_ff_golden.py - reference values for the CLF FixedFunction node.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_clf_ff_golden.py [out.h]

Each fixture is CTF text with one FixedFunction node (style names as
OpenColorIO writes them) and what OpenColorIO 2.5.2 makes of four pixels. The
CLF loader in tocio reads the same text from a buffer, so the header is the
whole fixture. tests/toc_test.c reads it.
"""
import os
import sys
import tempfile

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "clf_ff_golden.h")

PIXELS = ((0.5, 0.4, 0.3), (0.2, 0.6, 0.9), (1.0, 0.5, 0.25),
          (0.05, 0.1, 0.15))


def ctf(body, version="2.0"):
    return ('<ProcessList id="gen" name="gen" version="%s">\n%s</ProcessList>\n'
            % (version, body))


def ff(style, params=None):
    p = "" if params is None else ' params="%s"' % " ".join("%.9g" % v for v in params)
    return ('<FixedFunction inBitDepth="32f" outBitDepth="32f" style="%s"%s/>\n'
            % (style, p))


GC13 = (1.147, 1.264, 1.312, 0.815, 0.803, 0.88, 1.2)
ACES2 = (100.0, 0.64, 0.33, 0.3, 0.6, 0.15, 0.06, 0.3127, 0.329)

CASES = [
    ("legacy ACES redmod", ctf(ff("RedMod03Rev").replace("FixedFunction", "ACES"))),
    ("legacy Function hsv", ctf(ff("HSV_TO_RGB").replace("FixedFunction", "Function"))),
    ("legacy ACES surround", ctf('<ACES inBitDepth="32f" outBitDepth="32f" style="Surround">'
                                 '<ACESParams gamma="1.2"/></ACES>\n')),
    ("canonical surround", ctf(ff("Surround", (1.2,)))),
    ("redmod03 fwd", ctf(ff("RedMod03Fwd"))),
    ("redmod03 rev", ctf(ff("RedMod03Rev"))),
    ("redmod10 fwd", ctf(ff("RedMod10Fwd"))),
    ("glow03 fwd", ctf(ff("Glow03Fwd"))),
    ("glow10 rev", ctf(ff("Glow10Rev"))),
    ("darktodim10", ctf(ff("DarkToDim10"))),
    ("dimtodark10", ctf(ff("DimToDark10"))),
    ("gamutcomp13 fwd", ctf(ff("GamutComp13Fwd", GC13))),
    ("gamutcomp13 rev", ctf(ff("GamutComp13Rev", GC13))),
    ("rec2100 surround fwd", ctf(ff("Rec2100SurroundFwd", (0.78,)))),
    ("surround (older name)", ctf(ff("Surround", (0.78,)))),
    ("rgb to hsv", ctf(ff("RGB_TO_HSV"))),
    ("hsv to rgb", ctf(ff("HSV_TO_RGB"))),
    ("xyz to xyy", ctf(ff("XYZ_TO_xyY"))),
    ("xyy to xyz", ctf(ff("xyY_TO_XYZ"))),
    ("xyz to uvy", ctf(ff("XYZ_TO_uvY"))),
    ("xyz to luv", ctf(ff("XYZ_TO_LUV"))),
    ("aces 2.0 output transform", ctf(ff("ACESOutputTransform20Fwd", ACES2), "2.1")),
    ("aces 2.0 tone scale compress",
     ctf(ff("ToneScaleCompress20Fwd", (100.0,)), "2.1")),
    ("aces 2.0 rgb to jmh", ctf(ff("RGB_TO_JMh_20", ACES2[1:]), "2.1")),
    ("after a matrix", ctf('<Matrix inBitDepth="32f" outBitDepth="32f">\n'
                          '<Array dim="3 4">1 0 0 0 0 1 0 0 0 0 1 0</Array>\n'
                          '</Matrix>\n' + ff("RedMod03Fwd"))),
]


def main():
    ocio.SetLoggingLevel(ocio.LOGGING_LEVEL_NONE)
    quote = lambda s: s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    out = ["/* Made by scripts/gen_clf_ff_golden.py with OpenColorIO 2.5.2; do not edit.",
           " * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors",
           " * SPDX-License-Identifier: BSD-3-Clause */",
           "/* The CLF \"FixedFunction\" node: each entry is CTF text OpenColorIO reads,",
           " * with what it makes of four pixels. */",
           "static const float CLF_FF_PIXEL[4][3] = {"]
    for p in PIXELS:
        out.append("    {%sf, %sf, %sf}," % p)
    out[-1] = out[-1][:-1] + "};"
    out.append('static const struct { const char *ctf; float rgb[4][3]; } CLF_FF_GOLDEN[] = {')
    tmp = tempfile.mkdtemp()
    for name, text in CASES:
        path = os.path.join(tmp, name.replace(" ", "_").replace("(", "").replace(")", "") + ".ctf")
        with open(path, "w") as f:
            f.write(text)
        try:
            p = ocio.Config.CreateRaw().getProcessor(ocio.FileTransform(src=path))
            cpu = p.getDefaultCPUProcessor()
            vals = [cpu.applyRGB(list(px)) for px in PIXELS]
            rows = ",\n     ".join("{%sf, %sf, %sf}" % tuple(float(x) for x in v) for v in vals)
            res = "{\n     %s}" % rows
        except ocio.Exception as e:
            print("skip %s: %s" % (name, e), file=sys.stderr)
            continue
        out.append('    /* %s */\n    {"%s",\n     %s},' % (name, quote(text), res))
    out.append("};")
    with open(sys.argv[1] if len(sys.argv) > 1 else OUT, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
