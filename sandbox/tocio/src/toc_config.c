/*
 * tocio - config model: parse a YAML node tree into a queryable OCIO config and
 * provide colorspace/role/display/view lookups.
 *
 * Strict Safe C. The node tree is read through the toc_sc_node_* views
 * (toc_safec.h). The `T **` entry points (toc_config_parse,
 * toc_cfg_view_looks) and toc_config_set_file_reader (its function-pointer
 * type has `T **` parameters) live in plain-C toc_config_api.c.
 *
 * Reimplemented from the OpenColorIO config format (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_config.h"
#include <limits.h>

/* Legacy calls without an ownership contract (toc_core.c). */
__unsafe static const toc_allocator *_Static sc_default_allocator(void) {
    return toc_default_allocator();
}
__unsafe static void cfg_arena_free(toc_config *cfg) { toc_arena_free(&cfg->ar); }
/* The parsed tree's top-level mapping (NULL only while parsing). */
__unsafe static const toc_node *_Nullable cfg_root(const toc_config *cfg) {
    return cfg->root;
}

/* Hang the tree (allocated from cfg->ar, which owns it) on the config. */
__unsafe static void cfg_set_root(toc_config *cfg, toc_node *root) {
    cfg->root = root;
}

/* A zeroed config from `a`, its allocator and empty arena set, or NULL. */
__unsafe static toc_config *_Owned _Nullable cfg_alloc_raw(const toc_allocator *a) {
    toc_config *cfg = (toc_config *)toc_malloc(a, sizeof(toc_config));
    if (cfg) *cfg = (toc_config){0};
    return cfg;
}
__unsafe static void cfg_arena_init(toc_config *cfg, const toc_allocator *a) {
    toc_arena_init(&cfg->ar, a);
}
static toc_config *_Owned _Nullable cfg_alloc(const toc_allocator *a) {
    toc_config *_Owned _Nullable cfg = cfg_alloc_raw(a);
    if (!cfg) return NULL;
    cfg->alloc = *a;
    cfg_arena_init(cfg, a);
    return _Take(cfg);
}
/* Give a config's memory back to the allocator it came from. */
__unsafe static void cfg_release(const toc_allocator *a, toc_config *_Owned cfg) {
    toc_free(a, (void *)cfg);
}

toc_config *_Owned _Nullable toc_config_parse_new(const char *__counted_by(len) yaml,
                                           size_t len,
                                           const toc_allocator *_Nullable a,
                                           toc_result *rc) {
    const toc_allocator *al = a ? a : sc_default_allocator();
    toc_config *_Owned cfg;
    toc_node *root;
    int err = 0;
    cfg = cfg_alloc(al);
    if (!cfg) {
        *rc = TOC_ERROR_OUT_OF_MEMORY;
        return NULL;
    }
    root = toc_yaml_parse_tree(&cfg->ar, yaml, len, rc, &err);
    if (!root) {
        cfg_arena_free(cfg);
        cfg_release(al, cfg);
        return NULL;
    }
    cfg_set_root(cfg, root);
    *rc = TOC_SUCCESS;
    return cfg;
}

/* toc_config_free: the legacy prototype hands over a plain pointer, so the
 * release is done unchecked (the caller gives up `cfg`). */
__unsafe static void cfg_destroy(toc_config *cfg) {
    toc_allocator a = cfg->alloc;
    toc_arena_free(&cfg->ar);
    toc_free(&a, (void *)cfg);
}
void toc_config_free(toc_config *_Nullable cfg) {
    if (!cfg) return;
    cfg_destroy(cfg);
}

/* ---- colorspace / role lookups ------------------------------------------- */
static const toc_node *_Nullable cs_seq(const toc_config *cfg,
                                        const char *__null_terminated key) {
    return toc_yaml_map_get(cfg_root(cfg), key);
}

/* The view-transform section is `view_transforms` (plural) in the OCIO v2 spec
 * and in every real config; older/handwritten configs may use the singular
 * `view_transform`. Accept both. */
static const toc_node *_Nullable vt_seq(const toc_config *cfg) {
    const toc_node *s = cs_seq(cfg, "view_transforms");
    if (!s) s = cs_seq(cfg, "view_transform");
    return s;
}

