/*
 * tocio - file-LUT loaders: Iridas .cube (1D+3D), Sony .spi1d, .spi3d.
 *
 * Produces a LUT1D or LUT3D op whose sample array is owned by the op list.
 * Inverse file-LUTs are reported NONINVERTIBLE (pass 1 is forward-only).
 *
 * Strict Safe C: the text is a (data, len) span walked with a size_t index;
 * numbers are read with toc_scan_float / toc_scan_int.
 *
 * Reimplemented from the OpenColorIO file formats (BSD-3-Clause).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../../../src/safec.h"
#include "toc_internal.h"
#include "toc_safec.h"
#include "toc_contracts.h"
#include "toc_lutfile.h"

/* The input text and the read position p (0 <= p <= len). */
typedef struct _View lf_cur {
    const char *__counted_by(len) s;
    size_t len;
    size_t p;
} lf_cur;

static int is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Can `count` whitespace-separated numbers fit in the rest of the text?
 * (toc_values_fit over [s + p, s + len).) */
static int lf_values_fit(size_t count, const lf_cur *c) {
    return count <= (c->len - c->p) / 2 + 1;
}

static void skip_ws(lf_cur *c) {
    for (;;) {
        while (c->p < c->len && is_space(c->s[c->p])) ++c->p;
        if (c->p < c->len && c->s[c->p] == '#') {
            while (c->p < c->len && c->s[c->p] != '\n') ++c->p;
            continue;
        }
        break;
    }
}

static void skip_line(lf_cur *c) {
    while (c->p < c->len && c->s[c->p] != '\n') ++c->p;
}

