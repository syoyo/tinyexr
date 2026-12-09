# Fuzz targets

The fuzz harnesses are built from the root Makefile:

```
make fuzz            # clang/libFuzzer v3 reader target (build/fuzz_v3)
make fuzz-threads    # threaded variant
make fuzz-libdeflate # in-tree DEFLATE backend
make fuzz-jph        # HTJ2K target (build/fuzz_jph)
make fuzz-corpus     # replay test/unit/regression/* under ASan+UBSan+LSan
```

`corpus_jph/` is the HTJ2K seed corpus; `gen_bad_corpus.py` generates the
malformed-EXR corpus used by `make test-c` and the corpus replay.