static int name_matches(const toc_node *_Nullable cs,
                        const char *_Nullable __null_terminated name) {
    const toc_node *nm = toc_yaml_map_get(cs, "name");
    const toc_node *al;
    size_t i;
    const char *__null_terminated s = nm ? toc_yaml_scalar(nm) : NULL;
    if (s && toc_strcmp(s, name) == 0) return 1;
    al = toc_yaml_map_get(cs, "aliases");
    if (al && al->kind == TOC_NODE_SEQ) {
        for (i = 0; i < al->n_items; ++i) {
            const char *__null_terminated as = toc_yaml_scalar(toc_sc_node_item(al, i));
            if (as && toc_strcmp(as, name) == 0) return 1;
        }
    } else if (al && al->kind == TOC_NODE_SCALAR) {
        const char *__null_terminated as = toc_yaml_scalar(al);
        if (as && toc_strcmp(as, name) == 0) return 1;
    }
    return 0;
}

static const toc_node *_Nullable find_in_seq(const toc_node *_Nullable seq,
                                             const char *_Nullable __null_terminated name) {
    size_t i;
    if (!seq || seq->kind != TOC_NODE_SEQ) return NULL;
    for (i = 0; i < seq->n_items; ++i) {
        const toc_node *it = toc_sc_node_item(seq, i);
        if (name_matches(it, name)) return it;
    }
    return NULL;
}

/* Role name -> colorspace name. The result borrows from the config's arena
 * or is `name` itself, a lifetime Safe C cannot state for a second
 * parameter: the one audited spot. */
__unsafe static const char *_Nullable __null_terminated
resolve_role(const toc_config *_Nullable cfg,
             const char *_Nullable __null_terminated name) {
    const toc_node *roles, *r;
    if (!cfg || !name) return name;
    roles = toc_yaml_map_get(cfg_root(cfg), "roles");
    r = roles ? toc_yaml_map_get(roles, name) : NULL;
    if (r) {
        const char *__null_terminated cs = toc_yaml_scalar(r);
        if (cs) return cs;
    }
    return name;
}
/* items[index] of the SEQ `s` (NULL when `s` is not a SEQ or out of range). */
static const toc_node *_Nullable seq_at(const toc_node *_Nullable s, int index) {
    if (!s || s->kind != TOC_NODE_SEQ || index < 0) return NULL;
    return toc_sc_node_item(s, (size_t)index);
}
static int seq_count_int(const toc_node *_Nullable s) {
    if (s && s->kind == TOC_NODE_SEQ)
        return s->n_items > (size_t)INT_MAX ? INT_MAX : (int)s->n_items;
    return 0;
}

const toc_node *_Nullable toc_cfg_find_colorspace(const toc_config *_Nullable cfg,
                                                  const char *_Nullable __null_terminated name) {
    const toc_node *r;
    if (!cfg || !name) return NULL;
    r = find_in_seq(cs_seq(cfg, "colorspaces"), name);
    if (r) return r;
    return find_in_seq(cs_seq(cfg, "display_colorspaces"), name);
}

int toc_cfg_cs_in_display_section(const toc_config *_Nullable cfg,
                                  const char *_Nullable __null_terminated name) {
    if (!cfg || !name) return 0;
    return find_in_seq(cs_seq(cfg, "display_colorspaces"),
                       resolve_role(cfg, name)) != NULL;
}

/* ---- look introspection (public API) ------------------------------------- */
int toc_config_num_looks(const toc_config *_Nullable cfg) {
    return seq_count_int(cfg ? cs_seq(cfg, "looks") : NULL);
}
const char *_Nullable __null_terminated
toc_config_look_name(const toc_config *_Nullable cfg, int index) {
    const toc_node *it = seq_at(cfg ? cs_seq(cfg, "looks") : NULL, index);
    if (!it) return NULL;
    return toc_yaml_scalar(toc_yaml_map_get(it, "name"));
}
int toc_config_num_view_transforms(const toc_config *_Nullable cfg) {
    return seq_count_int(cfg ? vt_seq(cfg) : NULL);
}
const char *_Nullable __null_terminated
toc_config_view_transform_name(const toc_config *_Nullable cfg, int index) {
    const toc_node *it = seq_at(cfg ? vt_seq(cfg) : NULL, index);
    if (!it) return NULL;
    return toc_yaml_scalar(toc_yaml_map_get(it, "name"));
}

const char *_Nullable __null_terminated
toc_cfg_resolve_role(const toc_config *_Nullable cfg,
                     const char *_Nullable __null_terminated name) {
    return resolve_role(cfg, name);
}

