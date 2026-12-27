/* Made by scripts/gen_look_alt_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
static const struct { const char *looks; const char *src; int inverse; int ok; float rgb[3]; } LOOK_ALT_GOLDEN[] = {
    {"file_look", "ok.spi1d", 0, 1, {0.707109451f, 0.399998903f, 0.300002992f}},
    {"file_look", "missing.spi1d", 0, 0, {0, 0, 0}}, /* The specified file reference 'missing.spi1d' could not be lo */
    {"file_look | good", "missing.spi1d", 0, 1, {0.5f, 0.400000006f, 0.300000012f}},
    {"file_look | good", "ok.spi1d", 0, 1, {0.707109451f, 0.399998903f, 0.300002992f}},
    {"missing_look | good", "ok.spi1d", 0, 1, {0.5f, 0.400000006f, 0.300000012f}},
    {"missing_look | missing_look", "ok.spi1d", 0, 0, {0, 0, 0}}, /* (missing_look) The specified file reference 'missing.spi1d'  */
    {"good | file_look", "missing.spi1d", 0, 1, {0.5f, 0.400000006f, 0.300000012f}},
    {"missing | good", "ok.spi1d", 0, 0, {0, 0, 0}}, /* RunLookTokens error. The specified look, 'missing', cannot b */
};
