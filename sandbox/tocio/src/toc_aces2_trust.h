/*
 * tocio - ACES2 blob allocation trust helper.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_ACES2_TRUST_H
#define TOCIO_ACES2_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

toc_aces2 *_Nullable a2_alloc_blob(const toc_allocator *_Nullable a);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_ACES2_TRUST_H */
