/*
 * TinyEXR - inflate fast loop, included by exr_deflate.c once per instruction
 * set (DFL_FAST_FN names the copy). Derived from libdeflate's decompressor
 * loop (Eric Biggers, MIT license; see NOTICE).
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* Decode while at least DFL_FAST_IN input and DFL_FAST_OUT output bytes
 * remain (the caller checks this before the call). Returns 1 at the end of
 * the block, 0 when the margins run out (finish with the exact loop), -1 on
 * corrupt input. The state is written back in every case but -1. */
static int DFL_FAST_FN(dfl_br *br, const uint8_t *__counted_by(sn) src,
                       size_t sn, const dfl_tables *t,
                       uint8_t *__counted_by(out_end) dst, size_t out_end,
                       size_t *outp) {
    const uint32_t litmask = (1u << DFL_LITLEN_TABLEBITS) - 1;
    const uint32_t distmask = (1u << DFL_DIST_TABLEBITS) - 1;
    uint64_t bits = br->bits, saved;
    uint32_t cnt = br->cnt, e;
    size_t pos = br->pos, op = *outp, length, dist;
    int ret = 0;

    /* Fast loop. The next literal/length entry is looked up from bits already
     * in the buffer, so the refill overlaps the table load. At the top of an
     * iteration e is that entry and at least 22 bits are valid. */
/* In this loop only the low byte of cnt is meaningful (libdeflate's trick):
 * whole entries are subtracted, and every count used fits in 6 bits, which is
 * all an x86 shift reads. */
#define DFL_REFILL()                                                           \
    do {                                                                       \
        bits |= dfl_load64(src, sn, pos) << (cnt & 63);                        \
        pos += 7 - ((cnt >> 3) & 7);                                           \
        cnt |= 56;                                                             \
    } while (0)
#define DFL_CONSUME(x)                                                         \
    do {                                                                       \
        bits >>= ((x) & 63);                                                   \
        cnt -= (x);                                                            \
    } while (0)
#define DFL_EXTRA(x) \
    ((size_t)((saved & ((UINT64_C(1) << ((x) & 63)) - 1)) >> (((x) >> 8) & 0xF)))
#define DFL_SUB(table, x) \
    (table)[(((x) >> 16) & 0x7FFF) + \
            (uint32_t)(bits & ((1u << (((x) >> 8) & 0xF)) - 1))]
    DFL_REFILL();
    e = t->litlen[bits & litmask];
    while (sn - pos >= DFL_FAST_IN && out_end - op >= DFL_FAST_OUT) {
        uint32_t de;
        if (e & DE_LITERAL) {
            uint8_t lit = (uint8_t)(e >> 16);
            DFL_CONSUME(e);
            e = t->litlen[bits & litmask];
            DFL_REFILL();
            dst[op++] = lit;
            if (e & DE_LITERAL) {
                lit = (uint8_t)(e >> 16);
                DFL_CONSUME(e);
                e = t->litlen[bits & litmask];
                dst[op++] = lit;
                if (e & DE_LITERAL) {
                    lit = (uint8_t)(e >> 16);
                    DFL_CONSUME(e);
                    e = t->litlen[bits & litmask];
                    dst[op++] = lit;
                    continue;
                }
            }
        } else {
            DFL_REFILL();
        }
        /* e is not a literal; at least 34 bits are valid. */
        if (DFL_UNLIKELY(e & DE_EXC)) {
            if (!(e & DE_SUB)) goto leave;
            DFL_CONSUME(e);
            e = DFL_SUB(t->litlen, e);
            if (e & DE_LITERAL) {
                DFL_CONSUME(e);
                dst[op++] = (uint8_t)(e >> 16);
                DFL_REFILL();
                e = t->litlen[bits & litmask];
                continue;
            }
            if (e & DE_EXC) goto leave;
        }
        saved = bits;
        DFL_CONSUME(e);
        length = (e >> 16) + DFL_EXTRA(e);
        de = t->dist[bits & distmask];
        DFL_REFILL();
        if (DFL_UNLIKELY(de & DE_EXC)) {
            if (!(de & DE_SUB)) return -1;
            DFL_CONSUME(de);
            de = DFL_SUB(t->dist, de);
            if (de & DE_EXC) return -1;
        }
        saved = bits;
        DFL_CONSUME(de);
        dist = (de >> 16) + DFL_EXTRA(de);
        if (DFL_UNLIKELY(dist > op)) return -1;
        e = t->litlen[bits & litmask]; /* at least 28 bits remain */
        if (DFL_LIKELY(dist >= 8)) {
            /* Whole words, up to 7 bytes past the match: DFL_FAST_OUT covers
             * them, and later output overwrites them. */
            size_t s = op - dist, k = 0;
            do {
                memcpy(dst + op + k, dst + s + k, 8);
                k += 8;
            } while (k < length);
        } else if (dist == 1) {
            uint64_t v = UINT64_C(0x0101010101010101) * dst[op - 1];
            size_t k = 0;
            do {
                memcpy(dst + op + k, &v, 8);
                k += 8;
            } while (k < length);
        } else {
            size_t s = op - dist, k;
            for (k = 0; k < length; ++k) dst[op + k] = dst[s + k];
        }
        op += length;
    }

    /* Margins used up: e was looked up but nothing of it consumed. */
    goto out;
leave: /* e is a literal/length entry that is neither */
    if (!(e & DE_EOB)) return -1;
    bits >>= (e & 63);
    cnt -= e;
    ret = 1;
out:
#undef DFL_REFILL
#undef DFL_CONSUME
#undef DFL_EXTRA
#undef DFL_SUB
    br->bits = bits;
    br->cnt = cnt & 0xFF;
    br->pos = pos;
    *outp = op;
    return ret;
}
