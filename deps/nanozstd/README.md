# nanozstd

A minimal, dependency-free C11 implementation of the Zstandard frame format,
written for the OpenEXR `ZSTD` codec (compression IDs 12 and 13).

- **Decoder**: standard zstd frames produced by `ZSTD_compress` /
  `ZSTD_compressCCtx` at any level, including raw/RLE/compressed blocks,
  raw/RLE/compressed/treeless literals, Huffman literals (1 and 4 streams),
  FSE sequence tables (predefined / RLE / custom / repeat), repeat offsets,
  multi-block frames, matches across block boundaries and the optional XXH64
  content checksum. Dictionaries and concatenated frames are rejected with an
  explicit unsupported error.
- **Encoder**: valid zstd frames using a greedy one-hash-table LZ77 parser with
  repeat offsets, Huffman (1- or 4-stream), raw or RLE literals and the
  predefined FSE sequence tables. It works in 16 KB blocks with matches across
  them; the context is about 64 KB and `nanozstd_compress` puts it on the stack.
  Output is accepted by upstream libzstd (tested) and therefore by OpenEXR.
- **No allocation, no libc**: every codec call works on caller-provided output
  and workspace, so the library is usable from the freestanding TinyEXR build
  (`make freestanding-gate` checks that no external symbol is needed).
- **OpenEXR container**: `nanozstd_exr` implements the OpenEXR 3.5
  compression-13 wire container (24-byte `zstd-exr` prefix, format 1/2,
  16/32-bit segment split, optional per-row delta).

The frame codec is an independent implementation written from RFC 8878. The
OpenEXR container layout follows `src/lib/OpenEXRCore/internal_zstd.c` from
OpenEXR 3.5; no source code is copied from either project.

## In TinyEXR

`make lib EXR_ZSTD=nanozstd` (and every other target) builds
`tinyexr_nanozstd.c` in place of the vendored libzstd; freestanding builds with
`EXR_FREESTANDING_ZSTD=1` can use it too. Either library reads the other's
files. nanozstd writes files a few percent larger and saves them somewhat
faster than libzstd level 3; it decompresses more slowly. Whole files with
`EXR_COMPRESSION_ZSTD` (HALF images):

| Image | libzstd bytes | nanozstd bytes | save: libzstd / nanozstd | load: libzstd / nanozstd |
|---|---|---|---|---|
| asakusa | 1,203,098 | 1,237,369 | 25 / 20 ms | 10 / 12 ms |
| Desk | 2,544,412 | 2,649,734 | 47 / 39 ms | 17 / 23 ms |
| Cannon | 1,584,562 | 1,684,190 | 34 / 27 ms | 13 / 16 ms |
| MtTamWest | 3,789,794 | 4,022,836 | 64 / 50 ms | 20 / 29 ms |
| StillLife | 4,227,492 | 4,362,285 | 92 / 73 ms | 32 / 40 ms |
| PrismsLenses | 4,765,485 | 4,873,923 | 94 / 57 ms | 32 / 33 ms |

Times are the best of 25, single thread, on a loaded 16-core x86-64. On the zstd
inputs alone (33 MB of captured scanline blocks) nanozstd compresses at about
170 MB/s and libzstd at 110 MB/s; it decompresses at about 275 MB/s against
375 MB/s. The decoder reaches that by decoding up to 16 KB of Huffman literals
into its context before running the sequences; larger blocks decode them one
stream at a time and are slower.

## Build and test

```sh
make                 # libnanozstd.a
make c11-gate        # strict C11 syntax check
make freestanding-gate # no libc/libm symbols in the codec
make test            # decoder/encoder differential vs upstream libzstd (ASan, UBSan)
make test-exr        # OpenEXR container differential (ASan, UBSan)
make fuzz            # libFuzzer: decoder vs strict libzstd (FUZZ_SECONDS)
make fuzz-roundtrip  # libFuzzer: encoder frames read back by both
make lean-check      # Lean 4 model (standalone package, no Mathlib)
make lean-diff       # Lean decoder model vs vectors from libzstd / the C encoder
make safe-c-check    # strict Safe C (-fsafe-c) over the library sources
make safe-c-test     # test and test-exr against the strict build (SAFE_C_DIR)
```

The library is written in the checked subset of
Safe C (safe-c-project/safe-c): buffers are counted spans
and every access is bounds-checked when built with `safecc`. Other compilers
see the annotations as empty (`src/nanozstd_safec.h`), so the code stays plain
C11 with the same output and speed.

`make test` uses the system `libzstd` as the interoperability oracle: every
libzstd frame at levels 1..19 must decode identically, and every frame this
encoder produces must be accepted by libzstd and by this decoder. `make
test-exr` decodes each container chunk with an independent reader written
from the OpenEXR layout description.

See `BASELINE.md` for the pre-existing TinyEXR ZSTD baseline this work was
validated against.

## Status / boundaries

| Area | State |
| --- | --- |
| zstd decoder | full frame profile used by OpenEXR, differential-tested |
| zstd encoder | greedy LZ77 with repeat offsets in 16 KB blocks, predefined FSE sequence tables, one level |
| Huffman literal encoder | 1- and 4-stream, direct or FSE-coded weights, codes limited to 11 bits; used only when smaller than raw |
| dictionaries | unsupported (rejected) |
| concatenated / skippable frames | unsupported (rejected) |
| Lean model | executable frame decoder checked on 160 differential vectors; bitstream, container-delta, byte-plane split and raw-block inverses proved; see `lean/README.md` |

## License

BSD-3-Clause. See `LICENSE`.
