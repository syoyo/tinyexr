/*
 * tocio - processor helper declarations whose legacy contracts (the file
 * reader hook's `char **` out parameter) Safe C cannot state. The bodies live in the
 * plain-C toc_platform.c. Included only by toc_processor.c.
 *
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef TOCIO_PROCESSOR_TRUST_H
#define TOCIO_PROCESSOR_TRUST_H

#include "../../../src/safec.h"

#if defined(__clang__)
#pragma clang assume_nonnull begin
#endif

toc_op_list *_Owned _Nullable new_list_raw(const toc_allocator *a);
void proc_list_free(toc_op_list *_Owned list);
toc_result proc_load_file(const toc_config *cfg, toc_op_list *list,
                          const char *__null_terminated src, int invert);
toc_result proc_invert_last(toc_op_list *list);

#if defined(__clang__)
#pragma clang assume_nonnull end
#endif

#endif /* TOCIO_PROCESSOR_TRUST_H */
