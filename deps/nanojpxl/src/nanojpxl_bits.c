/*
 * nanojpxl - bit reader.
 *
 * Cut from jxldec (https://github.com/kjk/jxldec, commit 664a760), which is
 * MIT licensed and ports jxl-oxide; see LICENSE. Allocation goes to the
 * caller's workspace.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_internal.h"

void nj_br_init(nj_br *br, const uint8_t *data, size_t len) {
    br->data = data;
    br->len = len;
    br->byte_pos = 0;
    br->buf = 0;
    br->nbits = 0;
    br->err = 0;
}

void nj_br_refill(nj_br *br) {
    if (br->byte_pos + 8 <= br->len) {
        uint64_t bits;
        int read_bytes;
        const uint8_t *p = br->data + br->byte_pos;
#if defined(__GNUC__) || defined(__clang__)
        __builtin_memcpy(&bits, p, sizeof(bits)); /* one load, no call */
#else
        nj_memcpy(&bits, p, sizeof(bits));
#endif
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        bits = __builtin_bswap64(bits);
#endif
        br->buf |= bits << br->nbits;
        read_bytes = (63 - br->nbits) >> 3;
        br->nbits |= 56;
        br->byte_pos += (size_t)read_bytes;
        return;
    }
    while (br->nbits < 56 && br->byte_pos < br->len) {
        br->buf |= (uint64_t)br->data[br->byte_pos] << br->nbits;
        br->nbits += 8;
        br->byte_pos++;
    }
}

int nj_br_bool(nj_br *br) {
    return (int)nj_br_read(br, 1);
}

uint32_t nj_br_u32(nj_br *br, uint32_t c0, int n0, uint32_t c1, int n1,
                    uint32_t c2, int n2, uint32_t c3, int n3) {
    uint32_t sel = nj_br_read(br, 2);
    uint32_t c;
    int n;
    switch (sel) {
        case 0: c = c0; n = n0; break;
        case 1: c = c1; n = n1; break;
        case 2: c = c2; n = n2; break;
        default: c = c3; n = n3; break;
    }
    if (n == 0) return c;
    return c + nj_br_read(br, n);
}

uint64_t nj_br_u64(nj_br *br) {
    uint32_t sel = nj_br_read(br, 2);
    switch (sel) {
        case 0: return 0;
        case 1: return (uint64_t)nj_br_read(br, 4) + 1;
        case 2: return (uint64_t)nj_br_read(br, 8) + 17;
        default: {
            uint64_t value = nj_br_read(br, 12);
            int shift = 12;
            while (nj_br_read(br, 1) == 1) {
                if (br->err) break;
                if (shift == 60) {
                    value |= (uint64_t)nj_br_read(br, 4) << shift;
                    break;
                }
                value |= (uint64_t)nj_br_read(br, 8) << shift;
                shift += 8;
            }
            return value;
        }
    }
}

uint32_t nj_br_enum(nj_br *br) {
    return nj_br_u32(br, 0, 0, 1, 0, 2, 4, 18, 6);
}

void nj_br_zero_pad_to_byte(nj_br *br) {
    size_t rem = nj_br_bits_read(br) & 7;
    if (rem == 0) return;
    if (nj_br_read(br, (int)(8 - rem)) != 0) {
        br->err = 1;
    }
}

void nj_br_skip(nj_br *br, size_t n) {
    if ((size_t)br->nbits >= n) {
        br->nbits -= (int)n;
        br->buf >>= n;
        return;
    }
    n -= (size_t)br->nbits;
    br->buf = 0;
    br->nbits = 0;
    if (n > (br->len - br->byte_pos) * 8) {
        br->byte_pos = br->len;
        br->err = 1;
        return;
    }
    br->byte_pos += n / 8;
    n %= 8;
    nj_br_refill(br);
    if ((size_t)br->nbits < n) {
        br->err = 1;
        br->nbits = 0;
        br->buf = 0;
        return;
    }
    br->nbits -= (int)n;
    br->buf >>= n;
}

/* A half float; infinities and NaN are invalid in headers. */
float nj_br_f16(nj_br *br) {
    const uint32_t v = nj_br_read(br, 16);
    const uint32_t sign = (v >> 15) << 31, e = (v >> 10) & 31, m = v & 1023;
    uint32_t bits;
    float f;
    if (e == 31) {
        br->err = 1;
        return 0;
    }
    if (e == 0) {
        f = (float)m * (1.0f / 16777216.0f);
        return sign ? -f : f;
    }
    bits = sign | (e + 112) << 23 | m << 13;
    nj_memcpy(&f, &bits, 4);
    return f;
}