/* Peek: is the next token alphabetic (a keyword) ? */
static int peek_word(lf_cur *c) {
    char ch;
    skip_ws(c);
    if (c->p >= c->len) return 0;
    ch = c->s[c->p];
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

/* Read a bare word into buf (NUL-terminated, at most bufsz-1 chars);
 * returns its length. */
static int read_word(lf_cur *c, char *__counted_by(bufsz) buf, size_t bufsz) {
    size_t n = 0;
    skip_ws(c);
    while (c->p < c->len && !is_space(c->s[c->p]) && n + 1 < bufsz) {
        char ch = c->s[c->p];
        if (ch == '#') break;
        buf[n++] = ch;
        ++c->p;
    }
    buf[n] = 0;
    return (int)n;
}

static int read_float(lf_cur *c, float *out) {
    size_t n;
    skip_ws(c);
    n = toc_scan_float(c->s + c->p, c->len - c->p, out);
    c->p += n;
    return n != 0;
}
static int read_int(lf_cur *c, long *out) {
    size_t n;
    skip_ws(c);
    n = toc_scan_int(c->s + c->p, c->len - c->p, out);
    c->p += n;
    return n != 0;
}

/* NUL-terminated word in w[0..n) equals kw (toc_strcmp(w, kw) == 0). */
static int kweq(const char *__counted_by(n) w, size_t n,
                const char *__null_terminated kw) {
    size_t i = 0;
    for (;;) {
        char k = *kw, ch = i < n ? w[i] : 0;
        if (ch != k) return 0;
        if (!k) return 1;
        ++i;
        ++kw;
    }
}

/* ---- Iridas .cube -------------------------------------------------------- */
static toc_result load_cube(toc_op_list *list, lf_cur *c) {
    toc_allocator av = list->alloc; /* allocations handed to the list */
    int dim = 0, size = 0;
    float dmin[3] = {0, 0, 0}, dmax[3] = {1, 1, 1};
    float *_Nullable arr = NULL;
    size_t want = 0, got = 0;
    toc_op *_Nullable op;
    while (c->p < c->len) {
        skip_ws(c);
        if (c->p >= c->len) break;
        if (peek_word(c)) {
            char w[32];
            read_word(c, w, sizeof(w));
            if (kweq(w, sizeof(w), "TITLE")) {
                skip_line(c);
            } else if (kweq(w, sizeof(w), "LUT_1D_SIZE") ||
                       kweq(w, sizeof(w), "LUT_3D_SIZE")) {
                long n = 0;
                size_t nwant;
                /* One size declaration only; a second would orphan arr. */
                if (arr || !read_int(c, &n) || n < 2 || n > 256)
                    goto parse_fail;
                size = (int)n;
                dim = w[4] == '1' ? 1 : 3;
                nwant = dim == 1 ? (size_t)size * 3
                                 : (size_t)size * size * size * 3;
                if (!lf_values_fit(nwant, c)) goto parse_fail;
                arr = toc_sc_alloc_f32(&av, nwant);
                if (!arr) return TOC_ERROR_OUT_OF_MEMORY;
                want = nwant;
            } else if (kweq(w, sizeof(w), "DOMAIN_MIN")) {
                read_float(c, &dmin[0]); read_float(c, &dmin[1]);
                read_float(c, &dmin[2]);
            } else if (kweq(w, sizeof(w), "DOMAIN_MAX")) {
                read_float(c, &dmax[0]); read_float(c, &dmax[1]);
                read_float(c, &dmax[2]);
            } else if (kweq(w, sizeof(w), "LUT_1D_INPUT_RANGE") ||
                       kweq(w, sizeof(w), "LUT_3D_INPUT_RANGE")) {
                read_float(c, &dmin[0]); read_float(c, &dmax[0]);
                dmin[1] = dmin[2] = dmin[0];
                dmax[1] = dmax[2] = dmax[0];
            } else {
                skip_line(c); /* skip */
            }
        } else {
            float r, g, b;
            if (!arr) goto parse_fail;
            if (!read_float(c, &r) || !read_float(c, &g) || !read_float(c, &b))
                break;
            if (got + 3 > want) goto parse_fail;
            arr[got++] = r; arr[got++] = g; arr[got++] = b;
        }
    }
    if (!arr || got != want) { toc_lutfile_free(&list->alloc, arr); return TOC_ERROR_PARSE; }
    if (!toc_lutfile_own(list, arr)) { toc_lutfile_free(&list->alloc, arr); return TOC_ERROR_OUT_OF_MEMORY; }
    if (dim == 1) {
        op = toc_lutfile_push(list, TOC_OP_LUT1D);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        op->lut1d.length = size;
        op->lut1d.channels = 3;
        toc_lutfile_set_lut1d(op, arr);
        op->lut1d.domain_min = dmin[0];
        op->lut1d.domain_max = dmax[0];
        op->lut1d.interp = TOC_INTERP_LINEAR;
    } else {
        int i;
        op = toc_lutfile_push(list, TOC_OP_LUT3D);
        if (!op) return TOC_ERROR_OUT_OF_MEMORY;
        op->lut3d.size = size;
        toc_lutfile_set_lut3d(op, arr);
        for (i = 0; i < 3; ++i) {
            op->lut3d.domain_min[i] = dmin[i];
            op->lut3d.domain_max[i] = dmax[i];
        }
        op->lut3d.interp = TOC_INTERP_TRILINEAR; /* OCIO default */
    }
    return TOC_SUCCESS;
parse_fail:
    toc_lutfile_free(&list->alloc, arr);
    return TOC_ERROR_PARSE;
}

/* ---- Sony .spi1d --------------------------------------------------------- */
static toc_result load_spi1d(toc_op_list *list, lf_cur *c) {
    float from0 = 0.0f, from1 = 1.0f;
    long length = 0, comps = 1;
    size_t want, got = 0;
    toc_op *_Nullable op;
    char w[32];
    /* header: Version <n> */
    while (peek_word(c)) {
        read_word(c, w, sizeof(w));
        if (kweq(w, sizeof(w), "Version")) {
            long v;
            read_int(c, &v);
        } else if (kweq(w, sizeof(w), "From")) {
            read_float(c, &from0);
            read_float(c, &from1);
        } else if (kweq(w, sizeof(w), "Length")) {
            read_int(c, &length);
        } else if (kweq(w, sizeof(w), "Components")) {
            read_int(c, &comps);
        } else {
            break; /* unknown header word */
        }
    }
    /* LUT1D kernels and codegens index 1- or 3-channel tables only; a
     * 2-component table would be read with stride 3 past its end. */
    if (length < 2 || length > 1 << 18 || (comps != 1 && comps != 3))
        return TOC_ERROR_PARSE;
    skip_ws(c);
    if (c->p < c->len && c->s[c->p] == '{') ++c->p;
    if ((size_t)length > SIZE_MAX / (size_t)comps) return TOC_ERROR_PARSE;
    want = (size_t)length * (size_t)comps;
    if (want > (SIZE_MAX / sizeof(float)) || !lf_values_fit(want, c))
        return TOC_ERROR_PARSE;
    toc_allocator av = list->alloc; /* the array is handed to the list */
    float *_Nullable arr = toc_sc_alloc_f32(&av, want);
    if (!arr) return TOC_ERROR_OUT_OF_MEMORY;
    while (got < want) {
        float v;
        skip_ws(c);
        if (c->p < c->len && c->s[c->p] == '}') break;
        if (!read_float(c, &v)) break;
        arr[got++] = v;
    }
    if (got != want) { toc_lutfile_free(&list->alloc, arr); return TOC_ERROR_PARSE; }
    if (!toc_lutfile_own(list, arr)) { toc_lutfile_free(&list->alloc, arr); return TOC_ERROR_OUT_OF_MEMORY; }
    op = toc_lutfile_push(list, TOC_OP_LUT1D);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->lut1d.length = (int)length;
    op->lut1d.channels = (int)comps;
    toc_lutfile_set_lut1d(op, arr);
    op->lut1d.domain_min = from0;
    op->lut1d.domain_max = from1;
    op->lut1d.interp = TOC_INTERP_LINEAR;
    return TOC_SUCCESS;
}

/* ---- Sony .spi3d --------------------------------------------------------- */
static toc_result load_spi3d(toc_op_list *list, lf_cur *c) {
    long n1, n2, n3, nin, nout;
    size_t N, want, filled = 0, i;
    toc_op *_Nullable op;
    char w[32];
    /* "SPILUT 1.0" then "3 3" then "N N N" */
    if (peek_word(c)) read_word(c, w, sizeof(w)); /* SPILUT */
    { float ver; read_float(c, &ver); }
    if (!read_int(c, &nin) || !read_int(c, &nout)) return TOC_ERROR_PARSE;
    if (!read_int(c, &n1) || !read_int(c, &n2) || !read_int(c, &n3))
        return TOC_ERROR_PARSE;
    if (n1 != n2 || n2 != n3 || n1 < 2 || n1 > 256) return TOC_ERROR_UNSUPPORTED;
    N = (size_t)n1;
    want = N * N * N * 3;
    /* each entry is three indices plus three values */
    if (!lf_values_fit(want * 2, c)) return TOC_ERROR_PARSE;
    toc_allocator av = list->alloc; /* the array is handed to the list */
    float *_Nullable arr = toc_sc_alloc_f32(&av, want);
    if (!arr) return TOC_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < want; ++i) arr[i] = 0.0f; /* unset entries read as 0 */
    while (filled < N * N * N) {
        long ir, ig, ib;
        float r, g, b;
        size_t idx;
        skip_ws(c);
        if (c->p >= c->len) break;
        if (!read_int(c, &ir) || !read_int(c, &ig) || !read_int(c, &ib))
            break;
        if (!read_float(c, &r) || !read_float(c, &g) || !read_float(c, &b))
            break;
        if (ir < 0 || (size_t)ir >= N || ig < 0 || (size_t)ig >= N || ib < 0 ||
            (size_t)ib >= N) {
            toc_lutfile_free(&list->alloc, arr);
            return TOC_ERROR_PARSE;
        }
        idx = (((size_t)ib * N + (size_t)ig) * N + (size_t)ir) * 3;
        arr[idx + 0] = r; arr[idx + 1] = g; arr[idx + 2] = b;
        ++filled;
    }
    if (filled != N * N * N) { toc_lutfile_free(&list->alloc, arr); return TOC_ERROR_PARSE; }
    if (!toc_lutfile_own(list, arr)) { toc_lutfile_free(&list->alloc, arr); return TOC_ERROR_OUT_OF_MEMORY; }
    op = toc_lutfile_push(list, TOC_OP_LUT3D);
    if (!op) return TOC_ERROR_OUT_OF_MEMORY;
    op->lut3d.size = (int)N;
    toc_lutfile_set_lut3d(op, arr);
    op->lut3d.domain_min[0] = op->lut3d.domain_min[1] =
        op->lut3d.domain_min[2] = 0.0f;
    op->lut3d.domain_max[0] = op->lut3d.domain_max[1] =
        op->lut3d.domain_max[2] = 1.0f;
    op->lut3d.interp = TOC_INTERP_TRILINEAR; /* OCIO default */
    return TOC_SUCCESS;
}

