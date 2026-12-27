/* Made by scripts/gen_clf_curves_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
static const struct { const char *xml; float rgb[3]; } CLF_CURVES_GOLDEN[] = {
    {"<GradingRGBCurve inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"log\"><Red><ControlPoints>0 0 0.5 0.6 1 1</ControlPoints></Red><Green><ControlPoints>0 0 1 1</ControlPoints><Slopes>1 1</Slopes></Green><Master><ControlPoints>0 0 0.25 0.2 0.75 0.8 1 1</ControlPoints></Master></GradingRGBCurve>", {0.626977801f, 0.373022288f, 0.255348206f}},
    {"<GradingRGBCurve inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linearRev\"><Blue><ControlPoints>0 0 0.5 0.7 1 1</ControlPoints></Blue></GradingRGBCurve>", {0.500004411f, 0.400002211f, 0.261026144f}},
    {"<GradingRGBCurve inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"video\" bypassLinToLog=\"true\"><Red><ControlPoints>0 0 1 1.2</ControlPoints></Red></GradingRGBCurve>", {0.600000024f, 0.400000006f, 0.300000012f}},
    {"<GradingHueCurve inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"log\"><HueSat><ControlPoints>0 1 0.25 1.3 0.5 0.8 0.75 1.1 1 1</ControlPoints></HueSat><SatLum><ControlPoints>0 0 0.5 0.1 1 0</ControlPoints></SatLum></GradingHueCurve>", {0.425788015f, 0.29578802f, 0.165788025f}},
    {"<GradingHueCurve inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"video\"><HueHue><ControlPoints>0 0 0.5 0.5 1 1</ControlPoints></HueHue><HueSat><ControlPoints>0 0.8 0.5 1.2 1 0.8</ControlPoints></HueSat></GradingHueCurve>", {0.499931157f, 0.400011241f, 0.300091326f}},
};
