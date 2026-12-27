#!/usr/bin/env python3
"""Compare ACES RGB-to-JMh and tone-scale records from make tocio-clf-diff with PyOpenColorIO.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause
"""
import math
from pathlib import Path
import struct
import sys
import tempfile
import xml.etree.ElementTree as ET

import PyOpenColorIO as ocio


def floats(words):
    return [struct.unpack(">f", bytes.fromhex(word))[0] for word in words]


def f32(x):
    return struct.unpack(">f", struct.pack(">f", x))[0]


def check(vectors, tmp):
    rgb_count = tone_count = absolute_misses = scaled_misses = 0
    cap_count = bypass_count = 0
    primaries = set()
    tones = set()
    rgb_worst = tone_worst = 0.0
    for line_no, line in enumerate(vectors, 1):
        if not line.startswith("clf ok ops 1 aces2 "):
            continue
        header, output, _, source = line.split("|")
        node = ET.fromstring(bytes.fromhex(source))[0]
        style = node.get("style", "").lower()
        if style not in {"rgb_to_jmh_20", "tonescalecompress20fwd", "tonescalecompress20inv"}:
            continue
        # The differential uses a minimal ProcessList. OCIO requires a CTF
        # version and bit depths for this stage. Preserve the original params.
        is_rgb = style == "rgb_to_jmh_20"
        if is_rgb:
            primaries.add(node.attrib["params"])
        else:
            tones.add((style, int(node.attrib["params"])))
        node.tag = "FixedFunction"
        node.attrib.update(inBitDepth="32f", outBitDepth="32f")
        root = ET.Element("ProcessList", id="jmh", version="2.1")
        root.append(node)
        path = tmp / f"stage-{line_no}.ctf"
        ET.ElementTree(root).write(path, encoding="utf-8")
        transform = ocio.FileTransform(src=str(path))
        cpu = ocio.Config.CreateRaw().getProcessor(transform).getDefaultCPUProcessor()
        actual = floats(output.split())
        if not actual or len(actual) % 4:
            raise ValueError(f"line {line_no} has incomplete RGBA data")
        inputs = floats(header.split()[-len(actual):])
        for i in range(0, len(inputs), 4):
            pixel = inputs[i:i + 3]
            expected = cpu.applyRGB(pixel[:])
            got = actual[i:i + 3]
            special = False
            if not is_rgb:
                j, m, h = pixel
                if abs(h) >= 8e6:
                    # C resets extreme hues before both lookup and output.
                    if expected[2] != h % 360 or got[2] != 0:
                        raise ValueError(f"line {line_no} unexpected extreme hue result")
                    expected = cpu.applyRGB([j, m, 0.0])
                    cap_count += 1
                    special = True
                elif j <= 0 and m != 0:
                    # OCIO 2.5.2 returns NaN for M here. Check the tocio
                    # bypass explicitly and still compare lightness and hue.
                    bypass = m if style.endswith("fwd") else 0.0
                    if not math.isnan(expected[1]) or got[1] != bypass:
                        raise ValueError(f"line {line_no} unexpected chroma bypass")
                    expected[1] = bypass
                    bypass_count += 1
                    special = True
            if not all(map(math.isfinite, expected + got)):
                raise ValueError(f"line {line_no} pixel {i//4} nonfinite component")
            err = max(abs(x - y) for x, y in zip(got, expected))
            # Report both the CLF absolute check and the built-in suite's
            # peak-channel check. Require both except for the three recorded
            # tone-scale cases in VALIDATION.md, where one test is exceeded.
            scale = max(1e-3, *map(abs, expected))
            over_abs = err > 2e-3
            over_scaled = err > 2e-3 * scale
            if is_rgb:
                failed = over_abs
            elif special:
                failed = over_scaled
            else:
                peak = int(node.attrib["params"])
                low_j = (style.endswith("fwd") and peak in (100, 1000)
                         and j == 1 and h == 360 and m == f32(0.1))
                hdr = (style.endswith("inv") and peak == 100 and j == 95
                       and m == 60 and h == f32(359.9999))
                failed = ((over_scaled and not low_j) or (over_abs and not hdr)
                          or (low_j and err > 9e-5) or (hdr and err > 4e-3))
            if failed:
                raise ValueError(f"line {line_no} pixel {i//4} error {err} at scale {scale}")
            if is_rgb:
                rgb_worst = max(rgb_worst, err)
                rgb_count += 1
            elif not special:
                tone_worst = max(tone_worst, err)
                absolute_misses += over_abs
                scaled_misses += over_scaled
                tone_count += 1
    if len(primaries) < 2:
        raise ValueError("expected RGB_TO_JMh_20 samples for both Rec.709 and P3-D65")
    if not all((f"tonescalecompress20{d}", n) in tones
               for d in ("fwd", "inv") for n in (100, 1000)):
        raise ValueError("missing tone-scale directions or reference peaks")
    print(f"OpenColorIO {ocio.__version__} checked {rgb_count} RGB-to-JMh pixels, "
          f"max absolute error {rgb_worst:.6g}")
    print(f"Tone scale: {tone_count} compared, max absolute error {tone_worst:.6g}, "
          f"{absolute_misses} above 0.002 absolute, {scaled_misses} above scaled tolerance")
    print(f"Separate edge checks: {cap_count} hue resets, {bypass_count} chroma bypasses")


if __name__ == "__main__":
    path = Path(sys.argv[1] if len(sys.argv) > 1 else "build/lean-gen/clf_vectors.txt")
    with path.open() as vectors, tempfile.TemporaryDirectory() as tmp:
        check(vectors, Path(tmp))
