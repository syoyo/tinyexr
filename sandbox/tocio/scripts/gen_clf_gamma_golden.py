#!/usr/bin/env python3
"""
gen_clf_gamma_golden.py - reference values for the CLF `Gamma` node.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_clf_gamma_golden.py [out.h]

Each fixture is CLF text with one `Gamma` node and what OpenColorIO 2.5.2 makes
of four pixels. The CLF loader in tocio reads the same text from a buffer, so
the header is the whole fixture. tests/toc_test.c reads it.
"""
import os
import sys
import tempfile

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "clf_gamma_golden.h")

PIXELS = ((0.5, 0.4, 0.3), (0.2, 0.6, 0.9), (1.0, 0.5, 0.25),
          (-0.25, 0.05, 1.5))


def clf(body):
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<ProcessList compCLFversion="3.0" id="gen" name="gen">\n'
            '%s</ProcessList>\n' % body)


def gamma(style, params=""):
    return ('<Gamma inBitDepth="32f" outBitDepth="32f" style="%s">\n%s</Gamma>\n'
            % (style, params))


BASIC = '<GammaParams gamma="2.2"/>\n'
MON = '<GammaParams gamma="2.4" offset="0.055"/>\n'

CASES = [
    ("basicFwd", clf(gamma("basicFwd", BASIC))),
    ("basicRev", clf(gamma("basicRev", BASIC))),
    ("monCurveFwd", clf(gamma("monCurveFwd", MON))),
    ("monCurveRev", clf(gamma("monCurveRev", MON))),
    ("basicMirrorFwd", clf(gamma("basicMirrorFwd", BASIC))),
    ("basicPassThruFwd", clf(gamma("basicPassThruFwd", BASIC))),
    ("monCurveMirrorFwd", clf(gamma("monCurveMirrorFwd", MON))),
    ("per channel", clf(gamma(
        "basicFwd",
        '<GammaParams gamma="2.2" channel="R"/>\n'
        '<GammaParams gamma="1.8" channel="G"/>\n'))),
    ("exponent attribute", clf(gamma("basicFwd", '<GammaParams exponent="2.2"/>\n'))),
    ("no params element", clf(gamma("basicFwd"))),
    ("self closing", clf('<Gamma inBitDepth="32f" outBitDepth="32f" style="monCurveFwd"/>\n')),
    ("after a matrix", clf(
        '<Matrix inBitDepth="32f" outBitDepth="32f">\n'
        '<Array dim="3 4">1.5 0 0 0 0 0.5 0 0 0 0 2 0</Array>\n</Matrix>\n'
        + gamma("basicFwd", BASIC))),
]


def main():
    ocio.SetLoggingLevel(ocio.LOGGING_LEVEL_NONE)
    quote = lambda s: s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    out = ["/* Made by scripts/gen_clf_gamma_golden.py with OpenColorIO 2.5.2; do not edit.",
           " * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors",
           " * SPDX-License-Identifier: BSD-3-Clause */",
           "/* The CLF \"Gamma\" node: each entry is CLF text OpenColorIO reads,",
           " * with what it makes of four pixels. */",
           "static const float CLF_GAMMA_PIXEL[4][3] = {"]
    for p in PIXELS:
        out.append("    {%sf, %sf, %sf}," % p)
    out[-1] = out[-1][:-1] + "};"
    out.append('static const struct { const char *clf; float rgb[4][3]; } CLF_GAMMA_GOLDEN[] = {')
    tmp = tempfile.mkdtemp()
    for name, text in CASES:
        path = os.path.join(tmp, name.replace(" ", "_") + ".clf")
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
