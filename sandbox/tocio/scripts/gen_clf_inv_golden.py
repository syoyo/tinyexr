#!/usr/bin/env python3
"""
gen_clf_inv_golden.py - reference values for the InverseLUT1D / InverseLUT3D nodes.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_clf_inv_golden.py [out.h]

OpenColorIO cannot write an inverse LUT back out (CTFTransform.cpp refuses to
write InverseLUT1D / InverseLUT3D), so every fixture here is built by hand as
CTF text, read back through ocio.FileTransform and evaluated on four pixels.
The CLF/CTF loader in tocio reads the same text from a buffer, so the header is
the whole fixture. tests/toc_test.c reads it.
"""
import os
import sys
import tempfile

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "clf_inv_golden.h")

PIXELS = ((0.125, 0.25, 0.5), (0.5, 0.5, 0.5), (0.875, 0.75, 0.625),
          (0.375, 0.8, 0.0625))


def ctf(body, version="2.0"):
    return ('<ProcessList id="gen" name="gen" version="%s">\n%s</ProcessList>\n'
            % (version, body))


def arr(vals):
    return "<Array dim=\"%d %d\">%s</Array>\n" % (
        len(vals), len(vals[0]), " ".join("%.9g" % v for row in vals for v in row))


# --- 1D fixtures -----------------------------------------------------------
def ramp(n, gamma, ch=3):
    rows = []
    for i in range(n):
        x = i / (n - 1.0)
        rows.append([x ** gamma for _ in range(ch)])
    return rows


def dmax(bd):
    return {"8i": 255.0, "10i": 1023.0, "12i": 4095.0, "16i": 65535.0}.get(bd, 1.0)


def l1(vals, inverse=False, in_bd="32f", out_bd="32f", extra="", dim=None):
    tag = "InverseLUT1D" if inverse else "LUT1D"
    if dim is None:
        dim = (len(vals), len(vals[0]))
    k = dmax(in_bd) if inverse else dmax(out_bd)
    flat = [v * k for row in vals for v in row]
    body = "<%s inBitDepth=\"%s\" outBitDepth=\"%s\"%s>\n<Array dim=\"%d %d\">%s</Array>\n</%s>\n" % (
        tag, in_bd, out_bd, extra, dim[0], dim[1],
        " ".join("%.9g" % v for v in flat), tag)
    return body


def l3(size, f, inverse=False, in_bd="32f", out_bd="32f", extra=""):
    tag = "InverseLUT3D" if inverse else "LUT3D"
    k = dmax(in_bd) if inverse else dmax(out_bd)
    vals = []
    for b in range(size):
        for g in range(size):
            for r in range(size):
                vals.extend(v * k for v in f(r / (size - 1.0), g / (size - 1.0),
                                             b / (size - 1.0)))
    body = "<%s inBitDepth=\"%s\" outBitDepth=\"%s\"%s>\n<Array dim=\"%d %d %d 3\">%s</Array>\n</%s>\n" % (
        tag, in_bd, out_bd, extra, size, size, size,
        " ".join("%.9g" % v for v in vals), tag)
    return body


def lin(r, g, b):
    return (0.9 * r + 0.05 * g, 0.9 * g + 0.05 * b, 0.9 * b + 0.05 * r)


def curved(r, g, b):
    return (0.85 * r + 0.1 * r * r + 0.05 * g,
            0.85 * g + 0.1 * g * g + 0.05 * b,
            0.85 * b + 0.1 * b * b + 0.05 * r)


def dec_ramp(n, ch=3):
    return [[1.0 - (i / (n - 1.0)) ** 1.8 for _ in range(ch)] for i in range(n)]


def flat_start(n, ch=3):
    rows = ramp(n, 1.6, ch)
    rows[0] = [0.0] * ch
    rows[1] = [0.0] * ch
    rows[2] = [0.0] * ch
    return rows


CASES = [
    ("lut1d forward", ctf(l1(ramp(9, 1.6), out_bd="10i"))),
    ("lut3d forward", ctf(l3(4, lin, out_bd="12i"))),
    ("inverseLUT1D rgb", ctf(l1(ramp(9, 2.4), inverse=True))),
    ("inverseLUT1D 8i/16i", ctf(l1(ramp(5, 1.8), inverse=True, in_bd="8i", out_bd="16i"))),
    ("inverseLUT1D 12i array", ctf(l1(ramp(9, 1.4), inverse=True, in_bd="12i"))),
    ("inverseLUT1D decreasing", ctf(l1(dec_ramp(9), inverse=True))),
    ("inverseLUT1D single component",
     ctf(l1([[ (i / 6.0) ** 2 for i in range(7)]], inverse=True, dim=(7, 1)))),
    ("inverseLUT1D flat start", ctf(l1(flat_start(9), inverse=True))),
    ("inverseLUT1D 1024", ctf(l1(ramp(1024, 2.2), inverse=True))),
    ("inverseLUT3D linear", ctf(l3(4, lin, inverse=True), "1.6")),
    ("inverseLUT3D linear tetrahedral",
     ctf(l3(4, lin, inverse=True, extra=" interpolation=\"tetrahedral\""), "1.6")),
    ("inverseLUT3D curved tetrahedral",
     ctf(l3(9, curved, inverse=True, extra=" interpolation=\"tetrahedral\""), "1.6")),
]


def main():
    ocio.SetLoggingLevel(ocio.LOGGING_LEVEL_NONE)
    quote = lambda s: s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    out = ["/* Made by scripts/gen_clf_inv_golden.py with OpenColorIO 2.5.2; do not edit.",
           " * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors",
           " * SPDX-License-Identifier: BSD-3-Clause */",
           "/* The " "InverseLUT1D" " / " "InverseLUT3D" " nodes cannot be written by OpenColorIO,",
           " * so each entry is a CTF text it reads back, with what it makes of four pixels. */",
           "static const float CLF_INV_PIXEL[4][3] = {"]
    for p in PIXELS:
        out.append("    {%sf, %sf, %sf}," % p)
    out[-1] = out[-1][:-1] + "};"
    out.append('static const struct { const char *ctf; int ok; float rgb[4][3]; } CLF_INV_GOLDEN[] = {')
    tmp = tempfile.mkdtemp()
    for name, text in CASES:
        path = os.path.join(tmp, name.replace(" ", "_").replace("/", "_") + ".ctf")
        with open(path, "w") as f:
            f.write(text)
        try:
            p = ocio.Config.CreateRaw().getProcessor(ocio.FileTransform(src=path))
            cpu = p.getDefaultCPUProcessor()
            vals = [cpu.applyRGB(list(px)) for px in PIXELS]
            rows = ",\n     ".join("{%sf, %sf, %sf}" % tuple(float(x) for x in v) for v in vals)
            res = "1, {\n     %s}" % rows
        except ocio.Exception as e:
            print("skip %s: %s" % (name, e), file=sys.stderr)
            res = "0, {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}}"
        out.append('    /* %s */\n    {"%s",\n     %s},' % (name, quote(text), res))
    out.append("};")
    with open(sys.argv[1] if len(sys.argv) > 1 else OUT, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
