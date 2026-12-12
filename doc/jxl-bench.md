<!--
  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-->

# JPEG XL benchmark

> **Placeholder numbers, not settled.** They were taken on a heavily loaded
> machine (load average 14–20) and will be replaced by a run on an idle one.
> Instructions per pixel hardly depend on the load; MP/s and cycles do.

Lossless 16-bit grayscale JPEG XL, as TinyEXR's optional `JXL` compression uses
it. [`deps/nanojpxl`](../deps/nanojpxl/README.md), TinyEXR's small C codec, is
compared with [libjxl](https://github.com/libjxl/libjxl) 0.11.1 (C++) and the
[jxldec](https://github.com/kjk/jxldec) decoder (C, revision `664a760`).

> **Setup and method**
> - **CPU:** AMD Ryzen Threadripper 1950X (Zen 1), one thread.
> - **Build:** nanojpxl and jxldec with `gcc -O2` (15.2.0); libjxl as
>   installed by the system.
> - **Images:** 12 planes (17.4 MB, 8.7 MP) cut from OpenEXR test images and
>   `data/asakusa.exr`; HALF samples as 16-bit integers.
> - **I/O:** in memory. Thread CPU time, best of 3, decoders interleaved,
>   decoded pixels verified.

## Decode

![JPEG XL decode throughput](perf-jxl-decode.svg)

"Own files" are written by nanojpxl; `eN` are libjxl files at effort N.

| files | nanojpxl MP/s | libjxl MP/s | jxldec MP/s | nanojpxl ins/px | libjxl ins/px | jxldec ins/px |
|---|--:|--:|--:|--:|--:|--:|
| own | 45.2 | 33.4 | 33.3 | 104 | 146 | 177 |
| effort 3 | 13.5 | 11.5 | 12.4 | 403 | 525 | 477 |
| effort 4 | 11.7 | 9.2 | 10.1 | 407 | 585 | 523 |
| effort 7 | 8.0 | 7.6 | 9.7 | 618 | 670 | 472 |

jxldec is ahead on effort 7, whose large trees nanojpxl walks sample by sample.

## Encode and size

![JPEG XL encode throughput](perf-jxl-encode.svg)

| encoder | MP/s | ins/px | bytes | ratio |
|---|--:|--:|--:|--:|
| nanojpxl | 22.0 | 240 | 5,624,548 | 3.10 |
| libjxl effort 3 | 9.5 | 610 | 5,546,477 | 3.14 |
| libjxl effort 4 | 3.1 | 1727 | 5,419,870 | 3.21 |
| libjxl effort 7 | 0.85 | 5523 | 4,970,656 | 3.50 |

libjxl effort 1 is left out: in 0.11.1 it can overflow the heap on
incompressible 16-bit images about 256 pixels wide or narrower.

## Reproducing

```sh
make -C deps/nanojpxl bench BENCH_ARGS="-r 9"   # libjxl must be installed
# with jxldec: add JXLDEC_DIR=/path/to/jxldec/dist
```

`OPENEXR_IMAGES` names a checkout of the OpenEXR test images (default
`~/work/openexr-images`). `deps/nanojpxl/bench/ab.sh` compares two builds on a
busy machine. The charts come from `jxl_charts()` in
[`gen_perf_charts.py`](gen_perf_charts.py); update its values with the tables.
