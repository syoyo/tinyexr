/*
 * TinyEXR texcomp - Safe C contracts for functions declared in the legacy
 * texcomp.h: the same functions, re-declared so strict files call them
 * without __unsafe wrappers. Annotations match the definitions exactly.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TINYEXR_TEXCOMP_CONTRACTS_H_
#define TINYEXR_TEXCOMP_CONTRACTS_H_

#include "texcomp.h"

#ifdef __SAFE_C__
#pragma clang safe_c types
#endif

/* Option initializers: no ownership is taken or returned. */
void tc_astc_options_init(tc_astc_options *opt);
void tc_bc7_options_init(tc_bc7_options *opt);
void tc_bc1_options_init(tc_bc1_options *opt);
void tc_etc2_options_init(tc_etc2_options *opt);

#endif /* TINYEXR_TEXCOMP_CONTRACTS_H_ */
