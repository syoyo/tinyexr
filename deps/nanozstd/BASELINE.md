# Baseline: TinyEXR ZSTD path (Phase 0)

Recorded before `nanozstd` replaced anything, by building the current tree in
an isolated copy (hardlink copy of the working tree under `/tmp`, never the
shared `build/`).

- Commit: `583c573aab2d5b64bc9c80286b2499c28d1beba9`
- Working tree: dirty (74 changed/untracked entries, from concurrent work on
  other codecs); nothing in `src/`, `include/`, `test/`, `lean/` or the top
  `Makefile` was modified by this project.
- Toolchain: gcc, ASan + UBSan (`-fsanitize=address,undefined,float-cast-overflow`),
  vendored zstd 1.6.0, libdeflate for ZIP/PXR24.

Command (from the isolated copy):

```sh
make test-c
```

Result:

```
374 passed, 0 failed
streaming/hardening: 9672 passed, 0 failed
exit=0
```

ZSTD-specific cases in the v3 suite:

```
ok: roundtrip ZSTD (data/asakusa.exr, 1203098 bytes)
ok: roundtrip ZSTD-8ch (test/unit/regression/flaga.exr, 8887 bytes)
ok: tiled roundtrip (data/asakusa.exr, ZSTD, 1191090 bytes)
ok: corrupted zstd payload rejected
ok: stream deep deep scanline ZSTD
ok: zstd layouts
```

So the current implementation is green, and the fixtures
`test/unit/regression/zstd_openexr.exr` (OpenEXR 3.5 writer, compression 13,
37 chunks) and `test/unit/regression/zstd_legacy_id12.exr` (bare zstd frame,
compression 12) decode correctly before nanozstd exists.

The new codec is validated separately with `make test` in this directory
(differential against system libzstd 1.5.7) and `make test-exr` (OpenEXR
chunk container).
