/*
 * TinyEXR HTJ2K code-block entropy writers.
 * Entropy coding follows the OpenJPH-derived codec (BSD-2-Clause,
 * Aous Naman / Kakadu / UNSW).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef TINYEXR_EXR_JPH_ENTROPY_WRITER_H_
#define TINYEXR_EXR_JPH_ENTROPY_WRITER_H_

#include "safec.h"
#include "exr.h"
#ifdef EXR_FREESTANDING
#include "freestanding/string.h"
#else
#include <string.h>
#endif

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

/* Forward-growing MagSgn bit writer with a 64-bit accumulator and bulk byte
 * flush. Bits accumulate LSB-first in `acc`; bytes are sliced off `max_bits`
 * wide (8 normally, 7 right after a 0xFF byte — the JPEG2000 bit-stuffing that
 * keeps the segment free of false marker codes). The byte-exact equivalent of
 * the previous byte-at-a-time writer; the only change is that runs of
 * non-0xFF bytes are emitted in one store via a SWAR 0xFF scan. */
typedef struct _View {
    uint32_t pos, cap;
    uint8_t *__counted_by(cap) buf;
    uint64_t acc;     /* pending bits, LSB-first (bits >= nbits are 0) */
    int nbits;        /* valid bits in acc (< max_bits once flushed) */
    int max_bits;     /* width of the next byte: 8, or 7 right after a 0xFF */
} JphMsEnc;

static inline JphMsEnc jph_ms_make(uint8_t *__counted_by(cap) buf, uint32_t cap) {
    return (JphMsEnc){.cap = cap, .buf = buf, .max_bits = 8};
}

/* Emit every complete byte currently in acc. When max_bits==8 (no pending
 * stuffing) the low bytes of acc ARE the output bytes, so a run with no 0xFF is
 * stored in bulk; the first 0xFF byte ends the run and forces the next byte to
 * 7-bit (which can never be 0xFF, re-aligning the accumulator to 8-bit). */
static inline exr_result jph_ms_flush(JphMsEnc *m) {
    while (m->nbits >= m->max_bits) {
        if (m->max_bits == 8) {
            int avail = m->nbits >> 3;            /* complete bytes available */
            uint64_t t = m->acc ^ ~UINT64_C(0);   /* 0xFF bytes -> 0x00 */
            uint64_t hasff;
            int run;
            if (avail < 8)
                t |= ~((UINT64_C(1) << (avail * 8)) - 1u); /* ignore high bytes */
            hasff = (t - 0x0101010101010101ULL) & ~t & 0x8080808080808080ULL;
            if (hasff == 0) {
                run = avail;                       /* no 0xFF in the run */
            } else {
                run = 1;                           /* find first 0xFF byte */
                while (((m->acc >> ((run - 1) * 8)) & 0xFFu) != 0xFFu) ++run;
            }
            if ((uint32_t)run > m->cap - m->pos) return EXR_ERROR_CORRUPT;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
            if (m->cap - m->pos >= 8u) {
                uint64_t le = m->acc;
                memcpy(m->buf + m->pos, &le, 8); /* Subsequent runs overwrite slack bytes. */
            } else
#endif
            {
                int i;
                for (i = 0; i < run; ++i)
                    m->buf[m->pos + i] = (uint8_t)(m->acc >> (i * 8));
            }
            m->pos += (uint32_t)run;
            m->acc = (run >= 8) ? 0 : (m->acc >> (run * 8)); /* >>64 is UB */
            m->nbits -= run * 8;
            if (hasff != 0) m->max_bits = 7;       /* last emitted byte was 0xFF */
        } else {
            uint8_t byte;                          /* max_bits == 7 */
            if (m->pos >= m->cap) return EXR_ERROR_CORRUPT;
            byte = (uint8_t)(m->acc & 0x7Fu);
            m->buf[m->pos++] = byte;
            m->acc >>= 7; m->nbits -= 7;
            m->max_bits = 8;                       /* a 7-bit byte is never 0xFF */
        }
    }
    return EXR_SUCCESS;
}

