#!/usr/bin/env python3
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause
"""Generate tocio's CLF `Reference` golden fixtures with
OpenColorIO 2.5.2. Run with a Python that has PyOpenColorIO installed."""
import os
import tempfile
import PyOpenColorIO as ocio

PIXEL = [0.5, 0.4, 0.3, 1.0]
INNER = ('<?xml version="1.0" encoding="UTF-8"?>\n'
         '<ProcessList id="inner" name="inner" version="2.0">\n'
         '<Matrix inBitDepth="32f" outBitDepth="32f">\n'
         '<Array dim="3 3">1.2 0 0 0 0.8 0 0 0 1</Array>\n'
         '</Matrix>\n</ProcessList>\n')
NESTED = ('<?xml version="1.0" encoding="UTF-8"?>\n'
          '<ProcessList id="nest" name="nest" version="2.0">\n'
          '<Reference inBitDepth="32f" outBitDepth="32f" path="inner.ctf"/>\n'
          '</ProcessList>\n')

CASES = [
    ('<Reference inBitDepth="32f" outBitDepth="32f" path="inner.ctf"/>', 'inner.ctf'),
    ('<Reference inBitDepth="32f" outBitDepth="32f" path="nest.ctf"/>', 'nest.ctf'),
]

tmp = tempfile.mkdtemp(prefix="ocio_clf_ref_")
for name, text in [('inner.ctf', INNER), ('nest.ctf', NESTED)]:
    open(os.path.join(tmp, name), "w").write(text)
out = []
out.append("/* Made by scripts/gen_clf_ref_golden.py with OpenColorIO 2.5.2; do not edit.")
out.append(" * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors")
out.append(" * SPDX-License-Identifier: BSD-3-Clause */")
out.append("static const struct { const char *xml; float rgb[3]; } CLF_REF_GOLDEN[] = {")
for ci, (body, src) in enumerate(CASES):
    ctf = ('<?xml version="1.0" encoding="UTF-8"?>\n'
           '<ProcessList id="outer" name="outer" version="2.0">\n%s\n</ProcessList>\n') % body
    path = os.path.join(tmp, "outer_%d.ctf" % ci)
    open(path, "w").write(ctf)
    try:
        cfg = ocio.Config.CreateRaw()
        cfg.setSearchPath(tmp)
        p = cfg.getProcessor(ocio.FileTransform(src=os.path.basename(path)))
        px = p.getDefaultCPUProcessor().applyRGBA(PIXEL)
        vals = ", ".join("%.9gf" % v for v in px[:3])
        out.append('    {"%s", {%s}},' % (body.replace('"', '\\"'), vals))
    except Exception as e:
        print("skip case", ci, str(e).splitlines()[0][:120])
out.append("};")
open("sandbox/tocio/tests/golden/clf_ref_golden.h", "w").write("\n".join(out) + "\n")
print("wrote %d cases" % len(CASES))
