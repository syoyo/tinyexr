/*
 * tocio tests - compare every OpenColorIO built-in transform, in both
 * directions and in every backend, with values from OpenColorIO itself.
 *
 *   toc_builtin_check <golden.tsv> [work dir] [jobs] [unsupported.txt]
 *
 * The golden file comes from scripts/gen_builtin_golden.py. Each line is
 *   <fwd|inv> TAB <style> TAB <pixel> ...
 * where a pixel is six float bit patterns: RGB in, RGB out.
 *
 * With a fourth argument the golden file is the one of
 * scripts/gen_transform_golden.py instead: configs holding each other kind of
 * transform, as OpenColorIO writes them. Its lines are
 *   <fwd|inv> TAB <name> TAB <config version> TAB <YAML, \n escaped> TAB <pixel> ...
 * and the names listed in unsupported.txt must be rejected as unsupported: a
 * transform that starts to work has to be taken off that list. The generated C,
 * GLSL and Metal are compiled with $CC / $CXX (the shaders as C++).
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "tocio.h"
#include "toc_internal.h"
#include "ocio_builtin_names.h"
#include "toc_shader_cpp.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_PIXELS 64
#define TOL 2e-3f   /* of the largest reference channel, at least 0.001 */
typedef void (*apply_fn)(float *, size_t);
enum { INTERP, JIT, GEN_C, GLSL, METAL, N_BACKENDS };
static const char *const TAG[N_BACKENDS] = {"interp", "jit", "c", "glsl", "metal"};

typedef struct row {
    int inverse, n;
    char style[128];        /* or the name of the transform */
    char version[8], *yaml; /* transform rows only */
    float in[MAX_PIXELS][3], want[MAX_PIXELS][3];
} row;

static float absf(float v) { return v < 0 ? -v : v; }

static int with_yaml; /* reading transform rows */
static char *unsupported;

static int is_unsupported(const char *name) {
    size_t n = strlen(name);
    const char *p = unsupported;
    while (p && (p = strstr(p, name)) != NULL) {
        if ((p == unsupported || p[-1] == '\n') && p[n] == '\n') return 1;
        p += n;
    }
    return 0;
}

static char *read_text(const char *path) {
    FILE *f = fopen(path, "rb");
    char *s = f ? (char *)calloc(1, 1 << 16) : NULL;
    if (s) (void)!fread(s, 1, (1 << 16) - 1, f);
    if (f) fclose(f);
    return s;
}

static int parse_row(char *line, row *r) {
    char *p = strtok(line, "\t"), *q;
    if (!p || (strcmp(p, "fwd") && strcmp(p, "inv"))) return 0;
    r->inverse = p[0] == 'i';
    p = strtok(NULL, "\t");
    if (!p || strlen(p) >= sizeof(r->style)) return 0;
    strcpy(r->style, p);
    if (with_yaml) {
        char *o;
        p = strtok(NULL, "\t");
        if (!p || strlen(p) >= sizeof(r->version)) return 0;
        strcpy(r->version, p);
        p = strtok(NULL, "\t");
        o = r->yaml = p ? (char *)malloc(strlen(p) + 1) : NULL;
        if (!o) return 0;
        for (; *p; ++p)
            if (p[0] == '\\' && p[1] == 'n') { *o++ = '\n'; ++p; }
            else *o++ = *p;
        *o = 0;
    }
    for (r->n = 0; (p = strtok(NULL, "\t\n")) != NULL; ++r->n) {
        int k;
        if (r->n == MAX_PIXELS) return 0;
        for (k = 0; k < 6; ++k, p = q) {
            uint32_t bits = (uint32_t)strtoul(p, &q, 16);
            if (q == p) return 0;
            memcpy(k < 3 ? &r->in[r->n][k] : &r->want[r->n][k - 3], &bits, 4);
        }
    }
    return r->n > 0;
}