static inline exr_result jph_ms_encode64(JphMsEnc *m, uint64_t cwd, int cwd_len) {
    while (cwd_len > 0) {
        int take = 64 - m->nbits;
        exr_result rc;
        if (take > cwd_len) take = cwd_len;
        m->acc |= (cwd & (take < 64 ? ((UINT64_C(1) << take) - 1u) : ~UINT64_C(0)))
                  << m->nbits;
        m->nbits += take;
        cwd = take == 64 ? 0 : cwd >> take;
        cwd_len -= take;
        rc = jph_ms_flush(m);
        if (rc != EXR_SUCCESS) return rc;
    }
    return EXR_SUCCESS;
}

static inline exr_result jph_ms_terminate(JphMsEnc *m) {
    if (m->nbits) {
        int t = m->max_bits - m->nbits;
        uint32_t tmp = (uint32_t)(m->acc & 0xFFu);
        tmp |= (0xFFu & ((1U << t) - 1u)) << m->nbits;
        if (tmp != 0xFFu) {
            if (m->pos >= m->cap) return EXR_ERROR_CORRUPT;
            m->buf[m->pos++] = (uint8_t)tmp;
        }
    } else if (m->max_bits == 7 && m->pos > 0u) {
        m->pos--;
    }
    return EXR_SUCCESS;
}

/* MEL encoder structure */
typedef struct _View {
    uint32_t pos, cap;
    uint8_t *__counted_by(cap) buf;
    int remaining_bits; int tmp; int run; int k; int threshold;
} JphMelEnc;

static inline JphMelEnc jph_mel_enc_make(uint8_t *__counted_by(cap) buf, uint32_t cap) {
    return (JphMelEnc){.cap = cap, .buf = buf, .remaining_bits = 8, .threshold = 1};
}

static inline exr_result jph_mel_enc_emit_bit(JphMelEnc *m, int v) {
    m->tmp = (m->tmp << 1) + v;
    m->remaining_bits--;
    if (m->remaining_bits == 0) {
        if (m->pos >= m->cap) return EXR_ERROR_CORRUPT;
        m->buf[m->pos++] = (uint8_t)m->tmp;
        m->remaining_bits = (m->tmp == 0xFF) ? 7 : 8;
        m->tmp = 0;
    }
    return EXR_SUCCESS;
}

static inline exr_result jph_mel_enc_encode(JphMelEnc *m, int bit) {
    static const int mel_exp[13] = {0,0,0,1,1,1,2,2,2,3,3,4,5};
    exr_result rc;
    if (bit == 0) {
        ++m->run;
        if (m->run >= m->threshold) {
            rc = jph_mel_enc_emit_bit(m, 1);
            if (rc != EXR_SUCCESS) return rc;
            m->run = 0;
            m->k = (m->k < 12) ? m->k + 1 : 12;
            m->threshold = 1 << mel_exp[m->k];
        }
    } else {
        rc = jph_mel_enc_emit_bit(m, 0);
        if (rc != EXR_SUCCESS) return rc;
        int t = mel_exp[m->k];
        while (t > 0) {
            t--;
            rc = jph_mel_enc_emit_bit(m, (m->run >> t) & 1);
            if (rc != EXR_SUCCESS) return rc;
        }
        m->run = 0;
        m->k = (m->k > 0) ? m->k - 1 : 0;
        m->threshold = 1 << mel_exp[m->k];
    }
    return EXR_SUCCESS;
}

/* VLC encoder (backward-growing) */
typedef struct _View {
    uint32_t pos, cap;
    uint8_t *__counted_by(cap) buf;
    int used_bits; uint64_t tmp; int last_greater_than_8F;
} JphVlcEnc;

