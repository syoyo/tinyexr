/*
 * TinyEXR v3 - spectral image support (JCGT 2021 "An OpenEXR Layout for
 * Spectral Images"; afichet/spectral-exr).
 *
 * Spectral data is stored as ordinary EXR channels named by wavelength
 * (S{n}.{wl}nm emissive Stokes, T.{wl}nm reflective; comma decimal separator,
 * "nm" suffix), marked by a "spectralLayoutVersion" header attribute. This
 * module provides the channel-name parsing/formatting helpers and a high-level
 * wavelength-cube (exr_spectral_image) with load/save.
 *
 * The core uses caller-owned memory and readers. File paths are handled by
 * exr_stdio.c. Wavelength formatting and parsing are locale-independent.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "safec.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"
#include "exr_safec_part.h"

/* Upper bound on distinct wavelengths gathered in a single query (real spectral
 * images carry tens to a few hundred). */
#define EXR_SPECTRAL_MAX_WL 4096
/* Largest wavelength (nm) accepted from a channel name. */
#define EXR_SPECTRAL_MAX_NM 1.0e7f

/* ------------------------------------------------ audited Safe C boundary */
/* The public structs (exr_header, exr_part, exr_image, exr_spectral_image)
 * and the reader/attribute API live in the not-yet-ported legacy headers.
 * Each helper below only attaches the documented element count to a struct
 * pointer, or forwards to one legacy function. None keeps a pointer.
 * Channel and plane views come from exr_safec_part.h. */

/* Zero the legacy structs (their pointer fields become NULL). */
__unsafe static void spec_image_clear(exr_spectral_image *img) {
    *img = (exr_spectral_image){0};
}

/* img->stokes[s] holds n floats (num_wavelengths * width * height). */
__unsafe static float *_Nullable __bidi_indexable
spec_stokes(const exr_spectral_image *img, int32_t s, size_t n) {
    (void)n; /* bound only under Safe C */
    float *p = img->stokes[s];
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0); }
}
/* img->wavelengths holds n floats. */
__unsafe static float *_Nullable __bidi_indexable
spec_wavelengths(const exr_spectral_image *img, size_t n) {
    (void)n; /* bound only under Safe C */
    float *p = img->wavelengths;
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0); }
}
/* Owned float scratch of n elements (allocator storage is suitably aligned). */
__unsafe static float *_Owned _Nullable __counted_by(n)
spec_alloc_f32(const exr_allocator *a, size_t n) {
    float *p = (float *)exr_malloc(a, n * sizeof(float));
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, p ? n * sizeof(float) : 0); }
}

/* Caller-supplied output arrays of n floats (documented API contract). */
__unsafe static float *__bidi_indexable spec_out_floats(float *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(float *, p, n * sizeof(float)); }
}
__unsafe static const float *__bidi_indexable spec_in_floats(const float *p, size_t n) {
    (void)n; /* bound only under Safe C */
    __unsafe { return __unsafe_forge_bidi_indexable(const float *, p, n * sizeof(float)); }
}

