/*
 * tocio tests - write an emitted GLSL / Metal shader as a C++ file that
 * defines `tocio_apply`, so its results can be checked without a GPU.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOC_SHADER_CPP_H_
#define TOC_SHADER_CPP_H_
#include <stdio.h>
#include <string.h>

/* '#' lines (version, includes) are dropped, and GLSL's `float[](...)`
 * constructors become C++ initializers. */
static int toc_write_shader_cpp(const char *src, const char *path) {
    static const char ctor[] = "]=float[](";
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "#include <stddef.h>\n#include \"toc_shader_shim.h\"\n");
    while (*src) {
        const char *e = strchr(src, '\n');
        size_t n = e ? (size_t)(e - src) + 1 : strlen(src);
        const char *a = strstr(src, ctor);
        const char *z = a && a < src + n ? strstr(a, ");") : NULL;
        if (*src == '#') {
            /* dropped */
        } else if (z && z < src + n) {
            const char *body = a + sizeof(ctor) - 1;
            fwrite(src, 1, (size_t)(a - src), f);
            fputs("]={", f);
            fwrite(body, 1, (size_t)(z - body), f);
            fputs("};\n", f);
        } else {
            fwrite(src, 1, n, f);
        }
        src += n;
    }
    fprintf(f, "\nextern \"C\" void tocio_apply(float *p, size_t n) {\n"
               "  for (; n; --n, p += 4) {\n"
               "    float4 v; v.rgb = float3(p[0], p[1], p[2]); v.a = p[3];\n"
               "    v = OCIOMain(v);\n"
               "    p[0] = v.rgb.r; p[1] = v.rgb.g; p[2] = v.rgb.b; p[3] = v.a;\n"
               "  }\n}\n");
    return fclose(f) == 0;
}
#endif