static inline JphVlcEnc jph_vlc_enc_make(uint8_t *__counted_by(cap) buf, uint32_t cap) {
    if (cap) buf[cap - 1u] = 0xff;
    return (JphVlcEnc){.cap = cap, .buf = buf, .pos = cap ? 1u : 0u, .used_bits = 4,
                       .tmp = 15, .last_greater_than_8F = 1};
}

static inline exr_result jph_vlc_enc_encode(JphVlcEnc *v, int cwd, int cwd_len) {
    if (cwd_len <= 0) return EXR_SUCCESS;
    v->tmp |= (uint64_t)(uint32_t)cwd << v->used_bits;
    v->used_bits += cwd_len;
    while (v->used_bits >= 8) {
        uint8_t b;
        if (v->pos >= v->cap) return EXR_ERROR_CORRUPT;
        if (v->last_greater_than_8F) {
            b = (uint8_t)(v->tmp & 0x7Fu);
            if (b != 0x7Fu) {
                b = (uint8_t)(v->tmp & 0xFFu);
                v->buf[v->cap - 1u - v->pos] = b;
                v->pos++;
                v->last_greater_than_8F = (b > 0x8Fu) ? 1 : 0;
                v->tmp >>= 8;
                v->used_bits -= 8;
            } else {
                v->buf[v->cap - 1u - v->pos] = b;
                v->pos++;
                v->last_greater_than_8F = 0;
                v->tmp >>= 7;
                v->used_bits -= 7;
            }
        } else {
            b = (uint8_t)(v->tmp & 0xFFu);
            v->buf[v->cap - 1u - v->pos] = b;
            v->pos++;
            v->last_greater_than_8F = (b > 0x8Fu) ? 1 : 0;
            v->tmp >>= 8;
            v->used_bits -= 8;
        }
    }
    return EXR_SUCCESS;
}

typedef enum {
    JPH_MEL_FINISH_ERROR,
    JPH_MEL_FINISH_DONE,
    JPH_MEL_FINISH_VLC_BYTE
} JphMelFinish;

static inline JphMelFinish jph_mel_finish(JphMelEnc *m, const JphVlcEnc *v) {
    exr_result rc;
    if (m->run > 0) {
        rc = jph_mel_enc_emit_bit(m, 1);
        if (rc != EXR_SUCCESS) return JPH_MEL_FINISH_ERROR;
    }
    m->tmp = m->tmp << m->remaining_bits;
    int mel_mask = (0xFF << m->remaining_bits) & 0xFF;
    int vlc_mask = 0xFF >> (8 - v->used_bits);
    if ((mel_mask | vlc_mask) == 0) return JPH_MEL_FINISH_DONE;
    if (m->pos >= m->cap) return JPH_MEL_FINISH_ERROR;
    int vtmp = (int)(v->tmp & 0xFFu);
    int fuse = m->tmp | vtmp;
    if (((((fuse ^ m->tmp) & mel_mask) | ((fuse ^ vtmp) & vlc_mask)) == 0)
        && (fuse != 0xFF) && v->pos > 1) {
        m->buf[m->pos++] = (uint8_t)fuse;
        return JPH_MEL_FINISH_DONE;
    }
    if (v->pos >= v->cap) return JPH_MEL_FINISH_ERROR;
    m->buf[m->pos++] = (uint8_t)m->tmp;
    return JPH_MEL_FINISH_VLC_BYTE;
}

static inline void jph_vlc_finish_byte(JphVlcEnc *v) {
    if (v->pos < v->cap) {
        v->buf[v->cap - 1u - v->pos] = (uint8_t)v->tmp;
        v->pos++;
    }
}

/* Assemble the terminated segments and return the cleanup pass length. */
size_t jph_write_cleanup_pass(uint8_t *__counted_by(cap) out, size_t cap,
    const JphMsEnc *ms, const JphMelEnc *mel, const JphVlcEnc *vlc);

#endif
