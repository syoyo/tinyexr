/* Made by scripts/gen_look_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
/* The transform goes between the two parts, without its `!<`. */
#define LOOK_CONFIG_HEAD \
    "ocio_profile_version: 2.3\n" \
    "roles: {default: ref, look_role: b}\n" \
    "displays:\n" \
    "  D:\n" \
    "    - !<View> {name: simple, colorspace: d}\n" \
    "    - !<View> {name: scene, colorspace: a}\n" \
    "    - !<View> {name: vt, view_transform: V, display_colorspace: d}\n" \
    "    - !<View> {name: vtlook, view_transform: V, display_colorspace: d, looks: \"l1, -l2\"}\n" \
    "    - !<View> {name: vd, view_transform: W, display_colorspace: d}\n" \
    "    - !<View> {name: vdlook, view_transform: W, display_colorspace: d, looks: l3}\n" \
    "    - !<View> {name: simplelook, colorspace: a, looks: \"+l2, l1\"}\n" \
    "    - !<View> {name: vto, view_transform: X, display_colorspace: d}\n" \
    "    - !<View> {name: raw, colorspace: data}\n" \
    "default_view_transform: V\n" \
    "view_transforms:\n" \
    "  - !<ViewTransform>\n" \
    "    name: V\n" \
    "    from_scene_reference: !<MatrixTransform> {offset: [0.125, 0, 0, 0]}\n" \
    "    to_scene_reference: !<MatrixTransform> {offset: [-0.25, 0, 0, 0]}\n" \
    "  - !<ViewTransform>\n" \
    "    name: W\n" \
    "    from_display_reference: !<MatrixTransform> {offset: [0, 0.5, 0, 0]}\n" \
    "  - !<ViewTransform>\n" \
    "    name: X\n" \
    "    to_scene_reference: !<MatrixTransform> {offset: [0, 0, 3, 0]}\n" \
    "looks:\n" \
    "  - !<Look>\n" \
    "    name: l1\n" \
    "    process_space: a\n" \
    "    transform: !<MatrixTransform> {offset: [0, 0, 0.0625, 0]}\n" \
    "  - !<Look>\n" \
    "    name: l2\n" \
    "    process_space: b\n" \
    "    transform: !<MatrixTransform> {offset: [1, 0, 0, 0]}\n" \
    "    inverse_transform: !<MatrixTransform> {offset: [0, 7, 0, 0]}\n" \
    "  - !<Look>\n" \
    "    name: l3\n" \
    "    process_space: look_role\n" \
    "    inverse_transform: !<MatrixTransform> {offset: [0, 0, 5, 0]}\n" \
    "  - !<Look>\n" \
    "    name: l4\n" \
    "    process_space: d\n" \
    "    transform: !<MatrixTransform> {offset: [0, 0, 9, 0]}\n" \
    "display_colorspaces:\n" \
    "  - !<ColorSpace>\n" \
    "    name: d\n" \
    "    from_display_reference: !<MatrixTransform> {matrix: [4, 0, 0, 0, 0, 4, 0, 0, 0, 0, 4, 0, 0, 0, 0, 1]}\n" \
    "  - !<ColorSpace>\n" \
    "    name: dref\n" \
    "colorspaces:\n" \
    "  - !<ColorSpace>\n" \
    "    name: ref\n" \
    "  - !<ColorSpace>\n" \
    "    name: data\n" \
    "    isdata: true\n" \
    "  - !<ColorSpace>\n" \
    "    name: a\n" \
    "    to_scene_reference: !<MatrixTransform> {matrix: [2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1]}\n" \
    "  - !<ColorSpace>\n" \
    "    name: b\n" \
    "    from_scene_reference: !<MatrixTransform> {offset: [0.5, 0.25, 0.125, 0]}\n" \
    "  - !<ColorSpace>\n" \
    "    name: enc\n" \
    "    to_scene_reference: !<"
