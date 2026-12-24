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
# J, M and hue for the ACES 2.0 stages that take them
JMH_PIXELS = [(60, 40, 30), (90, 5, 120), (20, 60, 260), (0, 0, 0), (100, 0, 0),
              (34, 20, 359.5), (50, 30, -40), (75, 80, 400), (5, 3, 200), (45, 45, 90)]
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


def grading_primary(style, everything):
    """Contrast and saturation only, or every control the style has."""
    t = ocio.GradingPrimaryTransform(style)
    v = ocio.GradingPrimary(style)
    v.contrast = ocio.GradingRGBM(1.2, 1.0, 0.9, 1.0)
    v.saturation = 0.9
    if everything:
        v.contrast = ocio.GradingRGBM(1.2, 1.0, 0.9, 1.1)
        v.brightness = ocio.GradingRGBM(10, -5, 3, 4)
        v.gamma = ocio.GradingRGBM(1.1, 0.9, 1.0, 1.2)
        v.offset = ocio.GradingRGBM(0.02, -0.01, 0.0, 0.03)
        v.exposure = ocio.GradingRGBM(0.3, -0.2, 0.0, 0.5)
        v.lift = ocio.GradingRGBM(0.05, 0.0, -0.02, 0.01)
        v.gain = ocio.GradingRGBM(1.1, 0.9, 1.0, 1.05)
        v.pivot = 0.3
        v.pivotBlack = 0.05
        v.pivotWhite = 0.9
        v.clampBlack = 0.02
        v.clampWhite = 1.1
    t.setValue(v)
    return t


def grading_tone(style, controls, contrast):
    """Every control moved one way or the other, or the contrast alone."""
    t = ocio.GradingToneTransform(style)
    v = ocio.GradingTone(style)
    v.scontrast = contrast
    for k, name in enumerate(("blacks", "shadows", "midtones", "highlights", "whites")):
        if controls:
            c = getattr(v, name)
            s = controls if k % 2 else -controls
            c.red, c.green, c.blue, c.master = 1 + 0.4 * s, 1 - 0.3 * s, 1.0, 1 + 0.25 * s
            setattr(v, name, c)
    t.setValue(v)
    return t


def spline(points, slopes=(), kind=None):
    c = ocio.GradingBSplineCurve(points) if kind is None else ocio.GradingBSplineCurve(points, kind)
    if slopes:
        c.setSlopes(slopes)
    return c


def grading_curve(style, everything, bypass=False):
    """One curve, or all four: given slopes, a stretch that needs its slopes lowered to
    keep rising, and only two points."""
    t = ocio.GradingRGBCurveTransform(style)
    v = ocio.GradingRGBCurve(style)
    v.red = spline([0.0, 0.1, 0.5, 0.45, 1.0, 1.1])
    if everything:
        v.green = spline([-6.0, -5.0, -1.0, -0.9, 0.3, 0.2, 0.7, 0.9, 5.0, 6.0])
        v.blue = spline([0.0, 0.0, 0.4, 0.5, 1.0, 0.9], [0.9, 1.2, 0.7])
        v.master = spline([-1.0, -0.9, 0.2, 0.15, 0.22, 0.4, 0.9, 0.95, 4.0, 4.2])
    t.setBypassLinToLog(bypass)
    t.setValue(v)
    return t


