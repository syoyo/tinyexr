/* Made by scripts/gen_clf_gp_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
static const struct { const char *style; const char *body; float rgb[3]; } CLF_GP_GOLDEN[] = {
    {"linear", "<Contrast rgb=\"1.1 1.1 1.1\" master=\"1.1\"/><Exposure rgb=\"0.5 0.5 0.5\" master=\"0.5\"/><Pivot contrast=\"0.18\"/>", {1.39642823f, 1.06598413f, 0.752616465f}},
    {"linearRev", "<Contrast rgb=\"1.1 1.1 1.1\" master=\"1.1\"/><Exposure rgb=\"0.5 0.5 0.5\" master=\"0.5\"/>", {0.21396409f, 0.177928805f, 0.140278101f}},
    {"video", "<Contrast rgb=\"1.2 1.1 1.0\" master=\"1.15\"/><Gain rgb=\"1.1 1.0 0.9\" master=\"1.0\"/><Lift rgb=\"0.02 0.01 0.0\" master=\"0.01\"/><Saturation master=\"1.2\"/>", {0.590361834f, 0.407228768f, 0.244924769f}},
    {"videoRev", "<Contrast rgb=\"1.2 1.1 1.0\" master=\"1.15\"/><Gain rgb=\"1.1 1.0 0.9\" master=\"1.0\"/><Lift rgb=\"0.02 0.01 0.0\" master=\"0.01\"/>", {0.439545453f, 0.387999982f, 0.326333374f}},
    {"log", "<Brightness rgb=\"0.1 0.05 0.0\" master=\"0.05\"/><Contrast rgb=\"1.05 1.05 1.05\" master=\"1.05\"/><Gamma rgb=\"1.1 1.0 0.9\" master=\"1.0\"/><Saturation master=\"0.8\"/><Clamp black=\"0.0\" white=\"1.0\"/>", {0.518796325f, 0.404606968f, 0.286324501f}},
    {"logRev", "<Brightness rgb=\"0.1 0.05 0.0\" master=\"0.05\"/><Contrast rgb=\"1.05 1.05 1.05\" master=\"1.05\"/><Gamma rgb=\"1.1 1.0 0.9\" master=\"1.0\"/>", {0.459421247f, 0.399388045f, 0.343808979f}},
    {"linear", "<Offset rgb=\"0.02 -0.01 0.0\" master=\"0.0\"/><Exposure rgb=\"0.3 0.2 0.1\" master=\"0.1\"/><Pivot contrast=\"0.18\" black=\"0.0\" white=\"1.0\"/>", {0.686144114f, 0.480146348f, 0.344609499f}},
    {"log", "", {0.5f, 0.400000006f, 0.300000012f}},
};
