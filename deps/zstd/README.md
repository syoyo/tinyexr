TinyEXR-private Zstandard subset
================================

`tinyexr_zstd.c` is generated from the upstream zstd source tree at
`/home/syoyo/work/zstd` using `build/single_file_libs/combine.py`, with only
the modules needed for one-shot compression and decompression.

TinyEXR selects the BSD license option offered by upstream zstd. The copied
license text is in `LICENSE`; GPL is not selected.

The generated source namespaces upstream global symbols with `tinyexr_zstd_`
to avoid collisions when an application links TinyEXR and libzstd together.

`tinyexr_huf_decompress_amd64.S` is upstream's `lib/decompress/huf_decompress_amd64.S`
from the same tree, with `lib/common/portability_macros.h` inlined and its two
loop symbols renamed with the `tinyexr_zstd_` prefix (which `tinyexr_zstd.c`
maps them to). zstd calls these loops only on CPUs with BMI2. The Makefile
assembles the file and builds `tinyexr_zstd.c` with `-DTINYEXR_ZSTD_ASM` for the
library object on x86-64 (GCC/Clang, not MinGW); `ZSTD_ASM=0` turns this off.
Every other build of `tinyexr_zstd.c` uses the C loops, because without
`TINYEXR_ZSTD_ASM` it defines `ZSTD_DISABLE_ASM`.
