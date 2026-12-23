/*
 * TinyEXR texcomp - Safe C types for GCC/Clang <cpuid.h>.
 *
 * The header itself is unchanged; this redeclares the one helper texcomp
 * uses with the written counts of its out-parameters.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#include_next <cpuid.h>

#ifdef __SAFE_C__
#pragma clang safe_c types

int __get_cpuid_count(unsigned int leaf, unsigned int subleaf,
                      unsigned int *__counted_by(1) eax,
                      unsigned int *__counted_by(1) ebx,
                      unsigned int *__counted_by(1) ecx,
                      unsigned int *__counted_by(1) edx);
#endif
