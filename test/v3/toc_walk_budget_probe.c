/*
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 * Included after toc_processor.c to check its actual shared walk counter.
 */
#include <stdio.h>
#include <stdlib.h>
static int check_nested_group(size_t children, int invert, toc_result expected, int steps) {
    toc_node **items = calloc(children, sizeof *items);
    if (!items) return 1;
    toc_node seq = {0}, inner = {0}, outerSeq = {0}, outer = {0};
    toc_node *innerItems[] = {&inner};
    toc_node *innerVals[] = {&seq};
    toc_node *outerVals[] = {&outerSeq};
    const char *keys[] = {"children"};
    seq.kind = TOC_NODE_SEQ;
    seq.items = items;
    seq.n_items = children;
    inner.kind = TOC_NODE_MAP;
    inner.tag = "GroupTransform";
    inner.keys = keys;
    inner.vals = innerVals;
    inner.n_pairs = 1;
    outerSeq.kind = TOC_NODE_SEQ;
    outerSeq.items = innerItems;
    outerSeq.n_items = 1;
    outer.kind = TOC_NODE_MAP;
    outer.tag = "GroupTransform";
    outer.keys = keys;
    outer.vals = outerVals;
    outer.n_pairs = 1;
    toc_op_list list = {0};
    toc_config cfg = {0};
    toc_result rc = walk(&cfg, &list, &outer, invert);
    free(items);
    if (rc != expected || list.build_steps != steps || list.build_depth != 0) return 1;
    return 0;
}

static int check_look(int initial, int invert, toc_result expected, int final) {
    static const char yaml[] =
        "ocio_profile_version: 2\n"
        "looks:\n"
        "  - !<Look>\n"
        "    name: simple\n"
        "    transform: !<GroupTransform> {children: []}\n";
    toc_config *cfg = NULL;
    toc_node name = {0};
    toc_op_list list = {0};
    if (!TOC_OK(toc_config_parse(yaml, sizeof yaml - 1, NULL, &cfg))) return 1;
    name.kind = TOC_NODE_SCALAR;
    name.scalar = "simple";
    list.build_steps = initial;
    toc_result rc = apply_looks(cfg, &list, &name, NULL, invert);
    toc_config_free(cfg);
    return rc != expected || list.build_steps != final || list.build_depth != 0;
}

static int check_display(int initial, int invert, toc_result expected, int final) {
    static const char yaml[] =
        "ocio_profile_version: 2\n"
        "colorspaces:\n"
        "  - !<ColorSpace> {name: lin}\n"
        "looks:\n"
        "  - !<Look>\n"
        "    name: simple\n"
        "    process_space: lin\n"
        "    transform: !<GroupTransform> {children: []}\n"
        "displays:\n"
        "  screen:\n"
        "    - !<View> {name: view, colorspace: lin, looks: simple}\n";
    toc_config *cfg = NULL;
    toc_op_list list = {0};
    if (!TOC_OK(toc_config_parse(yaml, sizeof yaml - 1, NULL, &cfg))) return 1;
    list.build_steps = initial;
    toc_result rc = emit_display_view(cfg, &list, "lin", "screen", "view", invert, 0, 1);
    toc_config_free(cfg);
    return rc != expected || list.build_steps != final || list.build_depth != 0;
}

int main(void) {
    toc_op_list list = {0};
    toc_config cfg = {0};
    for (int i = 0; i < TOC_MAX_WALK_STEPS; ++i) {
        if (walk(&cfg, &list, NULL, 0) != TOC_SUCCESS) return 1;
        if (list.build_steps != i + 1 || list.build_depth != 0) return 2;
    }
    if (walk(&cfg, &list, NULL, 0) != TOC_ERROR_PARSE) return 3;
    if (list.build_steps != TOC_MAX_WALK_STEPS + 1 || list.build_depth != 0) return 4;
    list.build_steps = 0;
    list.build_depth = TOC_MAX_WALK_DEPTH;
    if (walk(&cfg, &list, NULL, 0) != TOC_ERROR_PARSE || list.build_steps != 0) return 5;
    for (int invert = 0; invert <= 1; ++invert) {
        if (check_nested_group(TOC_MAX_WALK_STEPS - 3, invert, TOC_SUCCESS, TOC_MAX_WALK_STEPS - 1) ||
            check_nested_group(TOC_MAX_WALK_STEPS - 2, invert, TOC_SUCCESS, TOC_MAX_WALK_STEPS) ||
            check_nested_group(TOC_MAX_WALK_STEPS - 1, invert, TOC_ERROR_PARSE, TOC_MAX_WALK_STEPS + 1)) return 6;
        if (check_look(TOC_MAX_WALK_STEPS - 3, invert, TOC_SUCCESS, TOC_MAX_WALK_STEPS - 1) ||
            check_look(TOC_MAX_WALK_STEPS - 2, invert, TOC_SUCCESS, TOC_MAX_WALK_STEPS) ||
            check_look(TOC_MAX_WALK_STEPS - 1, invert, TOC_ERROR_PARSE, TOC_MAX_WALK_STEPS + 1)) return 7;
        if (check_display(TOC_MAX_WALK_STEPS - 3, invert, TOC_SUCCESS, TOC_MAX_WALK_STEPS - 1) ||
            check_display(TOC_MAX_WALK_STEPS - 2, invert, TOC_SUCCESS, TOC_MAX_WALK_STEPS) ||
            check_display(TOC_MAX_WALK_STEPS - 1, invert, TOC_ERROR_PARSE, TOC_MAX_WALK_STEPS + 1)) return 8;
    }
    puts("walk budget passes direct, nested group, look and display boundary checks");
    return 0;
}
