/*
 * TinyEXR HTJ2K codestream marker parsing.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "exr_jph_profile.h"
#include "exr_safec_helpers.h"

enum {
    JPH_MARK_SOC = 0xff4f,
    JPH_MARK_CAP = 0xff50,
    JPH_MARK_SIZ = 0xff51,
    JPH_MARK_COD = 0xff52,
    JPH_MARK_COC = 0xff53,
    JPH_MARK_TLM = 0xff55,
    JPH_MARK_PRF = 0xff56,
    JPH_MARK_PLM = 0xff57,
    JPH_MARK_PLT = 0xff58,
    JPH_MARK_CPF = 0xff59,
    JPH_MARK_QCD = 0xff5c,
    JPH_MARK_QCC = 0xff5d,
    JPH_MARK_RGN = 0xff5e,
    JPH_MARK_POC = 0xff5f,
    JPH_MARK_PPM = 0xff60,
    JPH_MARK_PPT = 0xff61,
    JPH_MARK_CRG = 0xff63,
    JPH_MARK_COM = 0xff64,
    JPH_MARK_DFS = 0xff72,
    JPH_MARK_ADS = 0xff73,
    JPH_MARK_NLT = 0xff76,
    JPH_MARK_ATK = 0xff79,
    JPH_MARK_SOT = 0xff90,
    JPH_MARK_SOD = 0xff93,
    JPH_MARK_EOC = 0xffd9
};

typedef struct {
    size_t pos;
} JphReader;

__unsafe static JphComponent *_Owned _Nullable __counted_by(count)
jph_alloc_components(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(JphComponent), &bytes)) return NULL;
    JphComponent *p = (JphComponent *)exr_calloc(a, count, sizeof(JphComponent));
    __unsafe { return __unsafe_forge_bidi_indexable(JphComponent *, p, bytes); }
}

void jph_profile_release(const exr_allocator *a, JphProfile *_Empties jp) {
    exr_safec_free(a, _Take(jp->components));
}

static int jph_read_u8(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, uint8_t *v) {
    if (r->pos >= size) return 0;
    *v = src[r->pos++];
    return 1;
}

static int jph_read_be16(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, uint16_t *v) {
    if ((size - r->pos) < 2) return 0;
    *v = jph_be16(src + r->pos);
    r->pos += 2;
    return 1;
}

static int jph_read_be32(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, uint32_t *v) {
    if ((size - r->pos) < 4) return 0;
    *v = jph_be32(src + r->pos);
    r->pos += 4;
    return 1;
}

static exr_result jph_skip_segment(const uint8_t *__counted_by(size) src, size_t size, JphReader *r) {
    uint16_t len;
    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if (len < 2) return EXR_ERROR_CORRUPT;
    if ((size - r->pos) < (size_t)(len - 2)) return EXR_ERROR_CORRUPT;
    r->pos += (size_t)(len - 2);
    return EXR_SUCCESS;
}

static exr_result jph_next_marker(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, uint16_t *marker) {
    uint8_t b;
    while (jph_read_u8(src, size, r, &b)) {
        if (b == 0xff) {
            do {
                if (!jph_read_u8(src, size, r, &b)) return EXR_ERROR_CORRUPT;
            } while (b == 0xff);
            if (b == 0x00) continue;
            *marker = (uint16_t)(0xff00u | b);
            return EXR_SUCCESS;
        }
    }
    return EXR_ERROR_CORRUPT;
}

static exr_result jph_find_eoc(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, size_t *payload_end) {
    uint8_t b;
    while (jph_read_u8(src, size, r, &b)) {
        if (b == 0xff) {
            do {
                if (!jph_read_u8(src, size, r, &b)) return EXR_ERROR_CORRUPT;
            } while (b == 0xff);
            if (b == 0x00) continue;
            if ((uint16_t)(0xff00u | b) == JPH_MARK_EOC) {
                *payload_end = r->pos - 2;
                return EXR_SUCCESS;
            }
            return EXR_ERROR_UNSUPPORTED;
        }
    }
    return EXR_ERROR_CORRUPT;
}

static exr_result jph_parse_siz(const exr_allocator *a, const uint8_t *__counted_by(size) src, size_t size, JphReader *r,
                                JphProfile *jp) {
    uint16_t len, csiz;
    size_t i, remain;

    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if (len < 38) return EXR_ERROR_CORRUPT;
    if ((size - r->pos) < (size_t)(len - 2)) return EXR_ERROR_CORRUPT;
    remain = (size_t)(len - 2);

    if (remain < 36) return EXR_ERROR_CORRUPT;
    jp->rsiz = jph_be16(src + r->pos); r->pos += 2;
    jp->xsiz = jph_be32(src + r->pos); r->pos += 4;
    jp->ysiz = jph_be32(src + r->pos); r->pos += 4;
    jp->xosiz = jph_be32(src + r->pos); r->pos += 4;
    jp->yosiz = jph_be32(src + r->pos); r->pos += 4;
    jp->xtsiz = jph_be32(src + r->pos); r->pos += 4;
    jp->ytsiz = jph_be32(src + r->pos); r->pos += 4;
    jp->xtosiz = jph_be32(src + r->pos); r->pos += 4;
    jp->ytosiz = jph_be32(src + r->pos); r->pos += 4;
    csiz = jph_be16(src + r->pos); r->pos += 2;
    remain -= 36;

    if (csiz == 0) return EXR_ERROR_CORRUPT;
    if (remain != (size_t)csiz * 3u) return EXR_ERROR_CORRUPT;
    if (jp->components) return EXR_ERROR_INVALID_ARGUMENT;
    JphComponent *_Owned _Nullable components = jph_alloc_components(a, csiz);
    if (!components) return EXR_ERROR_OUT_OF_MEMORY;
    for (i = 0; i < csiz; ++i) {
        components[i].ssiz = src[r->pos + 0];
        components[i].xrsiz = src[r->pos + 1];
        components[i].yrsiz = src[r->pos + 2];
        r->pos += 3;
    }
    jp->csiz = csiz;
    jp->components = components;
    jp->saw_siz = 1;
    return EXR_SUCCESS;
}

static exr_result jph_parse_cap(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, JphProfile *jp) {
    uint16_t len;
    uint32_t pcap;
    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if (len < 6 || ((len - 6u) & 1u)) return EXR_ERROR_CORRUPT;
    if ((size - r->pos) < (size_t)(len - 2)) return EXR_ERROR_CORRUPT;
    pcap = jph_be32(src + r->pos);
    if ((pcap & 0x00020000u) == 0) return EXR_ERROR_UNSUPPORTED;
    r->pos += (size_t)(len - 2);
    jp->saw_cap = 1;
    return EXR_SUCCESS;
}

static exr_result jph_parse_cod(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, JphProfile *jp) {
    uint16_t len, layers;
    uint8_t scod, prog, mc, ndecomp, bw, bh, style, wavelet;

    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if ((size - r->pos) < (size_t)(len - 2)) return EXR_ERROR_CORRUPT;
    if (len < 12) return EXR_ERROR_CORRUPT;
    scod = src[r->pos + 0];
    prog = src[r->pos + 1];
    layers = jph_be16(src + r->pos + 2);
    mc = src[r->pos + 4];
    ndecomp = src[r->pos + 5];
    bw = src[r->pos + 6];
    bh = src[r->pos + 7];
    style = src[r->pos + 8];
    wavelet = src[r->pos + 9];
    r->pos += 10;
    if (len != (uint16_t)(12u + ((scod & 1u) ? (1u + ndecomp) : 0u)))
        return EXR_ERROR_CORRUPT;
    if (scod != 0u) return EXR_ERROR_UNSUPPORTED;
    if (prog != 2u || layers != 1u) return EXR_ERROR_UNSUPPORTED;
    if (!(mc == 0u || mc == 1u)) return EXR_ERROR_UNSUPPORTED;
    if (ndecomp != 5u || bw != 5u || bh != 3u) return EXR_ERROR_UNSUPPORTED;
    if (style != 0x40u || wavelet != 1u) return EXR_ERROR_UNSUPPORTED;
    jp->num_decomps = ndecomp;
    jp->mc_trans = mc;
    jp->saw_cod = 1;
    return EXR_SUCCESS;
}

static exr_result jph_parse_quant(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, JphProfile *jp, int is_qcc) {
    uint16_t len, comp_idx = 0;
    size_t payload, comp_bytes = 0, pos;
    uint8_t sq;

    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if (len < (is_qcc ? 4u : 3u)) return EXR_ERROR_CORRUPT;
    if ((size - r->pos) < (size_t)(len - 2)) return EXR_ERROR_CORRUPT;
    payload = (size_t)(len - 2);
    if (is_qcc) {
        if (!jp->saw_siz) return EXR_ERROR_CORRUPT;
        comp_bytes = (jp->csiz < 257u) ? 1u : 2u;
        if (payload < comp_bytes + 1u) return EXR_ERROR_CORRUPT;
        comp_idx = comp_bytes == 1u ? (uint16_t)src[r->pos + 0] : jph_be16(src + r->pos);
        if (comp_idx >= jp->csiz) return EXR_ERROR_CORRUPT;
        r->pos += comp_bytes;
        payload -= comp_bytes;
        jp->saw_qcc = 1;
    }
    sq = src[r->pos + 0];
    r->pos++;
    payload--;
    if ((sq & 0x1fu) != 0u) return EXR_ERROR_UNSUPPORTED;
    if ((sq >> 5) > 7u) return EXR_ERROR_CORRUPT;
    pos = 0;
    while (pos < payload) {
        uint8_t sp = src[r->pos + pos];
        uint8_t expn = (uint8_t)(sp >> 3);
        if (expn == 0) return EXR_ERROR_CORRUPT;
        pos++;
    }
    if (payload == 0 || payload > sizeof(jp->qcd_exp))
        return EXR_ERROR_CORRUPT;
    if (is_qcc) {
        if (!jp->components)
            return EXR_ERROR_CORRUPT;
        memcpy(jp->components[comp_idx].qcc_exp, src + r->pos, payload);
        jp->components[comp_idx].qcc_count = (uint8_t)payload;
        jp->components[comp_idx].qcc_guard_bits = (uint8_t)(sq >> 5);
    } else {
        memcpy(jp->qcd_exp, src + r->pos, payload);
        jp->qcd_count = (uint8_t)payload;
        jp->qcd_guard_bits = (uint8_t)(sq >> 5);
    }
    r->pos += payload;
    return EXR_SUCCESS;
}

static exr_result jph_parse_nlt(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, JphProfile *jp) {
    uint16_t len, comp;
    uint8_t bd, type;
    uint32_t bit_depth;
    int is_signed;
    uint16_t i;
    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if (len != 6u) return EXR_ERROR_UNSUPPORTED;
    if ((size - r->pos) < 4) return EXR_ERROR_CORRUPT;
    comp = jph_be16(src + r->pos);
    bd = src[r->pos + 2];
    type = src[r->pos + 3];
    r->pos += 4;
    if (!(type == 0u || type == 3u)) return EXR_ERROR_UNSUPPORTED;
    if (comp != 0xffffu && (!jp->saw_siz || comp >= jp->csiz))
        return EXR_ERROR_CORRUPT;
    if (!jp->saw_siz || !jp->components) return EXR_ERROR_CORRUPT;
    bit_depth = (uint32_t)(bd & 0x7fu) + 1u;
    is_signed = (bd & 0x80u) != 0;
    if (comp == 0xffffu) {
        for (i = 0; i < jp->csiz; ++i) {
            uint32_t siz_bits = (uint32_t)(jp->components[i].ssiz & 0x7fu) + 1u;
            int siz_signed = (jp->components[i].ssiz & 0x80u) != 0;
            if (bit_depth != siz_bits || is_signed != siz_signed)
                return EXR_ERROR_UNSUPPORTED;
            if (type == 3u && !is_signed) return EXR_ERROR_UNSUPPORTED;
            jp->components[i].nlt_type = type;
        }
    } else {
        uint32_t siz_bits = (uint32_t)(jp->components[comp].ssiz & 0x7fu) + 1u;
        int siz_signed = (jp->components[comp].ssiz & 0x80u) != 0;
        if (bit_depth != siz_bits || is_signed != siz_signed)
            return EXR_ERROR_UNSUPPORTED;
        if (type == 3u && !is_signed) return EXR_ERROR_UNSUPPORTED;
        jp->components[comp].nlt_type = type;
    }
    return EXR_SUCCESS;
}

static exr_result jph_parse_sot(const uint8_t *__counted_by(size) src, size_t size, JphReader *r, JphProfile *jp) {
    uint16_t len, isot;
    uint32_t psot;
    uint8_t tpsot, tnsot;
    if (!jph_read_be16(src, size, r, &len)) return EXR_ERROR_CORRUPT;
    if (len != 10u) return EXR_ERROR_CORRUPT;
    if (!jph_read_be16(src, size, r, &isot) || !jph_read_be32(src, size, r, &psot) ||
        !jph_read_u8(src, size, r, &tpsot) || !jph_read_u8(src, size, r, &tnsot))
        return EXR_ERROR_CORRUPT;
    if (isot != 0u) return EXR_ERROR_UNSUPPORTED; /* one tile per chunk */
    if (psot != 0u && psot < 14u) return EXR_ERROR_CORRUPT;
    /* Tile-parts come in order, each naming the same count (0: unknown). */
    if (tpsot != jp->num_parts || jp->num_parts >= JPH_MAX_TILE_PARTS)
        return EXR_ERROR_CORRUPT;
    if (jp->num_parts == 0u) jp->tnsot = tnsot;
    else if (tnsot != jp->tnsot) return EXR_ERROR_CORRUPT;
    if (tnsot != 0u && tpsot >= tnsot) return EXR_ERROR_CORRUPT;
    jp->psot = psot;
    jp->saw_sot = 1;
    return EXR_SUCCESS;
}