int toc_cfg_is_data(const toc_node *_Nullable cs) {
    const toc_node *d = toc_yaml_map_get(cs, "isdata");
    const char *__null_terminated s = d ? toc_yaml_scalar(d) : NULL;
    return s && (toc_strcmp(s, "true") == 0 || toc_strcmp(s, "1") == 0);
}

const toc_node *_Nullable toc_cfg_cs_transform(const toc_node *_Nullable cs,
                                               int want_to_ref,
                                               int *_Nullable out_invert) {
    /* OCIO v1 used to_reference/from_reference; v2 splits the reference into a
     * scene-referred and a display-referred space (to/from_scene_reference,
     * to/from_display_reference). Recognize all of them so a display colorspace
     * is never silently treated as identity - if its transform is a builtin we
     * don't implement, walk() reports it loudly as UNSUPPORTED. */
    const toc_node *to = toc_yaml_map_get(cs, "to_reference");
    const toc_node *from = toc_yaml_map_get(cs, "from_reference");
    if (!to) to = toc_yaml_map_get(cs, "to_scene_reference");
    if (!from) from = toc_yaml_map_get(cs, "from_scene_reference");
    if (!to) to = toc_yaml_map_get(cs, "to_display_reference");
    if (!from) from = toc_yaml_map_get(cs, "from_display_reference");
    if (out_invert) *out_invert = 0;
    if (want_to_ref) {
        if (to) return to;
        if (from) { if (out_invert) *out_invert = 1; return from; }
    } else {
        if (from) return from;
        if (to) { if (out_invert) *out_invert = 1; return to; }
    }
    return NULL;
}

/* ---- introspection ------------------------------------------------------- */
int toc_config_num_colorspaces(const toc_config *_Nullable cfg) {
    return seq_count_int(cfg ? cs_seq(cfg, "colorspaces") : NULL);
}
const char *_Nullable __null_terminated
toc_config_colorspace_name(const toc_config *_Nullable cfg, int index) {
    const toc_node *it = seq_at(cfg ? cs_seq(cfg, "colorspaces") : NULL, index);
    if (!it) return NULL;
    return toc_yaml_scalar(toc_yaml_map_get(it, "name"));
}
const char *_Nullable __null_terminated
toc_config_role(const toc_config *_Nullable cfg,
                const char *_Nullable __null_terminated role) {
    const toc_node *roles = cfg ? toc_yaml_map_get(cfg_root(cfg), "roles") : NULL;
    const toc_node *r = roles ? toc_yaml_map_get(roles, role) : NULL;
    return r ? toc_yaml_scalar(r) : NULL;
}
int toc_config_num_displays(const toc_config *_Nullable cfg) {
    const toc_node *d = cfg ? toc_yaml_map_get(cfg_root(cfg), "displays") : NULL;
    return (d && d->kind == TOC_NODE_MAP) ? (int)d->n_pairs : 0;
}
const char *_Nullable __null_terminated
toc_config_display_name(const toc_config *_Nullable cfg, int index) {
    const toc_node *d = cfg ? toc_yaml_map_get(cfg_root(cfg), "displays") : NULL;
    if (!d || d->kind != TOC_NODE_MAP || index < 0) return NULL;
    return toc_sc_node_key(d, (size_t)index);
}
int toc_config_num_views(const toc_config *_Nullable cfg,
                         const char *_Nullable __null_terminated display) {
    const toc_node *d = cfg ? toc_yaml_map_get(cfg_root(cfg), "displays") : NULL;
    const toc_node *v = d ? toc_yaml_map_get(d, display) : NULL;
    return (v && v->kind == TOC_NODE_SEQ) ? (int)v->n_items : 0;
}
/* ---- view transform lookup ------------------------------------------------ */
static const toc_node *_Nullable find_vt(const toc_config *_Nullable cfg,
                                         const char *_Nullable __null_terminated name) {
    /* cfg is always non-NULL from the processor; vt_seq needs it. */
    if (!cfg) return NULL;
    return find_in_seq(vt_seq(cfg), name);
}
const toc_node *_Nullable toc_cfg_find_view_transform(const toc_config *_Nullable cfg,
                                                      const char *_Nullable __null_terminated name) {
    return find_vt(cfg, name);
}

