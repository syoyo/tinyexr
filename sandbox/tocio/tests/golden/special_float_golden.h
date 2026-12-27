/* Made by scripts/gen_special_float_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
#define SPECIAL_FLOAT_CFG_HEAD \
    "ocio_profile_version: 2.5\n" \
    "strictparsing: true\n" \
    "roles: {default: Linear, scene_linear: Ref}\n" \
    "displays: {sRGB: [{name: Raw, colorspace: Linear}]}\n" \
    "colorspaces:\n" \
    "  - !<ColorSpace>\n" \
    "    name: Linear\n" \
    "    to_reference: "
#define SPECIAL_FLOAT_CFG_TAIL \
    "\n" \
    "  - !<ColorSpace>\n" \
    "    name: Ref\n"
static const struct { const char *transform; int ok; uint32_t rgb[3]; } SPECIAL_FLOAT_GOLDEN[] = {
    {"!<ExponentTransform> { value: [.nan, 1, 1, 1] }", 1, {0x7fc00000u, 0x3ecccca8u, 0x3e9999feu}},
    {"!<ExponentTransform> { value: [.NaN, 1, 1, 1] }", 1, {0x7fc00000u, 0x3ecccca8u, 0x3e9999feu}},
    {"!<ExponentTransform> { value: [.NAN, 1, 1, 1] }", 1, {0x7fc00000u, 0x3ecccca8u, 0x3e9999feu}},
    {"!<ExponentTransform> { value: [.inf, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [+.inf, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [-.inf, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [.INF, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [-.INF, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [+.INF, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [-.nan, 1, 1, 1] }", 0, {0, 0, 0}},
    {"!<MatrixTransform> { matrix: [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1], offset: [.inf, 0, 0, 0] }", 1, {0x7f800000u, 0x3ecccccdu, 0x3e99999au}},
    {"!<MatrixTransform> { matrix: [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1], offset: [-.inf, 0, 0, 0] }", 1, {0xff800000u, 0x3ecccccdu, 0x3e99999au}},
    {"!<MatrixTransform> { matrix: [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1], offset: [.nan, 0, 0, 0] }", 1, {0x7fc00000u, 0x3ecccccdu, 0x3e99999au}},
    {"!<CDLTransform> { slope: [.inf, 1, 1] }", 1, {0x7f800000u, 0x3ecccccdu, 0x3e99999au}},
    {"!<CDLTransform> { slope: [.nan, 1, 1] }", 0, {0, 0, 0}},
    {"!<ExponentTransform> { value: [2, 1, 1, 1] }", 1, {0x3e8000acu, 0x3ecccca8u, 0x3e9999feu}},
};
