# HTJ2K UINT decode returns zeros with an explicit NLT type 0 marker

OpenEXR reads a 16 × 16 lossless HTJ2K image successfully, but returns zero
for every sample in its UINT channel when the codestream explicitly disables
non-linearity with `Tnlt = 0`. The control file was written by OpenEXR. Both
fixtures carry the same compressed tile data and expect every `id` sample to
be `0x12345678`.

## Status and request

The root cause is in OpenJPH and is already fixed upstream by
[aous72/OpenJPH#421](https://github.com/aous72/OpenJPH/pull/421)
("Fix lines left unconverted for NLT type 0 and unsigned type 3", merged
2026-11-14 as
[`97a9579a`](https://github.com/aous72/OpenJPH/commit/97a9579aed2052c0c6372b3c1b9328d18e04ff9e)).
No OpenJPH release contains it yet: 0.33.0 does not. OpenEXR `main` at
[`f995eb39`](https://github.com/AcademySoftwareFoundation/openexr/commit/f995eb39a84f5b57dd2e817733a78620fc26eb94)
bundles OpenJPH 0.33.0 and still lacks the fix.

This is therefore not a new OpenJPH bug report. The request to OpenEXR is:

1. Move the bundled OpenJPH, and the minimum required external version, to
   the first OpenJPH release that includes #421.
2. Consider adding the two fixtures below as a regression test, so that
   HTJ2K files with an explicit type 0 NLT marker keep decoding correctly.

A search of OpenEXR issues and pull requests on 2026-12-08 found no existing
report of this problem.

## Reproduce

Run from `issues/openexr/` with an HTJ2K-capable OpenEXR development build on
the `pkg-config` search path. The program reads the samples directly through
`Imf::InputFile` and a UINT framebuffer slice.

```sh
c++ -std=c++14 fixtures/repro_htj2k_uint_nlt0.cpp \
  $(pkg-config --cflags --libs OpenEXR) -o /tmp/repro_htj2k_uint_nlt0
/tmp/repro_htj2k_uint_nlt0 fixtures/htj2k_uint_control.exr fixtures/htj2k_uint_nlt0.exr
```

The program exited with status 1 and printed this output.

```text
fixtures/htj2k_uint_control.exr first=0x12345678 matches=256/256 zeros=0
fixtures/htj2k_uint_nlt0.exr first=0x00000000 matches=0/256 zeros=256
```

Both files should report `matches=256/256 zeros=0` and the program should
exit 0. Reproduced on Linux x86-64 with OpenEXR 4.0.0-dev at
[`43e49312`](https://github.com/AcademySoftwareFoundation/openexr/commit/43e49312e621619cb1a7150475f2a799a384c8df)
and its bundled OpenJPH 0.32.0. The run was not repeated with OpenJPH 0.33.0,
but its `tile::pull()` has the same missing branch for type 0.

## What differs between the fixtures

The 566-byte control has one scanline chunk and no NLT marker. The 574-byte
variant changes `Rsiz` from `0x4000` to `0xc200`, inserts
`ff 76 00 06 00 00 1f 00` immediately before the first SOT marker, and
increases the EXR chunk's packed size by eight bytes. That NLT segment
describes component 0, unsigned 32-bit precision, and transform type 0.
An additional run with only the `Rsiz` change returned all 256 correct
samples. ITU-T T.801 section A.3.10 and Table A.44 define type 0 as explicitly
disabling the non-linear transform. [ITU-T T.801](https://www.itu.int/epublications/publication/itu-t-t-801-v3-2023-08-information-technology-jpeg-2000-image-coding-system-extensions)

The reader also supports `--write-control FILE` to make the control from
scratch with OpenEXR. The reproducer and fixtures require no TinyEXR code.

## Decode path

OpenJPH's `param_nlt::get_nlt_rec()` returns an enabled type 0 record.
Since OpenJPH #356, `tile::pull()` picks the sample converter by NLT type:
the plain converter runs only when the record pointer is null, and the other
branches cover types 2, 3, and 4. An explicit type 0 matches no branch, so
the destination line is never written. OpenJPH #421 fixes this by clearing
the record for type 0, which sends it through the plain converter.
[NLT record lookup](https://github.com/AcademySoftwareFoundation/openexr/blob/43e49312e621619cb1a7150475f2a799a384c8df/external/OpenJPH/src/core/codestream/ojph_params.cpp#L2721)
[Reversible sample conversion](https://github.com/AcademySoftwareFoundation/openexr/blob/43e49312e621619cb1a7150475f2a799a384c8df/external/OpenJPH/src/core/codestream/ojph_tile.cpp#L474)
[Upstream fix](https://github.com/aous72/OpenJPH/pull/421)
