#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's `named_transforms` golden fixtures with OpenColorIO 2.5.2.
Run with a Python that has PyOpenColorIO installed."""
import PyOpenColorIO as ocio

TEMPLATE = """ocio_profile_version: 2.5
strictparsing: true
roles: {default: lin, scene_linear: lin}
displays:
  sRGB:
    - !<View> {name: nt_view, view_transform: nt1, display_colorspace: disp}
    - !<View> {name: nt_alias, view_transform: nt1_alias, display_colorspace: disp}
    - !<View> {name: nt_cs, colorspace: nt2}
    - !<View> {name: plain, colorspace: disp}
named_transforms:
  - !<NamedTransform>
    name: nt1
    aliases: [nt1_alias]
    transform: !<ExponentTransform> {value: [2, 1, 1, 1]}
  - !<NamedTransform>
    name: nt2
    transform: !<ExponentTransform> {value: [0.5, 1, 1, 1]}
colorspaces:
  - !<ColorSpace>
    name: lin
  - !<ColorSpace>
    name: disp
    from_scene_reference: !<ExponentTransform> {value: [0.5, 1, 1, 1]}
  - !<ColorSpace>
    name: cst_src
    to_scene_reference: !<ColorSpaceTransform> {src: %s, dst: %s}
"""

CASES = [
    ("nt_view", None, None),
    ("nt_alias", None, None),
    ("nt_cs", None, None),
    ("plain", None, None),
    ("cst_src", "nt1", "lin"),
    ("cst_src", "lin", "nt2"),
    ("cst_src", "nt1", "nt2"),
]

out = []
out.append("/* Made by scripts/gen_named_transform_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("static const struct { const char *view; const char *ntsrc; const char *ntdst; "
           "int ok; float rgb[3]; } NAMED_TRANSFORM_GOLDEN[] = {")
for view, s, d in CASES:
    cfg = TEMPLATE % (s or "lin", d or "lin")
    try:
        c = ocio.Config.CreateFromStream(cfg)
        if s is None:
            p = c.getProcessor("lin", "sRGB", view, ocio.TRANSFORM_DIR_FORWARD)
        else:
            p = c.getProcessor(view, "lin")
        px = p.getDefaultCPUProcessor().applyRGBA([0.5, 0.4, 0.3, 1.0])
        vals = ", ".join("%.9gf" % v for v in px[:3])
        out.append('    {"%s", %s, %s, 1, {%s}},' %
                   (view, '"%s"' % s if s else "NULL", '"%s"' % d if d else "NULL", vals))
    except Exception as e:
        out.append('    {"%s", %s, %s, 0, {0, 0, 0}}, /* %s */' %
                   (view, '"%s"' % s if s else "NULL", '"%s"' % d if d else "NULL",
                    str(e).splitlines()[0][:60].replace("*/", "")))
out.append("};")
open("sandbox/tocio/tests/golden/named_transform_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases" % len(CASES))
