/* Made by scripts/gen_clf_tone_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
static const struct { const char *xml; float rgb[3]; } CLF_TONE_GOLDEN[] = {
    {"<GradingTone inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"log\"><Shadows rgb=\"1.1 1.0 0.9\" master=\"1.0\" start=\"0.5\" pivot=\"-7\"/></GradingTone>", {0.5f, 0.400000006f, 0.299733281f}},
    {"<GradingTone inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linear\"><Midtones rgb=\"1.2 1.1 1.0\" master=\"1.0\" center=\"0.4\" width=\"0.6\"/></GradingTone>", {0.558246911f, 0.425220519f, 0.300003529f}},
    {"<GradingTone inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"videoRev\"><Highlights rgb=\"1.1 1.2 1.0\" master=\"1.0\" start=\"0.3\" pivot=\"1\"/><SContrast master=\"1.2\"/></GradingTone>", {0.481399596f, 0.39861083f, 0.316250026f}},
    {"<GradingTone inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"log\"><Whites rgb=\"1.1 1.1 1.1\" master=\"1.0\" start=\"0.4\" width=\"0.5\"/><Blacks rgb=\"0.9 0.95 1.0\" master=\"1.0\" start=\"0.4\" width=\"0.5\"/></GradingTone>", {0.500968456f, 0.400000006f, 0.300000012f}},
};
