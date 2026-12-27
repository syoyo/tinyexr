#!/usr/bin/env python3
"""
gen_clf_ec_golden.py - reference values for the CLF ExposureContrast node.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_clf_ec_golden.py [out.h]

Each fixture is CTF text with one ExposureContrast node and what OpenColorIO
2.5.2 makes of four pixels. The CLF loader in tocio reads the same text from a
buffer, so the header is the whole fixture. tests/toc_test.c reads it.
"""
import os
import sys
import tempfile

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "clf_ec_golden.h")

PIXELS = ((0.5, 0.4, 0.3), (0.2, 0.6, 0.9), (1.0, 0.5, 0.25),
          (0.05, 0.1, 0.15))


def ctf(body, version="2.0"):
    return ('<ProcessList id="gen" name="gen" version="%s">\n%s</ProcessList>\n'
            % (version, body))


def ec(style, exposure=None, contrast=None, gamma=None, pivot=None,
       step=None, gray=None):
    attrs = []
    for name, val in (("exposure", exposure), ("contrast", contrast),
                      ("gamma", gamma), ("pivot", pivot),
                      ("logExposureStep", step), ("logMidGray", gray)):
        if val is not None:
            attrs.append('%s="%.9g"' % (name, val))
    return ('<ExposureContrast inBitDepth="32f" outBitDepth="32f" style="%s">\n'
            '<ECParams %s/>\n</ExposureContrast>\n' % (style, " ".join(attrs)))


CASES = [
    ("linear exposure", ctf(ec("linear", exposure=1.5, contrast=1.0, pivot=0.18))),
    ("linear contrast", ctf(ec("linear", exposure=0.0, contrast=1.2, pivot=0.18))),
    ("linear both", ctf(ec("linear", exposure=-1.5, contrast=0.8, gamma=1.1,
                           pivot=0.18))),
    ("linearRev", ctf(ec("linearRev", exposure=-1.5, contrast=0.8, gamma=1.1,
                         pivot=0.18))),
    ("linear other pivot", ctf(ec("linear", exposure=0.5, contrast=1.6, pivot=0.4))),
    ("video", ctf(ec("video", exposure=1.0, contrast=1.2, pivot=0.18), "1.6")),
    ("videoRev", ctf(ec("videoRev", exposure=1.0, contrast=1.2, pivot=0.18), "1.6")),
    ("log", ctf(ec("log", exposure=0.5, contrast=1.3, pivot=0.18,
                   step=0.088, gray=0.435), "1.6")),
    ("logRev", ctf(ec("logRev", exposure=0.5, contrast=1.3, pivot=0.18,
                      step=0.088, gray=0.435), "1.6")),
    ("after a matrix", ctf('<Matrix inBitDepth="32f" outBitDepth="32f">\n'
                           '<Array dim="3 4">1 0 0 0 0 1 0 0 0 0 1 0</Array>\n'
                           '</Matrix>\n'
                           + ec("linear", exposure=1.0, contrast=1.4, pivot=0.18))),
]


def main():
    ocio.SetLoggingLevel(ocio.LOGGING_LEVEL_NONE)
    quote = lambda s: s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    out = ["/* Made by scripts/gen_clf_ec_golden.py with OpenColorIO 2.5.2; do not edit.",
           " * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors",
           " * SPDX-License-Identifier: BSD-3-Clause */",
           "/* The CLF \"ExposureContrast\" node: each entry is CTF text OpenColorIO",
           " * reads, with what it makes of four pixels. */",
           "static const float CLF_EC_PIXEL[4][3] = {"]
    for p in PIXELS:
        out.append("    {%sf, %sf, %sf}," % p)
    out[-1] = out[-1][:-1] + "};"
    out.append('static const struct { const char *ctf; float rgb[4][3]; } CLF_EC_GOLDEN[] = {')
    tmp = tempfile.mkdtemp()
    for name, text in CASES:
        path = os.path.join(tmp, name.replace(" ", "_") + ".ctf")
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