/* Record the tile-part body that starts at r->pos (after its SOD). Sets
 * *more when another tile-part follows; r->pos is then past its SOT marker. */
static exr_result jph_finish_tile_payload(const uint8_t *__counted_by(size) src,
                                          size_t size, JphReader *r, JphProfile *jp,
                                          size_t sot, int *more) {
    size_t start = r->pos, end;
    *more = 0;
    if (jp->psot) {
        if (sot > size || jp->psot > size - sot)
            return EXR_ERROR_CORRUPT;
        end = sot + jp->psot;
        if (end < start) return EXR_ERROR_CORRUPT;
        r->pos = end;
        uint16_t marker = 0;
        if (jph_next_marker(src, size, r, &marker) != EXR_SUCCESS)
            return EXR_ERROR_CORRUPT;
        if (marker == JPH_MARK_SOT) {
            /* The next tile-part starts exactly where this one ends. */
            if (r->pos != end + 2u) return EXR_ERROR_CORRUPT;
            *more = 1;
        } else if (marker != JPH_MARK_EOC) {
            return EXR_ERROR_UNSUPPORTED;
        }
    } else {
        /* Psot 0: this tile-part runs to EOC, so it is the last. */
        exr_result rc = jph_find_eoc(src, size, r, &end);
        if (rc != EXR_SUCCESS) return rc;
        if (end < start) return EXR_ERROR_CORRUPT;
    }
    jp->parts[jp->num_parts].offset = start;
    jp->parts[jp->num_parts].size = end - start;
    jp->num_parts++;
    if (jp->num_parts == 1u) jp->tile_offset = start;
    jp->tile_data_size += end - start; /* parts are disjoint within src */
    if (*more) return EXR_SUCCESS;
    if (jp->tnsot != 0u && jp->num_parts != jp->tnsot) return EXR_ERROR_CORRUPT;
    return jp->tile_data_size ? EXR_SUCCESS : EXR_ERROR_CORRUPT;
}