/* Alpha is 0.5 going in and must be 0.5 coming out. */
static int check(const row *r, const char *tag, apply_fn fn, const toc_op_list *l) {
    float px[MAX_PIXELS][4];
    int i, c, bad = 0;
    for (i = 0; i < r->n; ++i) {
        memcpy(px[i], r->in[i], sizeof(r->in[i]));
        px[i][3] = 0.5f;
    }
    if (fn) fn(px[0], (size_t)r->n);
    else toc_apply(l, px[0], (size_t)r->n, 4);
    for (i = 0; i < r->n; ++i) {
        const float *w = r->want[i], *g = px[i];
        float mag = 1e-3f;
        int ok = absf(g[3] - 0.5f) <= 1e-6f;
        for (c = 0; c < 3; ++c) if (absf(w[c]) > mag) mag = absf(w[c]);
        for (c = 0; c < 3; ++c) ok &= absf(g[c] - w[c]) <= TOL * mag; /* NaN fails */
        if (!ok && !bad++)
            printf("FAIL %s %s %s: in %g %g %g want %g %g %g got %g %g %g (%g)\n",
                   tag, r->inverse ? "inv" : "fwd", r->style, (double)r->in[i][0],
                   (double)r->in[i][1], (double)r->in[i][2], (double)w[0], (double)w[1],
                   (double)w[2], (double)g[0], (double)g[1], (double)g[2], (double)g[3]);
    }
    return bad != 0;
}

static int check_source(const row *r, const char *tag, const char *cc,
                        const char *src, const char *so) {
    char cmd[2048];
    void *h;
    apply_fn fn;
    int bad;
    snprintf(cmd, sizeof(cmd), "%s -w -O1 -ffp-contract=off -fPIC -shared "
             "-Isandbox/tocio/tests %s -o %s -lm", cc, src, so);
    if (system(cmd) != 0 || !(h = dlopen(so, RTLD_NOW))) {
        printf("FAIL %s %s: does not compile\n", tag, r->style);
        return 1;
    }
    fn = (apply_fn)dlsym(h, "tocio_apply");
    bad = !fn || check(r, tag, fn, NULL);
    dlclose(h);
    unlink(src);
    unlink(so);
    return bad;
}

/* One transform in every backend. Bit b of the result: backend b failed. */
static int run_row(const row *r, int id, const char *dir) {
    const char *cc = getenv("CC"), *cxx = getenv("CXX");
    static char yaml[1 << 15];
    char src[512], so[512];
    int from_enc = with_yaml || !r->inverse; /* the YAML has its own direction */
    toc_config *cfg = NULL;
    toc_op_list *l = NULL;
    toc_shader sh;
    toc_jit *jit = NULL;
    char *text = NULL;
    size_t len = 0;
    int b, rc, bad = 0;

    if (!cc || !*cc) cc = "cc";
    if (!cxx || !*cxx) cxx = "c++";
    if (with_yaml)
        snprintf(yaml, sizeof(yaml),
                 "ocio_profile_version: %s\n"
                 "colorspaces:\n  - !<ColorSpace>\n    name: ref\n"
                 "  - !<ColorSpace>\n    name: enc\n"
                 "    to_reference: %s\n", r->version, r->yaml);
    else snprintf(yaml, sizeof(yaml),
             "colorspaces:\n  - !<ColorSpace>\n    name: ref\n"
             "  - !<ColorSpace>\n    name: enc\n"
             "    to_scene_reference: !<BuiltinTransform> {style: %s}\n", r->style);
    rc = toc_config_parse(yaml, strlen(yaml), NULL, &cfg);
    if (TOC_OK(rc))
        rc = toc_processor_from_colorspaces(cfg, from_enc ? "enc" : "ref",
                                            from_enc ? "ref" : "enc", NULL, &l);
    if (is_unsupported(r->style)) {
        toc_op_list_free(l);
        toc_config_free(cfg);
        if (rc == TOC_ERROR_UNSUPPORTED) return 0;
        printf("FAIL %s: listed as unsupported, but the result is %d\n", r->style, rc);
        return 1;
    }
    if (!TOC_OK(rc)) {
        printf("FAIL %s %s: error %d\n", r->inverse ? "inv" : "fwd", r->style, rc);
        toc_config_free(cfg);
        return (1 << N_BACKENDS) - 1;
    }
    bad |= check(r, TAG[INTERP], NULL, l) << INTERP;
    if (TOC_OK(toc_jit_compile(l, 4, NULL, &jit)) && jit) {
        toc_jit_fn fn = toc_jit_func(jit);
        if (fn) bad |= check(r, TAG[JIT], (apply_fn)fn, NULL) << JIT;
        toc_jit_destroy(jit);
    }
    for (b = GEN_C; b < N_BACKENDS; ++b) {
        int ok;
        snprintf(src, sizeof(src), "%s/%d_%s.%s", dir, id, TAG[b], b == GEN_C ? "c" : "cpp");
        snprintf(so, sizeof(so), "%s/%d_%s.so", dir, id, TAG[b]);
        if (b == GEN_C) {
            FILE *f;
            ok = TOC_OK(toc_emit_c(l, NULL, NULL, &text, &len)) && text;
            f = ok ? fopen(src, "w") : NULL;
            ok = f && fwrite(text, 1, len, f) == len;
            if (f) ok = fclose(f) == 0 && ok;
            free(text);
            text = NULL;
        } else {
            rc = b == GLSL ? toc_emit_glsl(l, TOC_GLSL_330, NULL, &sh)
                           : toc_emit_metal(l, NULL, &sh);
            ok = TOC_OK(rc);
            if (ok) {
                ok = toc_write_shader_cpp(sh.source, src);
                toc_shader_free(&sh);
            }
        }
        if (!ok) printf("FAIL %s %s: no source emitted\n", TAG[b], r->style);
        bad |= (!ok || check_source(r, TAG[b], b == GEN_C ? cc : cxx, src, so)) << b;
    }
    toc_op_list_free(l);
    toc_config_free(cfg);
    return bad;
}

