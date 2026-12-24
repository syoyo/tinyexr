#!/usr/bin/env python3
"""
gen_look_golden.py - reference values for transforms that name parts of a config.

Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
SPDX-License-Identifier: BSD-3-Clause

Needs PyOpenColorIO (the committed file came from 2.5.2):

    python3 gen_look_golden.py [out.h]

Writes a C header with one config, cut where the tested transform goes, and each
ColorSpace, Look and DisplayView transform, forward and inverse, with what OpenColorIO
makes of one pixel, or that it refuses. Every number is exact in binary.
tests/toc_test.c and test/v3/processor_vectors.c read it.
"""
import os
import sys

import PyOpenColorIO as ocio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "golden", "look_golden.h")
CFG = '''ocio_profile_version: 2.3
roles: {default: ref, look_role: b}
displays:
  D:
    - !<View> {name: simple, colorspace: d}
    - !<View> {name: scene, colorspace: a}
    - !<View> {name: vt, view_transform: V, display_colorspace: d}
    - !<View> {name: vtlook, view_transform: V, display_colorspace: d, looks: "l1, -l2"}
    - !<View> {name: vd, view_transform: W, display_colorspace: d}
    - !<View> {name: vdlook, view_transform: W, display_colorspace: d, looks: l3}
    - !<View> {name: simplelook, colorspace: a, looks: "+l2, l1"}
    - !<View> {name: vto, view_transform: X, display_colorspace: d}
    - !<View> {name: raw, colorspace: data}
default_view_transform: V
view_transforms:
  - !<ViewTransform>
    name: V
    from_scene_reference: !<MatrixTransform> {offset: [0.125, 0, 0, 0]}
    to_scene_reference: !<MatrixTransform> {offset: [-0.25, 0, 0, 0]}
  - !<ViewTransform>
    name: W
    from_display_reference: !<MatrixTransform> {offset: [0, 0.5, 0, 0]}
  - !<ViewTransform>
    name: X
    to_scene_reference: !<MatrixTransform> {offset: [0, 0, 3, 0]}
looks:
  - !<Look>
    name: l1
    process_space: a
    transform: !<MatrixTransform> {offset: [0, 0, 0.0625, 0]}
  - !<Look>
    name: l2
    process_space: b
    transform: !<MatrixTransform> {offset: [1, 0, 0, 0]}
    inverse_transform: !<MatrixTransform> {offset: [0, 7, 0, 0]}
  - !<Look>
    name: l3
    process_space: look_role
    inverse_transform: !<MatrixTransform> {offset: [0, 0, 5, 0]}
  - !<Look>
    name: l4
    process_space: d
    transform: !<MatrixTransform> {offset: [0, 0, 9, 0]}
display_colorspaces:
  - !<ColorSpace>
    name: d
    from_display_reference: !<MatrixTransform> {matrix: [4, 0, 0, 0, 0, 4, 0, 0, 0, 0, 4, 0, 0, 0, 0, 1]}
  - !<ColorSpace>
    name: dref
colorspaces:
  - !<ColorSpace>
    name: ref
  - !<ColorSpace>
    name: data
    isdata: true
  - !<ColorSpace>
    name: a
    to_scene_reference: !<MatrixTransform> {matrix: [2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1]}
  - !<ColorSpace>
    name: b
    from_scene_reference: !<MatrixTransform> {offset: [0.5, 0.25, 0.125, 0]}
  - !<ColorSpace>
    name: enc
    to_scene_reference: !<%s}
'''
T = []
for s,d in (("a","b"),("a","d"),("d","a"),("d","dref"),("a","data"),("a","a"),("nope","a")):
    T.append("ColorSpaceTransform> {src: %s, dst: %s"%(s,d))
T.append("ColorSpaceTransform> {src: a, dst: data, data_bypass: false")
for v in ("simple","scene","vt","vtlook","vd","vdlook","simplelook","vto","raw","nope"):
    for s in ("a","d"): T.append("DisplayViewTransform> {src: %s, display: D, view: %s"%(s,v))
T += [
    'DisplayViewTransform> {src: a, display: D, view: vtlook, looks_bypass: true',
    'DisplayViewTransform> {src: data, display: D, view: vtlook',
    'DisplayViewTransform> {src: data, display: D, view: vtlook, data_bypass: false',
    'DisplayViewTransform> {display: D, view: vt',
    'DisplayViewTransform> {src: a, display: D, view: vtlook, looks_bypass: maybe',
    'DisplayViewTransform> {src: a, display: E, view: vt',
]
for l in ("l1", "-l1", "+l2", "-l2", "l3", "-l3", "l4", "l1, l2", "l1:l2", " l1 , -l2 , ",
          "--l1", "- l1", "", "nope", "l1 | l2", "nope | l1", "l1,,l2", "l2, l2"):
    T.append('LookTransform> {src: a, dst: b, looks: "%s"'%l)
T += [
    'LookTransform> {src: a, dst: a, looks: l1',
    'LookTransform> {src: b, dst: d, looks: l1',
    'LookTransform> {src: a, dst: data, looks: l1',
    'LookTransform> {src: data, dst: a, looks: l1',
    'LookTransform> {src: a, dst: b',
    'LookTransform> {src: a, looks: l1',
    'LookTransform> {dst: a, looks: l1',
]
T = [t + x for t in T for x in ("",", direction: inverse")]
PX = (0.5,0.25,0.75)


def main():
    ocio.SetLoggingLevel(ocio.LOGGING_LEVEL_NONE)
    head, tail = CFG.split("%s")
    quote = lambda s: s.replace("\\", "\\\\").replace('"', '\\"')
    lines = lambda s: "\n".join('    "%s\\n"' % quote(l) for l in s.split("\n")[:-1])
    out = ["/* Made by scripts/gen_look_golden.py with OpenColorIO 2.5.2; do not edit.",
           " * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors",
           " * SPDX-License-Identifier: BSD-3-Clause */",
           "/* The transform goes between the two parts, without its `!<`. */",
           "#define LOOK_CONFIG_HEAD \\",
           (lines(head + "\n")[:-3] + '"').replace("\n", " \\\n"), "#define LOOK_CONFIG_TAIL \"%s\"" % quote(tail).replace("\n", "\\n"),
           "static const float LOOK_PIXEL[3] = {%s};" % ", ".join("%sf" % v for v in PX),
           "static const struct { const char *xf; int ok; float rgb[3]; } LOOK_GOLDEN[] = {"]
    for t in T:
        try:
            p = ocio.Config.CreateFromStream(CFG % t).getProcessor("enc", "ref")
            v = p.getDefaultCPUProcessor().applyRGB(list(PX))
            r = "1, {%s}" % ", ".join("%rf" % float(x) for x in v)
        except ocio.Exception:
            r = "0, {0, 0, 0}"
        out.append('    {"%s",\n     %s},' % (quote(t), r))
    out.append("};")
    with open(sys.argv[1] if len(sys.argv) > 1 else OUT, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
