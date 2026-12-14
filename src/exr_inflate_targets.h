/*
 * TinyEXR - target declaration of the BMI2 inflate fast loop
 * (exr_inflate_fast.h, included by exr_deflate.c).
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TINYEXR_EXR_INFLATE_TARGETS_H_
#define TINYEXR_EXR_INFLATE_TARGETS_H_

/* Safe C rejects target on a checked definition; the definition inherits the
 * ISA from this declaration. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif

__attribute__((target("bmi2"))) static int
dfl_fast_bmi2(dfl_br *br, const uint8_t *src, size_t sn, const dfl_tables *t,
              uint8_t *dst, size_t out_end, size_t *outp);

#endif /* TINYEXR_EXR_INFLATE_TARGETS_H_ */