int main(int argc, char **argv) {
    static row rows[2 * OCIO_NUM_BUILTINS + 1];
    static char line[1 << 16];
    const char *dir = argc > 2 ? argv[2] : "build/builtin-check";
    int jobs = argc > 3 ? atoi(argv[3]) : 4, n = 0, i, j, failed = 0, pixels = 0, skipped = 0;
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;

    if (!f) {
        fprintf(stderr, "usage: %s golden.tsv [dir] [jobs] [unsupported.txt]\n", argv[0]);
        return 2;
    }
    if (argc > 4) {
        with_yaml = 1;
        unsupported = read_text(argv[4]);
        if (!unsupported) { perror(argv[4]); fclose(f); return 2; }
    }
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') continue;
        if (n == 2 * OCIO_NUM_BUILTINS || !parse_row(line, &rows[n])) {
            fprintf(stderr, "bad golden row %d\n", n);
            fclose(f);
            return 2;
        }
        if (with_yaml && is_unsupported(rows[n].style)) ++skipped;
        else pixels += rows[n].n;
        ++n;
    }
    fclose(f);
    if (!n) { fprintf(stderr, "no golden rows\n"); return 2; }
    for (i = 0; !with_yaml && i < 2 * OCIO_NUM_BUILTINS; ++i)
        if (i >= n || rows[i].inverse != (i & 1) ||
            strcmp(rows[i].style, OCIO_BUILTIN_NAMES[i / 2])) {
            fprintf(stderr, "golden row %d should be %s\n", i, OCIO_BUILTIN_NAMES[i / 2]);
            return 2;
        }
    mkdir(dir, 0777);
    if (jobs < 1) jobs = 1;
    if (jobs > 64) jobs = 64;
    fflush(stdout);
    for (j = 0; j < jobs; ++j) {
        pid_t pid = fork();
        if (pid < 0) { perror("fork"); failed = 1; jobs = j; break; }
        if (pid == 0) {
            int bad = 0;
            setvbuf(stdout, NULL, _IOLBF, 0);
            for (i = j; i < n; i += jobs) bad |= run_row(&rows[i], i, dir);
            fflush(stdout);
            _exit(bad != 0);
        }
    }
    for (j = 0; j < jobs; ++j) {
        int st = 0;
        if (wait(&st) < 0 || !WIFEXITED(st) || WEXITSTATUS(st)) failed = 1;
    }
    if (with_yaml)
        printf("%d transforms written by OpenColorIO, %d pixels, interpreter + JIT + C + "
               "GLSL + Metal: %s; %d more are known to be unsupported\n", n - skipped,
               pixels, failed ? "FAILED" : "all match", skipped);
    else printf("%d built-in transforms x 2 directions, %d pixels, interpreter + JIT + C + "
           "GLSL + Metal: %s\n", OCIO_NUM_BUILTINS, pixels, failed ? "FAILED" : "all match");
    return failed;
}
