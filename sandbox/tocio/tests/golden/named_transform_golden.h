/* Made by scripts/gen_named_transform_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
static const struct { const char *view; const char *ntsrc; const char *ntdst; int ok; float rgb[3]; } NAMED_TRANSFORM_GOLDEN[] = {
    {"nt_view", NULL, NULL, 1, {0.5f, 0.400000006f, 0.300000012f}},
    {"nt_alias", NULL, NULL, 1, {0.5f, 0.400000006f, 0.300000012f}},
    {"nt_cs", NULL, NULL, 1, {0.707109451f, 0.399998903f, 0.300002992f}},
    {"plain", NULL, NULL, 1, {0.707109451f, 0.399998903f, 0.300002992f}},
    {"cst_src", "nt1", "lin", 1, {0.250005126f, 0.399998903f, 0.300002992f}},
    {"cst_src", "lin", "nt2", 1, {0.250005126f, 0.399998903f, 0.300002992f}},
    {"cst_src", "nt1", "nt2", 1, {0.0625023916f, 0.399998903f, 0.300002992f}},
};