exr_result jph_parse_profile(const exr_allocator *a,
    const uint8_t *__counted_by(size) src, size_t size, JphProfile *jp) {
    JphReader r = {0};
    uint16_t marker = 0;
    exr_result rc;
    int done = 0;

    rc = jph_next_marker(src, size, &r, &marker);
    if (rc != EXR_SUCCESS) goto done;
    if (marker != JPH_MARK_SOC) { rc = EXR_ERROR_CORRUPT; goto done; }
    rc = jph_next_marker(src, size, &r, &marker);
    if (rc != EXR_SUCCESS) goto done;
    if (marker != JPH_MARK_SIZ) { rc = EXR_ERROR_CORRUPT; goto done; }
    rc = jph_parse_siz(a, src, size, &r, jp);
    if (rc != EXR_SUCCESS) goto done;

    while (!done) {
        rc = jph_next_marker(src, size, &r, &marker);
        if (rc != EXR_SUCCESS) goto done;
        switch (marker) {
        case JPH_MARK_CAP:
            rc = jph_parse_cap(src, size, &r, jp);
            break;
        case JPH_MARK_PRF:
        case JPH_MARK_CPF:
        case JPH_MARK_TLM:
        case JPH_MARK_PLM:
        case JPH_MARK_PLT:
        case JPH_MARK_CRG:
        case JPH_MARK_COM:
            rc = jph_skip_segment(src, size, &r);
            break;
        case JPH_MARK_COD:
            rc = jph_parse_cod(src, size, &r, jp);
            break;
        case JPH_MARK_QCD:
            rc = jph_parse_quant(src, size, &r, jp, 0);
            if (rc == EXR_SUCCESS) jp->saw_qcd = 1;
            break;
        case JPH_MARK_QCC:
            if (!jp->saw_siz) rc = EXR_ERROR_CORRUPT;
            else rc = jph_parse_quant(src, size, &r, jp, 1);
            break;
        case JPH_MARK_NLT:
            rc = jph_parse_nlt(src, size, &r, jp);
            break;
        case JPH_MARK_SOT:
            jp->sot_offset = r.pos - 2;
            rc = jph_parse_sot(src, size, &r, jp);
            if (rc != EXR_SUCCESS) break;
            {
            size_t part_sot = jp->sot_offset;
            while (1) {
                rc = jph_next_marker(src, size, &r, &marker);
                if (rc != EXR_SUCCESS) break;
                if (marker == JPH_MARK_SOD) {
                    int more = 0;
                    jp->saw_sod = 1;
                    rc = jph_finish_tile_payload(src, size, &r, jp, part_sot, &more);
                    if (rc != EXR_SUCCESS) break;
                    if (more) {
                        /* The next tile-part's header: SOT, then markers to SOD. */
                        part_sot = r.pos - 2;
                        rc = jph_parse_sot(src, size, &r, jp);
                        if (rc != EXR_SUCCESS) break;
                        continue;
                    }
                    done = 1;
                    break;
                }
                if (marker == JPH_MARK_PLT || marker == JPH_MARK_COM) {
                    rc = jph_skip_segment(src, size, &r);
                    if (rc != EXR_SUCCESS) break;
                    continue;
                }
                /* Benign tile-part markers that don't affect decode: skip. */
                if (marker == JPH_MARK_DFS || marker == JPH_MARK_ADS ||
                    marker == JPH_MARK_ATK || marker == JPH_MARK_POC) {
                    rc = jph_skip_segment(src, size, &r);
                    if (rc != EXR_SUCCESS) break;
                    continue;
                }
                rc = EXR_ERROR_UNSUPPORTED;
                break;
            }
            }
            break;
        case JPH_MARK_COC:
        case JPH_MARK_RGN:
        case JPH_MARK_POC:
        case JPH_MARK_PPM:
        case JPH_MARK_PPT:
        case JPH_MARK_DFS:
        case JPH_MARK_ADS:
        case JPH_MARK_ATK:
            rc = jph_skip_segment(src, size, &r);
            break;
        default:
            rc = EXR_ERROR_UNSUPPORTED;
            break;
        }
        if (rc != EXR_SUCCESS) goto done;
    }

    if (!jp->saw_cod || !jp->saw_qcd || !jp->saw_sot || !jp->saw_sod) {
        return EXR_ERROR_CORRUPT;
    }
    if (jp->qcd_count != (uint8_t)(1u + 3u * jp->num_decomps)) {
        return EXR_ERROR_CORRUPT;
    }
    /* Any per-component QCC must describe the same subband structure. */
    if (jp->components) {
        uint16_t qc;
        for (qc = 0; qc < jp->csiz; ++qc) {
            if (jp->components[qc].qcc_count != 0u &&
                jp->components[qc].qcc_count != (uint8_t)(1u + 3u * jp->num_decomps)) {
                rc = EXR_ERROR_CORRUPT;
                goto done;
            }
        }
    }
    return EXR_SUCCESS;

done:
    return rc;
}