def grading_hue(style, everything, hsy=True):
    t = ocio.GradingHueCurveTransform(style)
    v = ocio.GradingHueCurve(style)
    v.hue_sat = spline([0.05, 1.2, 0.3, 0.8, 0.6, 1.1, 0.8, 1.0], (), ocio.HUE_SAT)
    if everything:
        v.hue_hue = spline([0.0, 0.05, 0.2, 0.22, 0.55, 0.5, 0.9, 0.93], (), ocio.HUE_HUE)
        v.hue_lum = spline([0.1, 1.1, 0.5, 0.85, 0.7, 1.05], [0.3, -0.2, 0.1], ocio.HUE_LUM)
        v.lum_sat = spline([-2.0, 0.9, 0.4, 1.2, 1.0, 1.05], (), ocio.LUM_SAT)
        v.sat_sat = spline([0.0, 0.05, 0.5, 0.6, 1.0, 1.1], (), ocio.SAT_SAT)
        v.lum_lum = spline([-3.0, -2.8, 0.2, 0.25, 0.9, 0.95], (), ocio.LUM_LUM)
        v.sat_lum = spline([0.0, 1.0, 0.6, 0.9, 1.2, 1.1], (), ocio.SAT_LUM)
        v.hue_fx = spline([0.1, 0.03, 0.4, -0.02, 0.8, 0.01], (), ocio.HUE_FX)
    t.setValue(v)
    if not hsy:
        t.setRGBToHSY(ocio.HSY_TRANSFORM_NONE)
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
        yield "ExposureContrast all " + name, (2, 5), ocio.ExposureContrastTransform(
            getattr(ocio, "EXPOSURE_CONTRAST_" + name), exposure=-0.7, contrast=0.8,
            gamma=1.4, pivot=0.3, logMidGray=0.4)
        yield "ExposureContrast exposure " + name, (2, 5), ocio.ExposureContrastTransform(
            getattr(ocio, "EXPOSURE_CONTRAST_" + name), exposure=1.0)
    # OpenColorIO's CPU inverse ignores logExposureStep: compared forward only.
    yield "ExposureContrast step (forward)", (2, 5), ocio.ExposureContrastTransform(
        ocio.EXPOSURE_CONTRAST_LOGARITHMIC, exposure=-0.7, contrast=0.8,
        logExposureStep=0.1)
    yield "Allocation uniform", (2, 5), ocio.AllocationTransform(
        ocio.ALLOCATION_UNIFORM, [-0.1, 1.2])
    yield "Allocation lg2", (2, 5), ocio.AllocationTransform(ocio.ALLOCATION_LG2, [-8.0, 5.0])
    yield "Allocation lg2 offset", (2, 5), ocio.AllocationTransform(
        ocio.ALLOCATION_LG2, [-8.0, 5.0, 0.2])
    for name in ("LOG", "LIN", "VIDEO"):
        style = getattr(ocio, "GRADING_" + name)
        yield "GradingPrimary " + name, (2, 5), grading_primary(style, False)
        yield "GradingPrimary all " + name, (2, 5), grading_primary(style, True)
        yield "GradingTone " + name, (2, 5), grading_tone(style, 0, 1.3)
        yield "GradingTone up " + name, (2, 5), grading_tone(style, 1, 1.6)
        yield "GradingTone down " + name, (2, 5), grading_tone(style, -1, 0.6)
        yield "GradingRGBCurve " + name, (2, 5), grading_curve(style, False)
        yield "GradingRGBCurve all " + name, (2, 5), grading_curve(style, True)
        yield "GradingHueCurve " + name, (2, 5), grading_hue(style, False)
        yield "GradingHueCurve all " + name, (2, 5), grading_hue(style, True)
    yield "GradingRGBCurve all LIN bypass", (2, 5), grading_curve(ocio.GRADING_LIN, True, True)
    yield "GradingHueCurve all LOG no HSY", (2, 5), grading_hue(ocio.GRADING_LOG, True, False)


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


def takes_jmh(name, direction):
    return name.endswith(("TONESCALE_COMPRESS_20", "GAMUT_COMPRESS_20")) or (
        name.endswith("RGB_TO_JMH_20") and direction == "inv")


def main():
    out = ["# OpenColorIO %s transforms; see scripts/gen_transform_golden.py"
           % ocio.__version__]
    for name, version, transform in transforms():
        for direction, d in (("fwd", ocio.TRANSFORM_DIR_FORWARD),
                             ("inv", ocio.TRANSFORM_DIR_INVERSE)):
            if direction == "inv" and name.endswith("(forward)"):
                continue
            transform.setDirection(d)
            config, text = config_text(version, transform)
            cpu = config.getProcessor("enc", "ref").getOptimizedCPUProcessor(
                ocio.OPTIMIZATION_NONE)
            row = [direction, name, "%d.%d" % version if version[1] else str(version[0]),
                   transform_yaml(text).replace("\n", "\\n")]
            for p in JMH_PIXELS if takes_jmh(name, direction) else PIXELS:
                if name.endswith("RGB_TO_JMH_20") and p[0] == p[1] == p[2] != 0:
                    continue  # the hue of a grey is rounding noise
                p = struct.unpack("3f", struct.pack("3f", *p))
                bits = struct.pack("6f", *p, *cpu.applyRGB(list(p)))
                row.append(" ".join("%08x" % u for u in struct.unpack("6I", bits)))
            out.append("\t".join(row))
    with open(sys.argv[1] if len(sys.argv) > 1 else OUT, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
