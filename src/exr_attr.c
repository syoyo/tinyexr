/*
 * TinyEXR - attribute parsing/serialization.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_out_buf.h"
#include "exr_contracts.h"
#include "exr_safec_helpers.h"

__unsafe static exr_channel *_Owned _Nullable __counted_by(count)
allocate_channels(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(exr_channel), &bytes)) return NULL;
    __unsafe {
        return __unsafe_forge_bidi_indexable(exr_channel *,
            (exr_channel *)exr_calloc(a, 1, bytes), bytes);
    }
}

/* Parse a "chlist" attribute value into a channel array (sorted as stored). */
__unsafe exr_result exr_parse_chlist(const exr_allocator *a,
    const uint8_t *__counted_by(size) data, uint32_t size, exr_channel_list *out) {
    exr_channel *_Owned _Nullable chans = NULL;
    int32_t count = 0, cap = 0;
    uint32_t pos = 0;

    out->count = 0;

    while (pos < size) {
        uint32_t name_start, name_len;
        const exr_channel zero = {{0}, EXR_PIXEL_HALF, 1, 1, 0};
        exr_channel ch;
        int32_t pt;

        /* terminating empty name */
        if (data[pos] == 0) {
            pos++;
            break;
        }

        /* channel name (NUL-terminated) */
        name_start = pos;
        while (pos < size && data[pos] != 0) pos++;
        if (pos >= size) goto corrupt; /* unterminated */
        name_len = pos - name_start;
        pos++; /* skip NUL */
        if (name_len >= EXR_MAX_NAME) goto corrupt;

        /* fixed 16-byte tail: type(4) pLinear(1) reserved(3) xSamp(4) ySamp(4) */
        if (size - pos < 16) goto corrupt;

        ch = zero;
        memcpy(ch.name, data + name_start, name_len);
        ch.name[name_len] = '\0';
        pt = exr_rd_i32(data + pos);
        if (pt < 0 || pt > 2) goto corrupt;
        ch.pixel_type = (exr_pixel_type)pt;
        ch.p_linear = data[pos + 4];
        ch.x_sampling = exr_rd_i32(data + pos + 8);
        ch.y_sampling = exr_rd_i32(data + pos + 12);
        if (ch.p_linear > 1 || data[pos + 5] || data[pos + 6] || data[pos + 7] ||
            ch.x_sampling <= 0 || ch.y_sampling <= 0)
            goto corrupt;
        pos += 16;

        if (count >= EXR_MAX_CHANNELS) goto corrupt;
        if (count == cap) {
            int32_t ncap;
            if (cap >= EXR_MAX_CHANNELS) goto corrupt;
            ncap = cap ? cap * 2 : 4;
            if (ncap <= cap || ncap > EXR_MAX_CHANNELS) goto corrupt;
            exr_channel *_Owned _Nullable nc = allocate_channels(a, (size_t)ncap);
            if (!nc) {
                exr_safec_free(a, chans);
                return EXR_ERROR_OUT_OF_MEMORY;
            }
            if (chans) {
                for (int32_t i = 0; i < count; ++i) nc[i] = chans[i];
                exr_safec_free(a, chans);
            }
            chans = nc;
            cap = ncap;
        }
        if (count > 0 && exr_strcmp(chans[count - 1].name, ch.name) >= 0)
            goto corrupt;
        chans[count++] = ch;
    }

    if (count == 0) goto corrupt;
    (void)_Take(out->channels);
    out->channels = chans;
    out->count = count;
    return EXR_SUCCESS;

corrupt:
    exr_safec_free(a, chans);
    return EXR_ERROR_CORRUPT;
}
