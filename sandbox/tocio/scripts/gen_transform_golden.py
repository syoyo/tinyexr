#!/usr/bin/env python3
"""
gen_transform_golden.py - reference values for OpenColorIO's other transforms.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_transform_golden.py [out.tsv]

Every transform that stands on its own (no file, look or display), forward and
inverse, as OpenColorIO itself writes it in a config. Each line holds `fwd|inv`, a
name, the config version, the YAML with newlines as `\\n`, then pixels of six
float bit patterns (RGB in, RGB out), tab separated. The optimizer is off.

tests/toc_builtin_check.c and lean/BuiltinCheck.lean read the result. The ones tocio
cannot do yet are named in tests/golden/transform_unsupported.txt.
"""
import os
import struct
import sys

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "transform_golden.tsv")
PIXELS = [(0.4, 0.3, 0.2), (1.5, 0.05, 0.6), (-0.1, 0.18, 0.9), (0.0, 0.0, 0.0),
          (1.0, 1.0, 1.0), (0.18, 0.18, 0.18), (0.02, 0.6, 0.3), (0.9, 0.85, 0.1),
          (0.05, -0.02, 0.03), (0.7, 0.71, 0.72)]
REC709 = [0.64, 0.33, 0.3, 0.6, 0.15, 0.06, 0.3127, 0.329]
FIXED_PARAMS = {
    "REC2100_SURROUND": [0.78],
    "ACES_GAMUT_COMP_13": [1.147, 1.264, 1.312, 0.815, 0.803, 0.88, 1.2],
    "ACES_OUTPUT_TRANSFORM_20": [1000.0] + REC709,
    "ACES_RGB_TO_JMH_20": REC709,
    "ACES_TONESCALE_COMPRESS_20": [1000.0],
    "ACES_GAMUT_COMPRESS_20": [1000.0] + REC709,
    "LIN_TO_GAMMA_LOG": [0, 0.25, 0.5, 1, 0, 2.718281828, 0.17883277, 0.80782559, 1,
                         -0.07116723],
    "LIN_TO_DOUBLE_LOG": [10, 0.1, 0.5, -1, -1, 1, 0.2, 1, 1, 1, 0, 1, 0],
}


def cdl(style=None, sat=0.8):
    t = ocio.CDLTransform()
    t.setSlope([1.2, 0.9, 1.0])
    t.setOffset([0.05, -0.1, 0.0])
    t.setPower([1.1, 1.0, 0.9])
    t.setSat(sat)
    if style is not None:
        t.setStyle(style)
    return t


def value_range(style, lo=True, hi=True):
    t = ocio.RangeTransform()
    if lo:
        t.setMinInValue(0.1)
        t.setMinOutValue(0.0 if hi else 0.1)  # one-sided: must be equal
    if hi:
        t.setMaxInValue(0.8)
        t.setMaxOutValue(1.0 if lo else 0.8)
    t.setStyle(style)
    return t


def grading_primary(style):
    t = ocio.GradingPrimaryTransform(style)
    v = ocio.GradingPrimary(style)
    v.contrast = ocio.GradingRGBM(1.2, 1.0, 0.9, 1.0)
    v.saturation = 0.9
    t.setValue(v)
    return t


def grading_tone(style):
    t = ocio.GradingToneTransform(style)
    v = ocio.GradingTone(style)
    v.scontrast = 1.3
    t.setValue(v)
    return t


def grading_curve(style):
    t = ocio.GradingRGBCurveTransform(style)
    v = ocio.GradingRGBCurve(style)
    v.red = ocio.GradingBSplineCurve([0.0, 0.1, 0.5, 0.45, 1.0, 1.1])
    t.setValue(v)
    return t