#define LOOK_CONFIG_TAIL "}\n"
static const float LOOK_PIXEL[3] = {0.5f, 0.25f, 0.75f};
static const struct { const char *xf; int ok; float rgb[3]; } LOOK_GOLDEN[] = {
    {"ColorSpaceTransform> {src: a, dst: b",
     1, {1.5f, 0.75f, 1.625f}},
    {"ColorSpaceTransform> {src: a, dst: b, direction: inverse",
     1, {0.0f, 0.0f, 0.3125f}},
    {"ColorSpaceTransform> {src: a, dst: d",
     1, {4.5f, 2.0f, 6.0f}},
    {"ColorSpaceTransform> {src: a, dst: d, direction: inverse",
     1, {-0.0625f, 0.03125f, 0.09375f}},
    {"ColorSpaceTransform> {src: d, dst: a",
     1, {-0.0625f, 0.03125f, 0.09375f}},
    {"ColorSpaceTransform> {src: d, dst: a, direction: inverse",
     1, {4.5f, 2.0f, 6.0f}},
    {"ColorSpaceTransform> {src: d, dst: dref",
     1, {0.125f, 0.0625f, 0.1875f}},
    {"ColorSpaceTransform> {src: d, dst: dref, direction: inverse",
     1, {2.0f, 1.0f, 3.0f}},
    {"ColorSpaceTransform> {src: a, dst: data",
     1, {0.5f, 0.25f, 0.75f}},
    {"ColorSpaceTransform> {src: a, dst: data, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"ColorSpaceTransform> {src: a, dst: a",
     1, {0.5f, 0.25f, 0.75f}},
    {"ColorSpaceTransform> {src: a, dst: a, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"ColorSpaceTransform> {src: nope, dst: a",
     0, {0, 0, 0}},
    {"ColorSpaceTransform> {src: nope, dst: a, direction: inverse",
     0, {0, 0, 0}},
    {"ColorSpaceTransform> {src: a, dst: data, data_bypass: false",
     1, {1.0f, 0.5f, 1.5f}},
    {"ColorSpaceTransform> {src: a, dst: data, data_bypass: false, direction: inverse",
     1, {0.25f, 0.125f, 0.375f}},
    {"DisplayViewTransform> {src: a, display: D, view: simple",
     1, {4.5f, 2.0f, 6.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: simple, direction: inverse",
     1, {-0.0625f, 0.03125f, 0.09375f}},
    {"DisplayViewTransform> {src: d, display: D, view: simple",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: d, display: D, view: simple, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: scene",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: scene, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: d, display: D, view: scene",
     1, {-0.0625f, 0.03125f, 0.09375f}},
    {"DisplayViewTransform> {src: d, display: D, view: scene, direction: inverse",
     1, {4.5f, 2.0f, 6.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: vt",
     1, {4.5f, 2.0f, 6.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: vt, direction: inverse",
     1, {-0.0625f, 0.03125f, 0.09375f}},
    {"DisplayViewTransform> {src: d, display: D, view: vt",
     1, {0.0f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: d, display: D, view: vt, direction: inverse",
     1, {0.0f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: vtlook",
     1, {4.5f, 30.0f, 6.5f}},
    {"DisplayViewTransform> {src: a, display: D, view: vtlook, direction: inverse",
     1, {0.4375f, 0.03125f, 0.03125f}},
    {"DisplayViewTransform> {src: d, display: D, view: vtlook",
     1, {0.0f, 28.25f, 1.25f}},
    {"DisplayViewTransform> {src: d, display: D, view: vtlook, direction: inverse",
     1, {4.0f, 0.25f, 0.25f}},
    {"DisplayViewTransform> {src: a, display: D, view: vd",
     1, {4.5f, 4.0f, 6.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: vd, direction: inverse",
     1, {-0.0625f, -0.21875f, 0.09375f}},
    {"DisplayViewTransform> {src: d, display: D, view: vd",
     1, {0.5f, 2.25f, 0.75f}},
    {"DisplayViewTransform> {src: d, display: D, view: vd, direction: inverse",
     1, {0.5f, -1.75f, 0.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: vdlook",
     1, {4.5f, 4.0f, -14.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: vdlook, direction: inverse",
     1, {-0.0625f, -0.21875f, 2.59375f}},
    {"DisplayViewTransform> {src: d, display: D, view: vdlook",
     1, {0.0f, 2.25f, -19.25f}},
    {"DisplayViewTransform> {src: d, display: D, view: vdlook, direction: inverse",
     1, {0.0f, -1.75f, 20.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: simplelook",
     1, {1.0f, 0.25f, 0.8125f}},
    {"DisplayViewTransform> {src: a, display: D, view: simplelook, direction: inverse",
     1, {0.5f, 3.75f, 0.6875f}},
    {"DisplayViewTransform> {src: d, display: D, view: simplelook",
     1, {0.4375f, 0.03125f, 0.15625f}},
    {"DisplayViewTransform> {src: d, display: D, view: simplelook, direction: inverse",
     1, {4.5f, 30.0f, 5.5f}},
    {"DisplayViewTransform> {src: a, display: D, view: vto",
     1, {4.0f, 2.0f, -6.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: vto, direction: inverse",
     1, {0.0625f, 0.03125f, 1.59375f}},
    {"DisplayViewTransform> {src: d, display: D, view: vto",
     1, {-0.5f, 0.25f, -11.25f}},
    {"DisplayViewTransform> {src: d, display: D, view: vto, direction: inverse",
     1, {1.0f, 0.25f, 12.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: raw",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: raw, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: d, display: D, view: raw",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: d, display: D, view: raw, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: a, display: D, view: nope",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: a, display: D, view: nope, direction: inverse",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: d, display: D, view: nope",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: d, display: D, view: nope, direction: inverse",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: a, display: D, view: vtlook, looks_bypass: true",
     1, {4.5f, 2.0f, 6.0f}},
    {"DisplayViewTransform> {src: a, display: D, view: vtlook, looks_bypass: true, direction: inverse",
     1, {-0.0625f, 0.03125f, 0.09375f}},
    {"DisplayViewTransform> {src: data, display: D, view: vtlook",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: data, display: D, view: vtlook, direction: inverse",
     1, {0.5f, 0.25f, 0.75f}},
    {"DisplayViewTransform> {src: data, display: D, view: vtlook, data_bypass: false",
     1, {4.5f, 30.0f, 6.5f}},
    {"DisplayViewTransform> {src: data, display: D, view: vtlook, data_bypass: false, direction: inverse",
     1, {0.875f, 0.0625f, 0.0625f}},
    {"DisplayViewTransform> {display: D, view: vt",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {display: D, view: vt, direction: inverse",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: a, display: D, view: vtlook, looks_bypass: maybe",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: a, display: D, view: vtlook, looks_bypass: maybe, direction: inverse",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: a, display: E, view: vt",
     0, {0, 0, 0}},
    {"DisplayViewTransform> {src: a, display: E, view: vt, direction: inverse",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"l1\"",
     1, {1.5f, 0.75f, 1.75f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1\", direction: inverse",
     1, {0.0f, 0.0f, 0.25f}},
    {"LookTransform> {src: a, dst: b, looks: \"-l1\"",
     1, {1.5f, 0.75f, 1.5f}},
    {"LookTransform> {src: a, dst: b, looks: \"-l1\", direction: inverse",
     1, {0.0f, 0.0f, 0.375f}},
    {"LookTransform> {src: a, dst: b, looks: \"+l2\"",
     1, {2.5f, 0.75f, 1.625f}},
    {"LookTransform> {src: a, dst: b, looks: \"+l2\", direction: inverse",
     1, {0.0f, 3.5f, 0.3125f}},
    {"LookTransform> {src: a, dst: b, looks: \"-l2\"",
     1, {1.5f, 7.75f, 1.625f}},
    {"LookTransform> {src: a, dst: b, looks: \"-l2\", direction: inverse",
     1, {0.5f, 0.0f, 0.3125f}},
    {"LookTransform> {src: a, dst: b, looks: \"l3\"",
     1, {1.5f, 0.75f, -3.375f}},
    {"LookTransform> {src: a, dst: b, looks: \"l3\", direction: inverse",
     1, {0.0f, 0.0f, 2.8125f}},
    {"LookTransform> {src: a, dst: b, looks: \"-l3\"",
     1, {1.5f, 0.75f, 6.625f}},
    {"LookTransform> {src: a, dst: b, looks: \"-l3\", direction: inverse",
     1, {0.0f, 0.0f, -2.1875f}},
    {"LookTransform> {src: a, dst: b, looks: \"l4\"",
     1, {1.375f, 0.75f, 3.875f}},
    {"LookTransform> {src: a, dst: b, looks: \"l4\", direction: inverse",
     1, {-0.0625f, 0.0f, -0.8125f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1, l2\"",
     1, {2.5f, 0.75f, 1.75f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1, l2\", direction: inverse",
     1, {0.0f, 3.5f, 0.25f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1:l2\"",
     1, {2.5f, 0.75f, 1.75f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1:l2\", direction: inverse",
     1, {0.0f, 3.5f, 0.25f}},
    {"LookTransform> {src: a, dst: b, looks: \" l1 , -l2 , \"",
     1, {1.5f, 7.75f, 1.75f}},
    {"LookTransform> {src: a, dst: b, looks: \" l1 , -l2 , \", direction: inverse",
     1, {0.5f, 0.0f, 0.25f}},
    {"LookTransform> {src: a, dst: b, looks: \"--l1\"",
     1, {1.5f, 0.75f, 1.5f}},
    {"LookTransform> {src: a, dst: b, looks: \"--l1\", direction: inverse",
     1, {0.0f, 0.0f, 0.375f}},
    {"LookTransform> {src: a, dst: b, looks: \"- l1\"",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"- l1\", direction: inverse",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"\"",
     1, {1.5f, 0.75f, 1.625f}},
    {"LookTransform> {src: a, dst: b, looks: \"\", direction: inverse",
     1, {0.0f, 0.0f, 0.3125f}},
    {"LookTransform> {src: a, dst: b, looks: \"nope\"",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"nope\", direction: inverse",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"l1 | l2\"",
     1, {1.5f, 0.75f, 1.75f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1 | l2\", direction: inverse",
     1, {0.0f, 0.0f, 0.25f}},
    {"LookTransform> {src: a, dst: b, looks: \"nope | l1\"",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"nope | l1\", direction: inverse",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, dst: b, looks: \"l1,,l2\"",
     1, {2.5f, 0.75f, 1.75f}},
    {"LookTransform> {src: a, dst: b, looks: \"l1,,l2\", direction: inverse",
     1, {0.0f, 3.5f, 0.25f}},
    {"LookTransform> {src: a, dst: b, looks: \"l2, l2\"",
     1, {3.5f, 0.75f, 1.625f}},
    {"LookTransform> {src: a, dst: b, looks: \"l2, l2\", direction: inverse",
     1, {0.0f, 7.0f, 0.3125f}},
    {"LookTransform> {src: a, dst: a, looks: l1",
     1, {0.5f, 0.25f, 0.8125f}},
    {"LookTransform> {src: a, dst: a, looks: l1, direction: inverse",
     1, {0.5f, 0.25f, 0.6875f}},
    {"LookTransform> {src: b, dst: d, looks: l1",
     1, {0.5f, 0.0f, 3.0f}},
    {"LookTransform> {src: b, dst: d, looks: l1, direction: inverse",
     1, {0.375f, 0.3125f, 0.1875f}},
    {"LookTransform> {src: a, dst: data, looks: l1",
     1, {0.5f, 0.25f, 0.8125f}},
    {"LookTransform> {src: a, dst: data, looks: l1, direction: inverse",
     1, {0.5f, 0.25f, 0.6875f}},
    {"LookTransform> {src: data, dst: a, looks: l1",
     1, {0.5f, 0.25f, 0.8125f}},
    {"LookTransform> {src: data, dst: a, looks: l1, direction: inverse",
     1, {0.5f, 0.25f, 0.6875f}},
    {"LookTransform> {src: a, dst: b",
     1, {1.5f, 0.75f, 1.625f}},
    {"LookTransform> {src: a, dst: b, direction: inverse",
     1, {0.0f, 0.0f, 0.3125f}},
    {"LookTransform> {src: a, looks: l1",
     0, {0, 0, 0}},
    {"LookTransform> {src: a, looks: l1, direction: inverse",
     0, {0, 0, 0}},
    {"LookTransform> {dst: a, looks: l1",
     0, {0, 0, 0}},
    {"LookTransform> {dst: a, looks: l1, direction: inverse",
     0, {0, 0, 0}},
};