/* Allocate the spectral image's owned arrays into the legacy struct. */
__unsafe static exr_result spec_alloc_wavelengths(const exr_allocator *a,
                                                  exr_spectral_image *img) {
    img->wavelengths = (float *)exr_malloc(a, EXR_SPECTRAL_MAX_WL * sizeof(float));
    return img->wavelengths ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
__unsafe static exr_result spec_alloc_stokes(const exr_allocator *a,
                                             exr_spectral_image *img, int32_t s,
                                             size_t bytes) {
    img->stokes[s] = (float *)exr_calloc(a, bytes ? bytes : 1, 1);
    return img->stokes[s] ? EXR_SUCCESS : EXR_ERROR_OUT_OF_MEMORY;
}
__unsafe static void spec_image_release(exr_spectral_image *img) {
    int s;
    exr_free(&img->alloc, img->wavelengths);
    for (s = 0; s < 4; ++s) exr_free(&img->alloc, img->stokes[s]);
}

/* One-part flat image skeleton for spectral_setup; exr_image_free releases
 * whatever was allocated. */
__unsafe static exr_result spec_image_alloc(const exr_allocator *a, exr_image *img,
                                            int32_t nch) {
    exr_part *part;
    img->parts = (exr_part *)exr_calloc(a, 1, sizeof(exr_part));
    if (!img->parts) return EXR_ERROR_OUT_OF_MEMORY;
    img->num_parts = 1;
    part = &img->parts[0];
    part->header.channels =
        (exr_channel *)exr_calloc(a, (size_t)nch, sizeof(exr_channel));
    part->header.num_channels = nch;
    part->images = (void **)exr_calloc(a, (size_t)nch, sizeof(void *));
    if (!part->header.channels || !part->images) return EXR_ERROR_OUT_OF_MEMORY;
    return EXR_SUCCESS;
}
__unsafe static exr_part *spec_image_part0(exr_image *img) { return &img->parts[0]; }
__unsafe static float *_Nullable __bidi_indexable
spec_alloc_plane(const exr_allocator *a, exr_part *part, int32_t c, size_t n) {
    float *__single plane = (float *)exr_malloc(a, n ? n * sizeof(float) : 1);
    exr_sc_part_set_image(part, c, plane);
    __unsafe { return __unsafe_forge_bidi_indexable(float *, plane, plane ? n * sizeof(float) : 0); }
}
__unsafe static void spec_image_free(exr_image *img) { exr_image_free(img); }

/* Legacy attribute API (exr_attr.c / exr_header). */
__unsafe static int spec_has_attribute(const exr_header *h, const char *name) {
    exr_attribute a;
    return exr_header_find_attribute(h, name, &a) == EXR_SUCCESS;
}
__unsafe static exr_result spec_get_string(const exr_header *h, const char *name,
                                           char *__counted_by(n) buf, size_t n) {
    return exr_header_get_string_attribute(h, name, buf, n, NULL);
}
__unsafe static exr_result spec_set_string(const exr_allocator *_Nullable a,
                                           exr_header *h, const char *name,
                                           const char *value) {
    return exr_header_set_string_attribute(a, h, name, value);
}

/* Legacy reader API (exr_reader.c). */
__unsafe static exr_reader *_Owned _Nullable
spec_open_memory(const void *_Nullable data, size_t size,
                 const exr_allocator *_Nullable alloc, exr_result *rc) {
    exr_reader *__single r = NULL;
    *rc = exr_reader_open_memory(data, size, alloc, &r);
    return *rc == EXR_SUCCESS ? r : NULL;
}
__unsafe static void spec_close(exr_reader *_Owned r) { exr_reader_close(r); }
__unsafe static exr_result spec_parse_header(exr_reader *r) { return exr_reader_parse_header(r); }
__unsafe static int32_t spec_num_parts(const exr_reader *r) { return exr_reader_num_parts(r); }
__unsafe static const exr_header *spec_part_header(const exr_reader *r, int32_t i) {
    return exr_reader_part_header(r, i);
}
__unsafe static exr_result spec_read_part(exr_reader *r, int32_t part, exr_part *out) {
    return exr_reader_read_part(r, part, out);
}
__unsafe static uint64_t spec_image_limit(const exr_reader *r) { return exr_reader_image_limit(r); }
static const exr_allocator *spec_reader_alloc(const exr_reader *r) { return &r->alloc; }
/* Fourier-coefficient parts (exr_spectral_fourier.c). */
__unsafe static int spec_is_fourier(const exr_header *h) { return exr_is_spectral_fourier(h); }
__unsafe static exr_result spec_fourier_fill(const exr_allocator *a, const exr_part *part,
                                             uint64_t limit, exr_spectral_image *out) {
    return exr_spectral_fourier_fill(a, part, limit, out);
}

/* ---------------------------------------------------------------- low level */

/* Byte i of a bounded name, or NUL past its end. */
static char name_at(const char *__counted_by(len) s, size_t len, size_t i) {
    return i < len ? s[i] : '\0';
}

/* Length of the NUL-terminated name inside a cap-byte buffer. */
static size_t name_len(const char *__counted_by(cap) s, size_t cap) {
    size_t n = 0;
    while (n < cap && s[n]) ++n;
    return n;
}

/* Locale-independent wavelength parser for the spectral-EXR layout
 * (afichet/spectral-exr, JCGT 2021): integer digits, then optionally ',' and
 * fractional digits, starting at *pos. No sign, no '.' separator, no exponent.
 * Leaves the index of the first unconsumed byte in *pos. */
static float parse_decimal(const char *__counted_by(len) s, size_t len,
                           size_t *pos, int *digits) {
    float val = 0.0f;
    int nd = 0;
    size_t i = *pos;
    while (name_at(s, len, i) >= '0' && name_at(s, len, i) <= '9') {
        if (val < 1e30f) val = val * 10.0f + (float)(name_at(s, len, i) - '0');
        nd++;
        i++;
    }
    if (name_at(s, len, i) == ',') {
        float scale = 0.1f;
        i++;
        while (name_at(s, len, i) >= '0' && name_at(s, len, i) <= '9') {
            val += (float)(name_at(s, len, i) - '0') * scale;
            scale *= 0.1f;
            nd++;
            i++;
        }
    }
    *pos = i;
    *digits = nd;
    return val;
}

/* Append the decimal digits of an unsigned value; returns the count written. */
static size_t u_to_str(unsigned v, char *__counted_by(cap) out, size_t cap) {
    char tmp[12];
    size_t n = 0, i;
    if (v == 0) {
        out[0] = '0';
        return 1;
    }
    while (v) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    (void)cap; /* bound only under Safe C */
    for (i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    return n;
}

static float name_wavelength(const char *__counted_by(len) s, size_t len) {
    size_t pos;
    float wl;
    int digits;
    if (name_at(s, len, 0) == 'S' && name_at(s, len, 1) >= '0' &&
        name_at(s, len, 1) <= '3' && name_at(s, len, 2) == '.')
        pos = 3;
    else if (name_at(s, len, 0) == 'T' && name_at(s, len, 1) == '.')
        pos = 2;
    else
        return -1.0f;
    wl = parse_decimal(s, len, &pos, &digits);
    /* "nm" must end the name (the layout's regex is anchored). */
    if (name_at(s, len, pos) != 'n' || name_at(s, len, pos + 1) != 'm' ||
        pos + 2 != len)
        return -1.0f;
    /* Reject names without digits and implausible magnitudes so hostile
     * names never yield infinities or NaN wavelengths. */
    if (!digits || !(wl >= 0.0f && wl <= EXR_SPECTRAL_MAX_NM)) return -1.0f;
    return wl;
}

static int name_stokes(const char *__counted_by(len) s, size_t len) {
    if (name_at(s, len, 0) == 'S' && name_at(s, len, 1) >= '0' &&
        name_at(s, len, 1) <= '3' && name_at(s, len, 2) == '.')
        return name_at(s, len, 1) - '0';
    return -1;
}

static float channel_wavelength(const exr_channel *ch) {
    return name_wavelength(ch->name, name_len(ch->name, sizeof(ch->name)));
}
static int channel_stokes(const exr_channel *ch) {
    return name_stokes(ch->name, name_len(ch->name, sizeof(ch->name)));
}

float exr_spectral_channel_wavelength(const char *_Nullable channel_name) {
    if (!channel_name) return -1.0f;
    {
        size_t len = exr_strlen(channel_name);
        const char *s = __null_terminated_to_indexable(channel_name);
        return name_wavelength(s, len);
    }
}

int exr_spectral_channel_stokes(const char *_Nullable channel_name) {
    if (!channel_name) return -1;
    {
        size_t len = exr_strlen(channel_name);
        const char *s = __null_terminated_to_indexable(channel_name);
        return name_stokes(s, len);
    }
}

int exr_is_spectral_channel(const char *_Nullable channel_name) {
    return exr_spectral_channel_wavelength(channel_name) >= 0.0f ? 1 : 0;
}

void exr_spectral_channel_name(char *_Nullable __counted_by(buf_size) buf,
                               size_t buf_size, exr_spectrum_type type,
                               int stokes, float wavelength_nm) {
    char tmp[64];
    size_t n = 0, fn, pad, i;
    char fb[12];
    int whole, frac;
    if (!buf || buf_size < 2) return;

    if (type == EXR_SPECTRUM_REFLECTIVE) {
        tmp[n++] = 'T';
        tmp[n++] = '.';
    } else {
        if (stokes < 0) stokes = 0;
        if (stokes > 3) stokes = 3;
        tmp[n++] = 'S';
        tmp[n++] = (char)('0' + stokes);
        tmp[n++] = '.';
    }

    whole = (int)wavelength_nm;
    if (whole < 0) whole = 0;
    frac = (int)((wavelength_nm - (float)whole) * 1000000.0f + 0.5f);
    if (frac >= 1000000) { /* rounding carry */
        whole++;
        frac -= 1000000;
    }
    if (frac < 0) frac = 0;

    n += u_to_str((unsigned)whole, tmp + n, sizeof(tmp) - n);
    tmp[n++] = ',';
    fn = u_to_str((unsigned)frac, fb, sizeof(fb));
    for (pad = fn; pad < 6; ++pad) tmp[n++] = '0';
    for (i = 0; i < fn; ++i) tmp[n++] = fb[i];
    tmp[n++] = 'n';
    tmp[n++] = 'm';
    tmp[n] = '\0';

    if (n + 1 > buf_size) n = buf_size - 1;
    memcpy(buf, tmp, n);
    buf[n] = '\0';
}

/* ------------------------------------------------------------- header probes */

int exr_is_spectral(const exr_header *_Nullable hdr) {
    if (!hdr) return 0;
    return spec_has_attribute(hdr, "spectralLayoutVersion");
}

exr_spectrum_type exr_spectrum_type_of(const exr_header *_Nullable hdr) {
    int has_reflective = 0, has_emissive = 0, has_stokes = 0;
    size_t c, nc;
    if (!hdr) return EXR_SPECTRUM_NONE;
    nc = exr_sc_num_channels(hdr);
    {
        const exr_channel *chans = exr_sc_channels(hdr, nc);
        for (c = 0; c < nc; ++c) {
            const char *name = chans[c].name;
            size_t len = name_len(name, sizeof(chans[c].name));
            if (name_at(name, len, 0) == 'T' && name_at(name, len, 1) == '.') {
                has_reflective = 1;
            } else if (name_stokes(name, len) >= 0) {
                has_emissive = 1;
                if (name_at(name, len, 1) != '0') has_stokes = 1;
            }
        }
    }
    if (has_reflective) return EXR_SPECTRUM_REFLECTIVE;
    if (has_stokes) return EXR_SPECTRUM_POLARISED;
    if (has_emissive) return EXR_SPECTRUM_EMISSIVE;
    return EXR_SPECTRUM_NONE;
}

/* Gather distinct wavelengths into `sorted` (ascending, deduped within
 * 0.01 nm), bounded by EXR_SPECTRAL_MAX_WL. Returns the unique count. */
static int32_t gather_wavelengths(const exr_header *hdr,
                                  float *__counted_by(EXR_SPECTRAL_MAX_WL) sorted) {
    int32_t k = 0, i, j;
    size_t c, nc = exr_sc_num_channels(hdr);
    const exr_channel *chans = exr_sc_channels(hdr, nc);
    for (c = 0; c < nc; ++c) {
        float wl = channel_wavelength(&chans[c]);
        if (wl < 0.0f) continue;
        /* insertion into the sorted unique list */
        i = 0;
        while (i < k && sorted[i] < wl - 0.01f) ++i;
        if (i < k && sorted[i] <= wl + 0.01f) continue; /* duplicate */
        if (k >= EXR_SPECTRAL_MAX_WL) continue;          /* bounded */
        for (j = k; j > i; --j) sorted[j] = sorted[j - 1];
        sorted[i] = wl;
        ++k;
    }
    return k;
}

int32_t exr_spectral_wavelengths(const exr_header *_Nullable hdr,
                                 float *_Nullable out, int32_t max) {
    /* Gather into a private heap scratch so the dedupe/sort is never limited
     * by the caller's `max`, then copy what fits. The scratch is per call, so
     * concurrent queries are safe. Returns 0 if the scratch cannot be had. */
    const exr_allocator *_Nullable a = exr_sc_default_allocator();
    int32_t k, i, n;
    if (!hdr || !a) return 0;
    if (out && max < 0) return 0;
    float *_Owned _Nullable scratch = spec_alloc_f32(a, EXR_SPECTRAL_MAX_WL);
    if (!scratch) return 0;
    {
        k = gather_wavelengths(hdr, scratch);
        if (out) {
            float *dst;
            n = (k < max) ? k : max;
            dst = spec_out_floats(out, (size_t)n);
            for (i = 0; i < n; ++i) dst[i] = scratch[i];
        }
    }
    exr_safec_free(a, scratch);
    return k;
}

exr_result exr_spectral_units(const exr_header *hdr,
                              char *__counted_by(buf_size) buf, size_t buf_size) {
    if (spec_get_string(hdr, "emissiveUnits", buf, buf_size) == EXR_SUCCESS)
        return EXR_SUCCESS;
    /* Legacy: tinyexr 3.5.0 and earlier wrote reflective units to "ROOT/units". */
    return spec_get_string(hdr, "ROOT/units", buf, buf_size);
}

exr_result exr_spectral_set_attributes(const exr_allocator *_Nullable alloc,
                                       exr_header *_Nullable hdr,
                                       exr_spectrum_type type,
                                       const char *_Nullable units) {
    exr_result rc;
    if (!hdr) return EXR_ERROR_INVALID_ARGUMENT;
    rc = spec_set_string(alloc, hdr, "spectralLayoutVersion",
                         EXR_SPECTRAL_LAYOUT_VERSION);
    if (!EXR_OK(rc)) return rc;
    /* The layout defines units only for emissive data ("emissiveUnits");
     * reflectance is dimensionless, so reflective images carry none. */
    if (type != EXR_SPECTRUM_REFLECTIVE && units && units[0]) {
        rc = spec_set_string(alloc, hdr, "emissiveUnits", units);
        if (!EXR_OK(rc)) return rc;
    }
    if (type == EXR_SPECTRUM_POLARISED) {
        rc = spec_set_string(alloc, hdr, "polarisationHandedness", "left");
        if (!EXR_OK(rc)) return rc;
    }
    return EXR_SUCCESS;
}

/* ------------------------------------------------------------- image load */

void exr_spectral_image_free(exr_spectral_image *_Nullable img) {
    if (!img) return;
    spec_image_release(img);
    spec_image_clear(img);
}

static size_t pixel_bytes(exr_pixel_type pt) { return pt == EXR_PIXEL_HALF ? 2u : 4u; }

/* Read one planar sample as float (any pixel type). */
static float grid_sample(const uint8_t *__counted_by(bytes) src, size_t bytes,
                         exr_pixel_type pt, size_t idx) {
    (void)bytes; /* bound only under Safe C */
    switch (pt) {
    case EXR_PIXEL_HALF: {
        float f;
        exr_sc_half_to_float(&f, src + 2u * idx, 1);
        return f;
    }
    case EXR_PIXEL_FLOAT: {
        float f;
        memcpy(&f, src + 4u * idx, 4);
        return f;
    }
    case EXR_PIXEL_UINT: {
        uint32_t u;
        memcpy(&u, src + 4u * idx, 4);
        return (float)u;
    }
    }
    return 0.0f;
}

/* Fill one selected flat spectral part. out is zeroed with its allocator set. */
static exr_result spectral_fill(const exr_allocator *a, const exr_part *part,
                                uint64_t limit, exr_spectral_image *out) {
    const exr_header *h;
    exr_spectrum_type type;
    int32_t nwl, w, hgt, nstokes, s;
    size_t npix, cube_bytes, total, c, nc;
    exr_result rc;

    if (part->is_deep || !exr_sc_part_has_images(part)) return EXR_ERROR_UNSUPPORTED;
    h = &part->header;
    if (!exr_is_spectral(h)) {
        if (spec_is_fourier(h)) return spec_fourier_fill(a, part, limit, out);
        return EXR_ERROR_UNSUPPORTED;
    }
    type = exr_spectrum_type_of(h);
    if (type == EXR_SPECTRUM_NONE) return EXR_ERROR_UNSUPPORTED;

    /* Sized for the bound so the gather needs no shared scratch. */
    rc = spec_alloc_wavelengths(a, out);
    if (!EXR_OK(rc)) return rc;
    float *_Nullable wls = spec_wavelengths(out, EXR_SPECTRAL_MAX_WL);
    if (!wls) return EXR_ERROR_OUT_OF_MEMORY;
    nwl = gather_wavelengths(h, wls);
    if (nwl <= 0) return EXR_ERROR_UNSUPPORTED;

    /* The spectral cube is expanded to full resolution (subsampled channels
     * are point-expanded) and polarised images get four of them, so the
     * output can far exceed the decoded part. Charge it against the image
     * limit before allocating. */
    w = part->width;
    hgt = part->height;
    nstokes = (type == EXR_SPECTRUM_POLARISED) ? 4 : 1;
    if (w <= 0 || hgt <= 0 ||
        exr_sc_mul_ovf((size_t)w, (size_t)hgt, &npix) ||
        exr_sc_mul_ovf(npix, (size_t)nwl, &cube_bytes) ||
        exr_sc_mul_ovf(cube_bytes, sizeof(float), &cube_bytes) ||
        exr_sc_mul_ovf(cube_bytes, (size_t)nstokes, &total) ||
        exr_sc_add_ovf(total, EXR_SPECTRAL_MAX_WL * sizeof(float), &total) ||
        (limit && (uint64_t)total > limit))
        return EXR_ERROR_LIMIT_EXCEEDED;

    out->width = w;
    out->height = hgt;
    out->type = type;
    out->num_wavelengths = nwl;

    for (s = 0; s < nstokes; ++s) {
        rc = spec_alloc_stokes(a, out, s, cube_bytes);
        if (!EXR_OK(rc)) return rc;
    }

    nc = exr_sc_num_channels(h);
    const exr_channel *chans = exr_sc_channels(h, nc);
    for (c = 0; c < nc; ++c) {
        const exr_channel *chn = &chans[c];
        float wl = channel_wavelength(chn);
        int st, wi = -1, k;
        if (wl < 0.0f) continue;
        st = channel_stokes(chn);
        if (st < 0) st = 0;          /* T. (reflective) */
        if (st >= nstokes) continue; /* S1..S3 on a non-polarised file */
        for (k = 0; k < nwl; ++k) {
            float d = wls[k] - wl;
            if (d < 0.0f) d = -d;
            if (d < 0.01f) {
                wi = k;
                break;
            }
        }
        if (wi < 0) continue;
        float *_Nullable cube = spec_stokes(out, st, cube_bytes / sizeof(float));
        if (!cube) continue;
        float *dst = cube + (size_t)wi * npix;
        {
            int xs = chn->x_sampling, ys = chn->y_sampling;
            exr_pixel_type pt = chn->pixel_type;
            if (xs <= 1 && ys <= 1) {
                /* Full resolution: a direct convert/copy. */
                size_t bytes = npix * pixel_bytes(pt);
                const uint8_t *_Nullable src = exr_sc_part_plane(part, (int32_t)c, bytes);
                if (!src) continue;
                switch (pt) {
                case EXR_PIXEL_HALF:
                    exr_sc_half_to_float(dst, src, npix);
                    break;
                case EXR_PIXEL_FLOAT:
                    memcpy(dst, src, npix * sizeof(float));
                    break;
                case EXR_PIXEL_UINT: {
                    size_t i;
                    for (i = 0; i < npix; ++i) {
                        uint32_t u;
                        memcpy(&u, src + 4u * i, 4);
                        dst[i] = (float)u;
                    }
                    break;
                }
                }
            } else {
                /* Subsampled: point-expand the stored cw*chh grid to full res. */
                int minx = h->data_window.min_x, miny = h->data_window.min_y;
                int maxx = h->data_window.max_x, maxy = h->data_window.max_y;
                int cw = exr_num_samples(minx, maxx, xs <= 0 ? 1 : xs);
                int ch_ = exr_num_samples(miny, maxy, ys <= 0 ? 1 : ys);
                int yy, xx;
                size_t bytes;
                if (cw <= 0 || ch_ <= 0) continue;
                bytes = (size_t)cw * (size_t)ch_ * pixel_bytes(pt);
                const uint8_t *_Nullable src = exr_sc_part_plane(part, (int32_t)c, bytes);
                if (!src) continue;
                for (yy = 0; yy < hgt; ++yy) {
                    int gy = exr_num_samples(miny, miny + yy, ys <= 0 ? 1 : ys) - 1;
                    if (gy < 0) gy = 0;
                    if (gy >= ch_) gy = ch_ - 1;
                    for (xx = 0; xx < w; ++xx) {
                        int gx = exr_num_samples(minx, minx + xx, xs <= 0 ? 1 : xs) - 1;
                        if (gx < 0) gx = 0;
                        if (gx >= cw) gx = cw - 1;
                        dst[(size_t)yy * w + xx] =
                            grid_sample(src, bytes, pt, (size_t)gy * cw + gx);
                    }
                }
            }
        }
    }

    exr_spectral_units(h, out->units, sizeof(out->units));
    spec_get_string(h, "polarisationHandedness", out->handedness,
                    sizeof(out->handedness));
    return EXR_SUCCESS;
}

/* Negative part selects the first supported spectral part. Decode only the
 * selected part so unrelated multipart pixel payloads need not be read. */
exr_result exr_spectral_read_part(exr_reader *_Nullable r, int32_t part,
                                  exr_spectral_image *_Nullable out) {
    exr_part native = {0};
    exr_result rc;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    spec_image_clear(out);
    if (!r) return EXR_ERROR_INVALID_ARGUMENT;
    rc = spec_parse_header(r);
    if (rc != EXR_SUCCESS) return rc;
    if (part == -1) {
        int32_t i;
        for (i = 0; i < spec_num_parts(r); ++i) {
            const exr_header *h = spec_part_header(r, i);
            if ((h->part_type == EXR_PART_SCANLINE || h->part_type == EXR_PART_TILED) &&
                (exr_is_spectral(h) || spec_is_fourier(h))) { part = i; break; }
        }
        if (part == -1) return EXR_ERROR_UNSUPPORTED;
    }
    if (part < 0 || part >= spec_num_parts(r)) return EXR_ERROR_INVALID_ARGUMENT;
    {
        const exr_header *h = spec_part_header(r, part);
        if ((h->part_type != EXR_PART_SCANLINE && h->part_type != EXR_PART_TILED) ||
            (!exr_is_spectral(h) && !spec_is_fourier(h)))
            return EXR_ERROR_UNSUPPORTED;
    }
    rc = spec_read_part(r, part, &native);
    const exr_allocator *a = spec_reader_alloc(r);
    if (rc == EXR_SUCCESS) {
        out->alloc = *a;
        rc = spectral_fill(a, &native, spec_image_limit(r), out);
        if (rc != EXR_SUCCESS) exr_spectral_image_free(out);
    }
    exr_sc_part_free(a, &native);
    return rc;
}

exr_result exr_spectral_load_part_from_memory(const void *_Nullable data, size_t size,
                                              int32_t part,
                                              const exr_allocator *_Nullable alloc,
                                              exr_spectral_image *_Nullable out) {
    exr_result rc;
    if (!out) return EXR_ERROR_INVALID_ARGUMENT;
    spec_image_clear(out);
    exr_reader *_Owned _Nullable r = spec_open_memory(data, size, alloc, &rc);
    if (!r) return rc;
    rc = exr_spectral_read_part(r, part, out);
    spec_close(r);
    return rc;
}

exr_result exr_spectral_load_from_memory(const void *_Nullable data, size_t size,
                                         const exr_allocator *_Nullable alloc,
                                         exr_spectral_image *_Nullable out) {
    return exr_spectral_load_part_from_memory(data, size, -1, alloc, out);
}

/* ------------------------------------------------------------- accessors */

/* Element count of one Stokes cube; 0 if the image claims an impossible size. */
static size_t cube_count(const exr_spectral_image *img, size_t *npix) {
    size_t n;
    if (img->width <= 0 || img->height <= 0 || img->num_wavelengths <= 0 ||
        exr_sc_mul_ovf((size_t)img->width, (size_t)img->height, npix) ||
        exr_sc_mul_ovf(*npix, (size_t)img->num_wavelengths, &n))
        return 0;
    return n;
}

float exr_spectral_sample(const exr_spectral_image *_Nullable img, int32_t s,
                          int32_t wavelength_index, int32_t x, int32_t y) {
    size_t npix = 0, n;
    if (!img || s < 0 || s > 3) return 0.0f;
    if (wavelength_index < 0 || wavelength_index >= img->num_wavelengths ||
        x < 0 || x >= img->width || y < 0 || y >= img->height)
        return 0.0f;
    n = cube_count(img, &npix);
    float *_Nullable cube = spec_stokes(img, s, n);
    if (!cube) return 0.0f;
    return cube[(size_t)wavelength_index * npix +
                (size_t)y * (size_t)img->width + (size_t)x];
}

int32_t exr_spectral_pixel(const exr_spectral_image *_Nullable img, int32_t s,
                           int32_t x, int32_t y, float *_Nullable out_spectrum) {
    size_t npix = 0, base, n;
    int32_t wi;
    if (!img || !out_spectrum || s < 0 || s > 3) return 0;
    if (x < 0 || x >= img->width || y < 0 || y >= img->height) return 0;
    n = cube_count(img, &npix);
    float *_Nullable cube = spec_stokes(img, s, n);
    if (!cube) return 0;
    float *outv = spec_out_floats(out_spectrum, (size_t)img->num_wavelengths);
    base = (size_t)y * (size_t)img->width + (size_t)x;
    for (wi = 0; wi < img->num_wavelengths; ++wi)
        outv[wi] = cube[(size_t)wi * npix + base];
    return img->num_wavelengths;
}

const float *_Nullable exr_spectral_wavelength_array(const exr_spectral_image *_Nullable img,
                                                     int32_t *_Nullable out_count) {
    if (!img) {
        if (out_count) *out_count = 0;
        return NULL;
    }
    if (out_count) *out_count = img->num_wavelengths;
    return spec_wavelengths(img, img->num_wavelengths > 0 ? (size_t)img->num_wavelengths : 0);
}

/* ------------------------------------------------------------- image save */

static exr_result spectral_setup(const exr_allocator *_Nullable a0,
                                 exr_spectrum_type type, int32_t width,
                                 int32_t height, int32_t num_wavelengths,
                                 const float *_Nullable wavelengths_in,
                                 const float *_Nullable samples_in,
                                 const char *_Nullable units,
                                 exr_image *_Nullable out_img) {
    const exr_allocator *_Nullable a = a0 ? a0 : exr_sc_default_allocator();
    exr_image img = {0};
    exr_part *part;
    exr_header *h;
    int32_t c;
    size_t npix, total;
    exr_result rc;

    if (!out_img || width <= 0 || height <= 0 || num_wavelengths <= 0 ||
        !wavelengths_in || !samples_in)
        return EXR_ERROR_INVALID_ARGUMENT;
    if (!a) return EXR_ERROR_INVALID_ARGUMENT;
    npix = (size_t)width * (size_t)height;
    if (exr_sc_mul_ovf(npix, (size_t)num_wavelengths, &total))
        return EXR_ERROR_INVALID_ARGUMENT;
    /* Caller contract: num_wavelengths wavelengths, then that many planes. */
    const float *wavelengths = spec_in_floats(wavelengths_in, (size_t)num_wavelengths);
    const float *samples = spec_in_floats(samples_in, total);

    img.alloc = *a;
    rc = spec_image_alloc(a, &img, num_wavelengths);
    if (!EXR_OK(rc)) {
        spec_image_free(&img);
        return rc;
    }

    part = spec_image_part0(&img);
    h = &part->header;
    h->part_type = EXR_PART_SCANLINE;
    h->compression = EXR_COMPRESSION_ZIP; /* overridden by save's comp arg */
    h->line_order = EXR_LINEORDER_INCREASING_Y;
    h->data_window.min_x = 0;
    h->data_window.min_y = 0;
    h->data_window.max_x = width - 1;
    h->data_window.max_y = height - 1;
    h->display_window = h->data_window;
    h->pixel_aspect_ratio = 1.0f;
    h->screen_window_width = 1.0f;
    part->width = width;
    part->height = height;

    exr_channel *chans = exr_sc_channels_mut(h, (size_t)num_wavelengths);
    for (c = 0; c < num_wavelengths; ++c) {
        exr_channel *ch = &chans[c];
        exr_spectral_channel_name(ch->name, sizeof(ch->name), type, 0,
                                  wavelengths[c]);
        ch->pixel_type = EXR_PIXEL_FLOAT;
        ch->x_sampling = 1;
        ch->y_sampling = 1;
        ch->p_linear = 0;
        float *_Nullable plane = spec_alloc_plane(a, part, c, npix);
        if (!plane) {
            spec_image_free(&img);
            return EXR_ERROR_OUT_OF_MEMORY;
        }
        memcpy(plane, samples + (size_t)c * npix, npix * sizeof(float));
    }

    rc = exr_spectral_set_attributes(a, h, type, units);
    if (!EXR_OK(rc)) {
        spec_image_free(&img);
        return rc;
    }

    *out_img = img;
    return EXR_SUCCESS;
}

exr_result exr_spectral_setup_emissive(const exr_allocator *_Nullable alloc,
                                       int32_t width, int32_t height,
                                       int32_t num_wavelengths,
                                       const float *_Nullable wavelengths,
                                       const float *_Nullable samples,
                                       const char *_Nullable units,
                                       exr_image *_Nullable out_img) {
    return spectral_setup(alloc, EXR_SPECTRUM_EMISSIVE, width, height,
                          num_wavelengths, wavelengths, samples, units, out_img);
}

exr_result exr_spectral_setup_reflective(const exr_allocator *_Nullable alloc,
                                         int32_t width, int32_t height,
                                         int32_t num_wavelengths,
                                         const float *_Nullable wavelengths,
                                         const float *_Nullable samples,
                                         const char *_Nullable units,
                                         exr_image *_Nullable out_img) {
    return spectral_setup(alloc, EXR_SPECTRUM_REFLECTIVE, width, height,
                          num_wavelengths, wavelengths, samples, units, out_img);
}