def transforms():
    """(name, config version, transform)"""
    for key in sorted(k for k in dir(ocio) if k.startswith("FIXED_FUNCTION_")):
        name = key[len("FIXED_FUNCTION_"):]
        if name.startswith("ACES_GAMUTMAP_"):
            continue  # OpenColorIO has the names only
        style = getattr(ocio, key)
        params = FIXED_PARAMS.get(name)
        yield ("FixedFunction " + name, (2, 5),
               ocio.FixedFunctionTransform(style, params) if params
               else ocio.FixedFunctionTransform(style))
    yield "CDL default style", (2, 5), cdl()
    yield "CDL noClamp", (2, 5), cdl(ocio.CDL_NO_CLAMP)
    yield "CDL asc", (2, 5), cdl(ocio.CDL_ASC)
    yield "CDL asc saturation 1.4", (2, 5), cdl(ocio.CDL_ASC, 1.4)
    yield "CDL version 1", (1, 0), cdl()
    yield "Range clamp", (2, 5), value_range(ocio.RANGE_CLAMP)
    yield "Range noClamp", (2, 5), value_range(ocio.RANGE_NO_CLAMP)
    yield "Range low only", (2, 5), value_range(ocio.RANGE_CLAMP, hi=False)
    yield "Range high only", (2, 5), value_range(ocio.RANGE_CLAMP, lo=False)
    yield "Log", (2, 5), ocio.LogTransform(base=10.0)
    yield "LogAffine", (2, 5), ocio.LogAffineTransform(
        [0.2] * 3, [0.5] * 3, [1.1] * 3, [0.01] * 3)
    yield "LogCamera", (2, 5), ocio.LogCameraTransform(
        [0.01] * 3, base=10.0, logSideSlope=[0.25] * 3, logSideOffset=[0.38] * 3,
        linSideSlope=[5.5] * 3, linSideOffset=[0.05] * 3)
    yield "Matrix", (2, 5), ocio.MatrixTransform(
        [1, .1, 0, 0, 0, .9, 0, 0, 0, .2, 1, 0, 0, 0, 0, 1], [0.1, 0.2, 0.3, 0])
    for name in ("CLAMP", "MIRROR", "PASS_THRU"):
        yield "Exponent " + name, (2, 5), ocio.ExponentTransform(
            [2.2, 2.4, 2.6, 1], getattr(ocio, "NEGATIVE_" + name))
    for name in ("LINEAR", "MIRROR"):
        yield "ExponentWithLinear " + name, (2, 5), ocio.ExponentWithLinearTransform(
            [2.4, 2.4, 2.4, 1], [.055, .055, .055, 0], getattr(ocio, "NEGATIVE_" + name))
    yield "Group", (2, 5), ocio.GroupTransform(
        [ocio.LogTransform(base=2.0), cdl(ocio.CDL_ASC)])
    for name in ("LINEAR", "VIDEO", "LOGARITHMIC"):
        yield "ExposureContrast " + name, (2, 5), ocio.ExposureContrastTransform(
            getattr(ocio, "EXPOSURE_CONTRAST_" + name), exposure=0.5, contrast=1.2)
    yield "Allocation uniform", (2, 5), ocio.AllocationTransform(
        ocio.ALLOCATION_UNIFORM, [-0.1, 1.2])
    yield "Allocation lg2", (2, 5), ocio.AllocationTransform(ocio.ALLOCATION_LG2, [-8.0, 5.0])
    for name in ("LOG", "LIN", "VIDEO"):
        style = getattr(ocio, "GRADING_" + name)
        yield "GradingPrimary " + name, (2, 5), grading_primary(style)
        yield "GradingTone " + name, (2, 5), grading_tone(style)
        yield "GradingRGBCurve " + name, (2, 5), grading_curve(style)
        yield "GradingHueCurve " + name, (2, 5), ocio.GradingHueCurveTransform(style)


def config_text(version, transform):
    c = ocio.Config()
    c.setVersion(*version)
    c.addColorSpace(ocio.ColorSpace(name="ref"))
    c.setRole("default", "ref")
    c.addColorSpace(ocio.ColorSpace(name="enc", toReference=transform))
    return c, c.serialize()


def transform_yaml(text):
    """The value of `to_reference` / `to_scene_reference`, one level less deep."""
    lines = text.split("\n")
    for i, line in enumerate(lines):
        key, sep, value = line.partition(": ")
        if sep and key in ("    to_reference", "    to_scene_reference"):
            rest = []
            for more in lines[i + 1:]:
                if not more.startswith("     "):
                    break
                rest.append(more.rstrip())
            return "\n".join([value.rstrip()] + rest)
    raise ValueError("no transform in " + text)


def main():
    out = ["# OpenColorIO %s transforms; see scripts/gen_transform_golden.py"
           % ocio.__version__]
    for name, version, transform in transforms():
        for direction, d in (("fwd", ocio.TRANSFORM_DIR_FORWARD),
                             ("inv", ocio.TRANSFORM_DIR_INVERSE)):
            transform.setDirection(d)
            config, text = config_text(version, transform)
            cpu = config.getProcessor("enc", "ref").getOptimizedCPUProcessor(
                ocio.OPTIMIZATION_NONE)
            row = [direction, name, "%d.%d" % version if version[1] else str(version[0]),
                   transform_yaml(text).replace("\n", "\\n")]
            for p in PIXELS:
                p = struct.unpack("3f", struct.pack("3f", *p))
                bits = struct.pack("6f", *p, *cpu.applyRGB(list(p)))
                row.append(" ".join("%08x" % u for u in struct.unpack("6I", bits)))
            out.append("\t".join(row))
    with open(sys.argv[1] if len(sys.argv) > 1 else OUT, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
