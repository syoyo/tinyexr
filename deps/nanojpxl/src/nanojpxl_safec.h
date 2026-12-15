/*
 * nanojpxl - Safe C annotations.
 *
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The Safe C compiler (-fsafe-c) checks these and includes its <safec.h>
 * itself; every other compiler gets them empty, so nanojpxl stays plain C11
 * with no dependency.
 */

#ifndef NANOJPXL_SAFEC_H_
#define NANOJPXL_SAFEC_H_

#if !defined(__SAFE_C__)
#ifndef __counted_by
#define __counted_by(n)
#endif
#ifndef __sized_by
#define __sized_by(n)
#endif
#ifndef __counted_by_or_null
#define __counted_by_or_null(n)
#endif
#ifndef __bidi_indexable
#define __bidi_indexable
#endif
#ifndef __single
#define __single
#endif
#ifndef __unsafe_forge_bidi_indexable
#define __unsafe_forge_bidi_indexable(T, p, n) ((void)(n), (T)(p))
#endif
#ifndef __unsafe_forge_single
#define __unsafe_forge_single(T, p) ((T)(p))
#endif
#ifndef __unsafe
#define __unsafe
#endif
#ifndef _View
#define _View
#endif
#ifndef _Unchecked
#define _Unchecked
#endif
#endif /* !__SAFE_C__ */

/* May be null. Only Safe C spells it out: stock Clang's -pedantic calls
 * _Nullable an extension. */
#if defined(__SAFE_C__)
#define NJ_NULLABLE _Nullable
#else
#define NJ_NULLABLE
#endif

#endif /* NANOJPXL_SAFEC_H_ */