__unsafe static uint16_t *_Owned _Nullable __counted_by(count)
jph_alloc_map(const exr_allocator *a, size_t count) {
    size_t bytes;
    if (exr_mul_ovf(count, sizeof(uint16_t), &bytes)) return NULL;
    uint16_t *p = (uint16_t *)exr_malloc(a, bytes);
    __unsafe { return __unsafe_forge_bidi_indexable(uint16_t *, p, bytes); }
}

exr_result jph_parse_ht_header(const exr_allocator *a, int32_t num_channels,
    const uint8_t *__counted_by(size) src, size_t size, JphChunkHeader *out) {
    if (out->map) return EXR_ERROR_INVALID_ARGUMENT;
    if (num_channels <= 0 || num_channels > EXR_MAX_CHANNELS || size < 8)
        return EXR_ERROR_CORRUPT;
    if (jph_be16(src) != 0x4854u) return EXR_ERROR_CORRUPT;
    size_t payload_size = jph_be32(src + 2);
    if (payload_size < 2 || payload_size >= size - 6)
        return EXR_ERROR_CORRUPT;
    uint16_t nch = jph_be16(src + 6);
    if (nch != (uint16_t)num_channels || (size_t)nch > (payload_size - 2) / 2)
        return EXR_ERROR_CORRUPT;

    uint16_t *_Owned _Nullable map = jph_alloc_map(a, nch);
    uint8_t *_Owned _Nullable seen = exr_safec_malloc_u8(a, nch);
    exr_result rc = EXR_ERROR_OUT_OF_MEMORY;
    if (!map || !seen) goto done;
    memset(seen, 0, nch);
    for (size_t i = 0; i < nch; ++i) {
        uint16_t file_i = jph_be16(src + 8u + i * 2u);
        if (file_i >= nch || seen[file_i]) {
            rc = EXR_ERROR_CORRUPT;
            goto done;
        }
        map[i] = file_i;
        seen[file_i] = 1;
    }
    exr_safec_free(a, seen);
    out->count = nch;
    out->map = map;
    out->codestream_offset = 6 + payload_size;
    return EXR_SUCCESS;

done:
    exr_safec_free(a, map);
    exr_safec_free(a, seen);
    return rc;
}