/* ---- dispatch ------------------------------------------------------------ */
static int ends_with(const char *__null_terminated s, const char *__null_terminated suf) {
    size_t ls = toc_strlen(s), lf = toc_strlen(suf), i;
    const char *ss = __null_terminated_to_indexable(s);
    const char *sf = __null_terminated_to_indexable(suf);
    if (lf > ls) return 0;
    for (i = 0; i < lf; ++i)
        if (ss[ls - lf + i] != sf[i]) return 0;
    return 1;
}

/* Index of the first byte > 0x20 in data[0..len) (len if none). */
static size_t lf_skip_ctl(const char *__counted_by(len) data, size_t len) {
    size_t p = 0;
    while (p < len && (unsigned char)data[p] <= 0x20) ++p;
    return p;
}

/* data[p..p+n) equals the n-byte literal lit (caller checked p + n <= len). */
static int lf_match(const char *__counted_by(len) data, size_t len, size_t p,
                    const char *__counted_by(n) lit, size_t n) {
    size_t i;
    if (p > len || n > len - p) return 0;
    for (i = 0; i < n; ++i)
        if (data[p + i] != lit[i]) return 0;
    return 1;
}

static toc_result lutfile_load_r(toc_op_list *list,
                                 const char *_Nullable __null_terminated name,
                                 const char *__counted_by(len) data, size_t len,
                                 toc_clf_reader _Nullable reader, void *_Nullable user,
                                 int depth) {
    lf_cur c = {data, len, 0};
    if (name && (ends_with(name, ".cube") || ends_with(name, ".CUBE")))
        return load_cube(list, &c);
    if (name && ends_with(name, ".spi1d")) return load_spi1d(list, &c);
    if (name && ends_with(name, ".spi3d")) return load_spi3d(list, &c);
    if (name && (ends_with(name, ".clf") || ends_with(name, ".CLF")))
        return toc_clf_load_r(list, data, len, reader, user, depth);
    if (name && (ends_with(name, ".csp") || ends_with(name, ".CSP")))
        return toc_csp_load(list, data, len);
    /* sniff by content */
    {
        lf_cur s = {data, len, 0};
        char w[32];
        skip_ws(&s);
        if (peek_word(&s)) {
            read_word(&s, w, sizeof(w));
            if (kweq(w, sizeof(w), "SPILUT")) return load_spi3d(list, &c);
            if (kweq(w, sizeof(w), "Version")) return load_spi1d(list, &c);
        }
    }
    /* sniff for CSP: "CSPLUTV100" header */
    if (len > 9) {
        size_t p = lf_skip_ctl(data, len);
        if (len - p > 9 && lf_match(data, len, p, "CSPLUT", 6))
            return toc_csp_load(list, data, len);
    }
    /* sniff for CLF: look for <?xml or <ProcessList */
    if (len > 12) {
        size_t p = lf_skip_ctl(data, len);
        if (len - p > 12) {
            if ((data[p] == '<' && data[p + 1] == '?') ||
                (data[p] == '<' && lf_match(data, len, p + 1, "ProcessList", 11)))
                return toc_clf_load_r(list, data, len, reader, user, depth);
        }
    }
    return load_cube(list, &c);
}

toc_result toc_load_lutfile_r(toc_op_list *list, const char *_Nullable __null_terminated name _Noescape,
                              const char *_Nullable __counted_by_or_null(len) data,
                              size_t len, int invert, toc_clf_reader _Nullable reader,
                              void *_Nullable user, int depth) {
    if (invert) return TOC_ERROR_NONINVERTIBLE; /* pass 1: forward only */
    if (!data) return lutfile_load_r(list, name, "", 0, reader, user, depth);
    return lutfile_load_r(list, name, data, len, reader, user, depth);
}

toc_result toc_load_lutfile(toc_op_list *list, const char *_Nullable __null_terminated name _Noescape,
                            const char *_Nullable __counted_by_or_null(len) data,
                            size_t len, int invert) {
    return toc_load_lutfile_r(list, name, data, len, invert, NULL, NULL, 0);
}
