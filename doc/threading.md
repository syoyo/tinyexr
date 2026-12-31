# Threading and ownership contracts

TinyEXR is single-threaded by default and has no hidden global state beyond the
process-wide switches listed below. This document summarizes the concurrency
and lifetime rules of the public API in `include/exr.h`.

## Object lifetimes and concurrency

- **Images, parts, headers, attributes** are plain data structures. The load,
  save, reader and writer calls that take them do not retain them unless
  documented; returned allocations belong to the caller and are released with
  `exr_image_free`, `exr_part_free`, `exr_reader_close`, `exr_writer_destroy`.
- **`exr_context`** is a reusable scratch owner. It must outlive any reader or
  writer using it and it is **not thread-safe**: do not use one context from
  two threads at the same time. Independent contexts may be used concurrently.
- **`exr_reader` / `exr_writer`** are single-owner objects. A reader/writer must
  not be used concurrently by multiple threads. Separate readers/writers are
  independent.
- **Streaming (`exr_reader_open_source`)**: the data-source callbacks run on the
  calling thread. With `exr_reader_read_part` and multithreading enabled,
  parallel whole-part decoding batches are privately buffered; the source must
  support random access and keep its bytes immutable for the reader's lifetime.
- **`exr_part_to_rgba_float` / `exr_part_yc_to_rgba_float`** read the part and
  allocate into `out`; no shared state is mutated.

## Allocators

Every allocation goes through the `exr_allocator` passed to the operation (or
the default `malloc`/`free` when `NULL`). When the library is built with
`EXR_USE_THREADS` and `exr_set_num_threads(n > 1)` is active, **allocator
callbacks may run concurrently** from worker threads; a custom allocator must
be thread-safe in that configuration. A single operation's allocations are
released through the same allocator.

On failure, owned outputs are left empty (NULL / zeroed) and no allocation
escapes; see `make test-oom` which injects allocation failures at every point.

## Process-global settings

These are shared across all contexts and are not synchronized internally;
configure them before starting worker threads / concurrent operations:

- `exr_set_num_threads(n)` / `exr_get_num_threads()`: worker count for
  per-block parallel encode/decode (no-op unless built with `EXR_USE_THREADS`).
  Worker threads are started on first use and reused. Setting 1 (or 0) avoids
  parallel work; the current call thread always participates.
- `exr_zlib_set_backend()`: chooses in-tree vs libdeflate for ZIP/ZIPS/PXR24
  when both were compiled in. A concurrent change may take effect between
  chunks of the same image.
- Runtime SIMD dispatch (`exr_simd_*`) is initialized once (thread-safe
  one-time init) and then read-only.
- `exr_simd_force()` / `exr_cpu_caps_force()` are benchmark/test-only and
  mutate the dispatch tables without locking; do not call them concurrently
  with codec work.
