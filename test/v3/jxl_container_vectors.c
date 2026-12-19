/*
 * JPEG XL container codestream-extraction vectors for the Lean model
 * (lean/Exr/JxlCodestream.lean, lean/JxlCodestreamCheck.lean).
 * Uses nanojpxl's `nj_open_stream` / `nj_join_stream` as the C oracle.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include "nanojpxl_internal.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_hex(const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        putchar(d[p[i] >> 4]);
        putchar(d[p[i] & 15]);
    }
}

static void print_hex_or_dash(const uint8_t *p, size_t n) {
    if (n == 0) putchar('-');
    else print_hex(p, n);
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void put_be64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (56 - 8 * i));
}

static size_t emit_box(uint8_t *out, const char type[4],
                       const uint8_t *payload, size_t n) {
    put_be32(out, (uint32_t)(8 + n));
    memcpy(out + 4, type, 4);
    if (n) memcpy(out + 8, payload, n);
    return 8 + n;
}

static size_t emit_box0(uint8_t *out, const char type[4],
                        const uint8_t *payload, size_t n) {
    put_be32(out, 0);
    memcpy(out + 4, type, 4);
    if (n) memcpy(out + 8, payload, n);
    return 8 + n;
}

static size_t emit_box64(uint8_t *out, const char type[4],
                         const uint8_t *payload, size_t n) {
    put_be32(out, 1);
    memcpy(out + 4, type, 4);
    put_be64(out + 8, (uint64_t)(16 + n));
    if (n) memcpy(out + 16, payload, n);
    return 16 + n;
}

static size_t emit_box_badsize(uint8_t *out, const char type[4], uint32_t size) {
    put_be32(out, size);
    memcpy(out + 4, type, 4);
    return 8;
}

static void emit_record(const uint8_t *buf, size_t len) {
    nj_stream s;
    memset(&s, 0, sizeof s);
    nanojpxl_result rc = nj_open_stream(buf, len, &s);
    if (rc == NANOJPXL_OK) {
        size_t total = s.total;
        uint8_t *out = (uint8_t *)calloc(1, total ? total : 1);
        if (!out) exit(1);
        if (s.boxes > 1) {
            nj_join_stream(buf, len, out, total);
        } else if (total) {
            memcpy(out, buf + s.off, total);
        }
        printf("C ");
        print_hex_or_dash(buf, len);
        printf(" 1 ");
        print_hex_or_dash(out, total);
        putchar('\n');
        free(out);
    } else {
        printf("X ");
        print_hex_or_dash(buf, len);
        putchar('\n');
    }
}

int main(void) {
    static const uint8_t signature[12] = {0, 0, 0, 0x0c, 'J', 'X', 'L', ' ',
                                          0x0d, 0x0a, 0x87, 0x0a};
    uint8_t buf[2048];
    uint8_t body[512];
    size_t p, n;
    for (size_t i = 0; i < sizeof body; ++i) body[i] = (uint8_t)(i * 29u + 0x13u);

    /* Bare codestreams and short/invalid inputs. */
    buf[0] = 0xff; buf[1] = 0x0a;
    memcpy(buf + 2, body, 37);
    emit_record(buf, 39);
    buf[0] = 0xff; buf[1] = 0x0a;
    emit_record(buf, 2);
    buf[0] = 0xff;
    emit_record(buf, 1);
    emit_record(buf, 0);
    memcpy(buf, signature, 12);
    emit_record(buf, 12); /* signature only, no boxes */
    buf[0] ^= 0xff;
    memcpy(buf + 12, body, 8);
    emit_record(buf, 20); /* bad signature */
    emit_record(buf, 11); /* too short */

    /* Single jxlc boxes: normal, size=0, extended size, empty payload. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlc", body, 37);
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlc", body, 0);
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box0(buf + p, "jxlc", body, 23);
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box64(buf + p, "jxlc", body, 19);
    emit_record(buf, p);

    /* Single jxlp box skips its 4-byte index; empty chunk is valid. */
    uint8_t jxlp_payload[64];
    put_be32(jxlp_payload, 0);
    memcpy(jxlp_payload + 4, body, 31);
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlp", jxlp_payload, 35);
    emit_record(buf, p);

    put_be32(jxlp_payload, 7);
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlp", jxlp_payload, 4);
    emit_record(buf, p);

    /* Metadata boxes before/between/after codestream boxes. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "Exif", body, 5);
    p += emit_box(buf + p, "brob", body + 5, 9);
    p += emit_box(buf + p, "jxlc", body, 17);
    p += emit_box(buf + p, "jxli", body, 3);
    emit_record(buf, p);

    /* Multiple jxlp chunks + trailing jxlc merged in box order. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    put_be32(jxlp_payload, 0); memcpy(jxlp_payload + 4, body, 10);
    p += emit_box(buf + p, "jxlp", jxlp_payload, 14);
    p += emit_box(buf + p, "Exif", body, 4);
    put_be32(jxlp_payload, 1); memcpy(jxlp_payload + 4, body + 10, 12);
    p += emit_box(buf + p, "jxlp", jxlp_payload, 16);
    p += emit_box(buf + p, "jxlc", body + 22, 7);
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    put_be32(jxlp_payload, 0); memcpy(jxlp_payload + 4, body, 10);
    p += emit_box64(buf + p, "jxlp", jxlp_payload, 14);
    p += emit_box0(buf + p, "jxlc", body + 10, 6);
    emit_record(buf, p);

    /* Oversized declared sizes are clamped to the remaining input. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box_badsize(buf + p, "jxlc", 1000);
    memcpy(buf + p, body, 17); p += 17;
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    put_be32(buf + p, 1); memcpy(buf + p + 4, "jxlc", 4);
    put_be64(buf + p + 8, (uint64_t)100000);
    p += 16; memcpy(buf + p, body, 9); p += 9;
    emit_record(buf, p);

    /* Truncated extended-size header after a valid box: returns earlier box. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlc", body, 5);
    put_be32(buf + p, 1); memcpy(buf + p + 4, "jxlp", 4);
    p += 8; /* only 8 bytes of a 16-byte header */
    emit_record(buf, p);

    /* Size smaller than 8 (non-zero) is rejected. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box_badsize(buf + p, "jxlc", 4);
    memcpy(buf + p, body, 8); p += 8;
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlc", body, 5);
    p += emit_box_badsize(buf + p, "jxlc", 7);
    emit_record(buf, p);

    /* jxlp box too short for its 4-byte index is rejected. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    put_be32(jxlp_payload, 0);
    p += emit_box(buf + p, "jxlp", jxlp_payload, 3);
    emit_record(buf, p);

    /* Metadata-only / size-0 metadata at end. */
    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "Exif", body, 10);
    emit_record(buf, p);

    p = 0; memcpy(buf + p, signature, 12); p += 12;
    p += emit_box(buf + p, "jxlc", body, 5);
    p += emit_box0(buf + p, "jxli", body, 4);
    emit_record(buf, p);

    /* Extended-size box with large size not clamped? (clamped to remaining) */
    n = p;
    (void)n;
    return 0;
}
