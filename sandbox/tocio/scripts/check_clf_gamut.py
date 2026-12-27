#!/usr/bin/env python3
"""Compare gamut and output CLF pixels against PyOpenColorIO.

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


def read_floats(words):
    return [struct.unpack('>f', bytes.fromhex(word))[0] for word in words]


def check(vectors, directory):
    counts = {}
    edge_count = 0
    worst = 0.0
    for number, line in enumerate(vectors, 1):
        if not line.startswith('clf ok ops 1 aces2 '):
            continue
        head, output, _, source = line.split('|')
        node = ET.fromstring(bytes.fromhex(source))[0]
        style = node.get('style', '').lower()
        if not (style.startswith('acesoutputtransform20') or
                style.startswith('gamutcompress20')):
            continue
        node.tag = 'FixedFunction'
        node.attrib.update(inBitDepth='32f', outBitDepth='32f')
        root = ET.Element('ProcessList', id='gamut', version='2.1')
        root.append(node)
        path = directory / f'{number}.ctf'
        ET.ElementTree(root).write(path, encoding='utf-8')
        cpu = ocio.Config.CreateRaw().getProcessor(
            ocio.FileTransform(src=str(path))).getDefaultCPUProcessor()
        actual = read_floats(output.split())
        if not actual or len(actual) % 4:
            raise ValueError(f'line {number} has incomplete output')
        inputs = read_floats(head.split()[-len(actual):])
        for i in range(0, len(inputs), 4):
            pixel = inputs[i:i + 3]
            expected = cpu.applyRGB(pixel[:])
            got = actual[i:i + 3]
            if style.startswith('gamutcompress') and abs(pixel[2]) >= 8e6:
                if expected[2] != pixel[2] % 360 or got[2] != 0:
                    raise ValueError(f'line {number} unexpected extreme hue')
                expected = cpu.applyRGB([pixel[0], pixel[1], 0.0])
                edge_count += 1
            if not all(map(math.isfinite, got + expected)):
                raise ValueError(f'line {number} pixel {i//4} is nonfinite')
            error = max(abs(a - b) for a, b in zip(got, expected))
            scale = max(1e-3, *map(abs, expected))
            if error > 2e-3 * scale:
                raise ValueError(f'line {number} pixel {i//4} error {error}, scale {scale}')
            worst = max(worst, error / scale)
            counts[style] = counts.get(style, 0) + 1
    required = {'acesoutputtransform20fwd': 8, 'acesoutputtransform20inv': 8,
                'gamutcompress20fwd': 738, 'gamutcompress20inv': 738}
    if counts != required or edge_count != 4:
        raise ValueError(f'unexpected coverage {counts}, extreme hues {edge_count}')
    print(f'OpenColorIO {ocio.__version__}: {sum(counts.values())} pixels, '
          f'{edge_count} separately checked hue resets, max scaled error {worst:.6g}')


if __name__ == '__main__':
    path = Path(sys.argv[1] if len(sys.argv) > 1 else 'build/lean-gen/clf_vectors.txt')
    with path.open() as vectors, tempfile.TemporaryDirectory() as tmp:
        check(vectors, Path(tmp))
