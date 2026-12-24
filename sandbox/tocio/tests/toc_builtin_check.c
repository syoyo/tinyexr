/*
 * tocio tests - compare every OpenColorIO built-in transform, in both
 * directions and in every backend, with values from OpenColorIO itself.
 *
 *   toc_builtin_check <golden.tsv> [work dir] [jobs]
 *
 * The golden file comes from scripts/gen_builtin_golden.py. Each line is
 *   <fwd|inv> TAB <style> TAB <pixel> ...
 * where a pixel is six float bit patterns: RGB in, RGB out. The generated C,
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
    char style[128];
    float in[MAX_PIXELS][3], want[MAX_PIXELS][3];
} row;

static float absf(float v) { return v < 0 ? -v : v; }

static int parse_row(char *line, row *r) {
    char *p = strtok(line, "\t"), *q;
    if (!p || (strcmp(p, "fwd") && strcmp(p, "inv"))) return 0;
    r->inverse = p[0] == 'i';
    p = strtok(NULL, "\t");
    if (!p || strlen(p) >= sizeof(r->style)) return 0;
    strcpy(r->style, p);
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
    char yaml[512], src[512], so[512];
    toc_config *cfg = NULL;
    toc_op_list *l = NULL;
    toc_shader sh;
    toc_jit *jit = NULL;
    char *text = NULL;
    size_t len = 0;
    int b, rc, bad = 0;

    if (!cc || !*cc) cc = "cc";
    if (!cxx || !*cxx) cxx = "c++";
    snprintf(yaml, sizeof(yaml),
             "colorspaces:\n  - !<ColorSpace>\n    name: ref\n"
             "  - !<ColorSpace>\n    name: enc\n"
             "    to_scene_reference: !<BuiltinTransform> {style: %s}\n", r->style);
    rc = toc_config_parse(yaml, strlen(yaml), NULL, &cfg);
    if (TOC_OK(rc))
        rc = toc_processor_from_colorspaces(cfg, r->inverse ? "ref" : "enc",
                                            r->inverse ? "enc" : "ref", NULL, &l);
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
    static char line[MAX_PIXELS * 64 + 256];
    const char *dir = argc > 2 ? argv[2] : "build/builtin-check";
    int jobs = argc > 3 ? atoi(argv[3]) : 4, n = 0, i, j, failed = 0, pixels = 0;
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;

    if (!f) { fprintf(stderr, "usage: %s golden.tsv [dir] [jobs]\n", argv[0]); return 2; }
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') continue;
        if (n == 2 * OCIO_NUM_BUILTINS || !parse_row(line, &rows[n])) {
            fprintf(stderr, "bad golden row %d\n", n);
            fclose(f);
            return 2;
        }
        pixels += rows[n++].n;
    }
    fclose(f);
    for (i = 0; i < 2 * OCIO_NUM_BUILTINS; ++i)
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
    printf("%d built-in transforms x 2 directions, %d pixels, interpreter + JIT + C + "
           "GLSL + Metal: %s\n", OCIO_NUM_BUILTINS, pixels, failed ? "FAILED" : "all match");
    return failed;
}