/* The view transform OCIO uses to bridge the scene and display references in a
 * plain colorspace<->colorspace conversion: the `default_view_transform` by name,
 * else the first view transform. NULL if there are none. */
const toc_node *_Nullable toc_cfg_default_view_transform(const toc_config *_Nullable cfg) {
    const toc_node *vts, *name;
    if (!cfg) return NULL;
    name = toc_yaml_map_get(cfg_root(cfg), "default_view_transform");
    if (name) {
        const char *__null_terminated s = toc_yaml_scalar(name);
        const toc_node *vt = s ? find_vt(cfg, s) : NULL;
        if (vt) return vt;
    }
    vts = vt_seq(cfg);
    return (vts && vts->kind == TOC_NODE_SEQ && vts->n_items) ? toc_sc_node_item(vts, 0)
                                                              : NULL;
}

/* ---- look lookup --------------------------------------------------------- */
const toc_node *_Nullable toc_cfg_find_look(const toc_config *_Nullable cfg,
                                            const char *_Nullable __null_terminated name) {
    if (!cfg) return NULL;
    return find_in_seq(cs_seq(cfg, "looks"), name);
}

/* The arena-owned bytes of a SCALAR node's string seen from offset pos:
 * [0, pos + strlen(scalar + pos) + 1). The YAML parser allocates every
 * scalar it stores from the config's arena, so the bytes are writable; pos
 * only ever moves past NULs toc_cfg_view_looks_next wrote itself (it stops
 * at the string's own terminator), so scalar + pos stays inside the
 * allocation. */
__unsafe static char *__bidi_indexable looks_bytes(const toc_node *lk, size_t pos) {
    __unsafe {
        char *__unsafe_indexable raw = (char *__unsafe_indexable)lk->scalar;
        size_t n = pos + toc_strlen(__unsafe_forge_null_terminated(const char *, raw + pos)) + 1;
        (void)n; /* bound only under Safe C */
        return __unsafe_forge_bidi_indexable(char *, raw, n);
    }
}

int toc_cfg_view_looks_next(const toc_node *lk, size_t *pos, size_t *start) {
    char *s;
    size_t i = *pos;
    if (!toc_yaml_scalar(lk)) return 0;
    s = looks_bytes(lk, i);
    if (!s[i]) return 0;
    while (s[i] == ' ' || s[i] == ',') ++i;
    if (!s[i]) { *pos = i; return 0; }
    *start = i;
    while (s[i] && s[i] != ',') ++i;
    if (s[i]) { s[i] = '\0'; ++i; } /* mutate in place (owned by arena) */
    *pos = i;
    return 1;
}

/* ---- active displays/views ------------------------------------------------ */
int toc_config_num_active_displays(const toc_config *_Nullable cfg) {
    const toc_node *a = cfg ? toc_yaml_map_get(cfg_root(cfg), "active_displays") : NULL;
    if (!a) return -1; /* not set = all active */
    if (a->kind == TOC_NODE_SEQ) return (int)a->n_items;
    return 0;
}
const char *_Nullable __null_terminated
toc_config_active_display_name(const toc_config *_Nullable cfg, int index) {
    const toc_node *it =
        seq_at(cfg ? toc_yaml_map_get(cfg_root(cfg), "active_displays") : NULL, index);
    return toc_yaml_scalar(it);
}

int toc_config_num_active_views(const toc_config *_Nullable cfg) {
    const toc_node *a = cfg ? toc_yaml_map_get(cfg_root(cfg), "active_views") : NULL;
    if (!a) return -1; /* not set = all active */
    if (a->kind == TOC_NODE_SEQ) return (int)a->n_items;
    return 0;
}
const char *_Nullable __null_terminated
toc_config_active_view_name(const toc_config *_Nullable cfg, int index) {
    const toc_node *it =
        seq_at(cfg ? toc_yaml_map_get(cfg_root(cfg), "active_views") : NULL, index);
    return toc_yaml_scalar(it);
}

const char *_Nullable __null_terminated
toc_config_view_name(const toc_config *_Nullable cfg,
                     const char *_Nullable __null_terminated display, int index) {
    const toc_node *d = cfg ? toc_yaml_map_get(cfg_root(cfg), "displays") : NULL;
    const toc_node *v = d ? toc_yaml_map_get(d, display) : NULL;
    const toc_node *it = seq_at(v, index);
    if (!it) return NULL;
    return toc_yaml_scalar(toc_yaml_map_get(it, "name"));
}
