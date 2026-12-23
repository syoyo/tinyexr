/*
 * TinyEXR texcomp - ARM NEON load/store helpers (plain C).
 *
 * Safe C 0.5.25 gives arm_neon.h intrinsics no ownership contract, so the
 * few pointer-taking load/store wrappers live here, outside the strict
 * ratchet, like the other *_platform.c primitives.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdint.h>

typedef int tc_neon_platform_anchor;

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#include <string.h>

int32x4_t tc_sc_ld_s32x4(const int32_t *p) {
    int32x4_t v;
    memcpy(&v, p, 16);
    return v;
}
void tc_sc_st_u32x4(uint32_t *p, uint32x4_t v) {
    memcpy(p, &v, 16);
}
uint64x2_t tc_sc_ld_u64x2(const uint64_t *p) {
    uint64x2_t v;
    memcpy(&v, p, 16);
    return v;
}
uint8x8_t tc_sc_ld_u8x8(const uint8_t *p) {
    uint8x8_t v;
    memcpy(&v, p, 8);
    return v;
}
uint16x8_t tc_sc_vshrq_n_u16_6(uint16x8_t v) {
    return vshrq_n_u16(v, 6);
}
#endif
