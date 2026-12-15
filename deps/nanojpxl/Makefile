# nanojpxl - minimal lossless JPEG XL codec for OpenEXR.
#
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause

CC ?= cc
CLANG ?= clang
AR ?= ar
CFLAGS ?= -O2 -g -std=c11 -Wall -Wextra -Werror
SAN = -O1 -g -std=c11 -fsanitize=address,undefined -fno-sanitize-recover=all
FUZZ_SECONDS ?= 600

BUILD := build
LIB_SRCS := src/nanojpxl_bits.c src/nanojpxl_entropy.c src/nanojpxl_modular.c \
            src/nanojpxl_decode.c src/nanojpxl_encode.c src/nanojpxl_exr.c \
            src/nanojpxl_lossy.c src/nanojpxl_vardct.c src/nanojpxl_dct.c \
            src/nanojpxl_filter.c
LIB_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/%.o)
HEADERS := nanojpxl.h nanojpxl_exr.h src/nanojpxl_internal.h \
           src/nanojpxl_vardct.h src/nanojpxl_math.h src/nanojpxl_safec.h

all: $(BUILD)/libnanojpxl.a

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) -I. -Isrc -c $< -o $@

$(BUILD)/libnanojpxl.a: $(LIB_OBJS)
	$(AR) rcs $@ $^

# Round trips under ASan+UBSan; libjxl also decodes the encoder's output.
test: | $(BUILD)
	$(CC) $(SAN) -DNANOJPXL_WITH_LIBJXL -I. -Isrc test/test_nanojpxl.c $(LIB_SRCS) -ljxl -o $(BUILD)/test_nanojpxl
	./$(BUILD)/test_nanojpxl

test-exr: | $(BUILD)
	$(CC) $(SAN) -I. -Isrc test/test_exr.c $(LIB_SRCS) -o $(BUILD)/test_exr
	./$(BUILD)/test_exr

# Lossy (VarDCT) images against libjxl, within a tolerance. LOSSY_FILES adds
# 16-bit planes named name_WxH.raw, such as `make bench-corpus` writes.
test-lossy: | $(BUILD)
	$(CC) $(SAN) -I. -Isrc test/test_lossy.c $(LIB_SRCS) -ljxl -o $(BUILD)/test_lossy
	./$(BUILD)/test_lossy $(LOSSY_FILES)

# Inputs the fuzzers found, replayed through both fuzz targets under ASan and
# UBSan. Add a file to test/regression/ when a fuzzer finding is fixed.
REGRESS := $(wildcard test/regression/*)
test-regress: | $(BUILD)
	$(CC) $(SAN) -I. -Isrc -Itest test/test_regress.c $(LIB_SRCS) -o $(BUILD)/test_regress
	./$(BUILD)/test_regress $(REGRESS)

# Strict C11 syntax gate over the library sources.
c11-gate:
	@for f in $(LIB_SRCS); do \
	  echo "C11 $$f"; \
	  $(CC) -std=c11 -pedantic -Wall -Wextra -Werror -I. -Isrc -fsyntax-only $$f || exit 1; \
	done
	@echo "c11-gate: OK"

# The codec must not depend on libc or libm: compile freestanding and check
# that no external symbol is required.
freestanding-gate:
	@mkdir -p $(BUILD)/freestanding
	@for f in $(LIB_SRCS); do \
	  o=$(BUILD)/freestanding/$$(basename $$f .c).o; \
	  $(CC) -O2 -std=c11 -ffreestanding -fno-builtin -fno-stack-protector \
	    -fno-tree-loop-distribute-patterns -I. -Isrc -c $$f -o $$o || exit 1; \
	  if nm -u $$o | awk '{print $$NF}' | grep -vE '^(nanojpxl_|nj_|_GLOBAL_OFFSET_TABLE_)' | grep .; then \
	    echo "freestanding-gate: $$f needs external symbols"; exit 1; \
	  fi; \
	done
	@echo "freestanding-gate: OK"

fuzz: | $(BUILD)
	$(CLANG) $(SAN) -fsanitize=fuzzer -I. -Isrc test/fuzz_decode.c $(LIB_SRCS) -o $(BUILD)/fuzz_decode
	mkdir -p $(BUILD)/corpus
	./$(BUILD)/fuzz_decode -max_total_time=$(FUZZ_SECONDS) -max_len=65536 $(BUILD)/corpus

# The fast decoding paths against the generic loop alone, on mutated streams.
# Put .jxl files into build/diff-corpus to seed it.
fuzz-lossy: | $(BUILD)
	$(CLANG) $(SAN) -fsanitize=fuzzer -I. -Isrc test/fuzz_lossy.c $(LIB_SRCS) -o $(BUILD)/fuzz_lossy
	mkdir -p $(BUILD)/lossy-corpus
	./$(BUILD)/fuzz_lossy -max_total_time=$(FUZZ_SECONDS) -max_len=65536 $(BUILD)/lossy-corpus

fuzz-diff: | $(BUILD)
	mkdir -p $(BUILD)/ref $(BUILD)/diff-corpus
	for f in bits entropy modular decode; do \
	  $(CLANG) $(SAN) -fsanitize=fuzzer-no-link -DNJ_NO_FAST_PATHS -I. -Isrc \
	    -c src/nanojpxl_$$f.c -o $(BUILD)/ref/$$f.o || exit 1; done
	ld -r $(BUILD)/ref/*.o -o $(BUILD)/ref.o
	objcopy $(foreach t,gray16 float16 float32,\
	  --redefine-sym nanojpxl_decode_$(t)=ref_decode_$(t) \
	  --keep-global-symbol=ref_decode_$(t)) $(BUILD)/ref.o
	$(CLANG) $(SAN) -fsanitize=fuzzer -I. -Isrc test/fuzz_diff.c \
	  $(LIB_SRCS) $(BUILD)/ref.o -o $(BUILD)/fuzz_diff
	./$(BUILD)/fuzz_diff -max_total_time=$(FUZZ_SECONDS) -max_len=65536 $(BUILD)/diff-corpus

# Lean 4 model (standalone package, no Mathlib).
lean-check:
	cd lean && lake build

# Differential vectors: Lean decoder and encoder model vs libjxl and the C codec.
# A lossy chunk that TinyEXR wrote, when the parent tree is there.
LOSSY_FIXTURE := $(wildcard ../../test/unit/regression/jxl_lossy.exr)

lean-diff:
	cd lean && lake exe njcheck
	$(if $(LOSSY_FIXTURE),cd lean && lake exe njcheck --chunk ../$(LOSSY_FIXTURE))

$(BUILD)/gen_vectors: test/gen_vectors.c $(BUILD)/libnanojpxl.a | $(BUILD)
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libnanojpxl.a -ljxl -o $@

# Regenerate the Lean vector file from the C harness.
lean-vectors: $(BUILD)/gen_vectors
	./$(BUILD)/gen_vectors lean/NanoJpxl/Vectors.lean

# ---- benchmark against libjxl (and jxldec when JXLDEC_DIR points at its dist/)
BENCH_FLAGS ?= -O2 -g
BENCH_ARGS ?= -r 5
JXLDEC_DIR ?=
OPENEXR_IMAGES ?= $(HOME)/work/openexr-images
BENCH_EXR = $(wildcard $(addprefix $(OPENEXR_IMAGES)/ScanLines/,$(addsuffix .exr,Desk Blobbies Cannon MtTamWest PrismsLenses StillLife Tree))) \
  $(wildcard $(addprefix $(OPENEXR_IMAGES)/TestImages/,$(addsuffix .exr,AllHalfValues BrightRingsNanInf GrayRampsHorizontal WideColorGamut))) \
  ../../data/asakusa.exr
ROOT_LIB = ../../build/libtinyexr3.a

$(ROOT_LIB):
	$(MAKE) -C ../.. lib

$(BUILD)/bench-corpus/.stamp: bench/mkcorpus.c $(ROOT_LIB) | $(BUILD)
	mkdir -p $(BUILD)/bench-corpus
	$(CC) -O2 -I../../include $< $(ROOT_LIB) -lm -o $(BUILD)/mkcorpus
	./$(BUILD)/mkcorpus $(BUILD)/bench-corpus $(BENCH_EXR)
	@touch $@

bench-corpus: $(BUILD)/bench-corpus/.stamp

$(BUILD)/jxldec.o: $(JXLDEC_DIR)/jxl.c | $(BUILD)
	$(CC) -std=c11 $(BENCH_FLAGS) -w -c $< -o $@

$(BUILD)/bench: bench/bench.c $(LIB_SRCS) $(HEADERS) $(if $(JXLDEC_DIR),$(BUILD)/jxldec.o) FORCE | $(BUILD)
	$(CC) -std=c11 $(BENCH_FLAGS) -I. -Isrc $(if $(JXLDEC_DIR),-DBENCH_JXLDEC -isystem $(JXLDEC_DIR)) \
	  bench/bench.c $(LIB_SRCS) $(if $(JXLDEC_DIR),$(BUILD)/jxldec.o -lm) -ljxl -o $@

bench: $(BUILD)/bench $(BUILD)/bench-corpus/.stamp
	./$(BUILD)/bench $(BENCH_ARGS) $(BUILD)/bench-corpus/*.raw

FORCE:

# Strict Safe C (safe-c-project/safe-c): every library source is checked with
# -fsafe-c; other compilers see the annotations as empty (src/nanojpxl_safec.h).
SAFE_C_DIR ?= /mnt/data/local/safe-c-linux-x86_64
SAFECC ?= $(SAFE_C_DIR)/bin/safecc
SAFECLANG ?= $(SAFE_C_DIR)/bin/clang
SAFE_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/safec/%.o)
# The tests leave trailing fields of their tables to zero.
SAFE_TEST = $(SAFECLANG) -O1 -g -std=c11 -Wall -Wextra -Werror \
            -Wno-missing-field-initializers -I. -Isrc

safe-c-check:
	@for f in $(LIB_SRCS); do \
	  echo "SAFE-C $$f"; \
	  $(SAFECC) -std=c11 -Wall -Wextra -Werror -I. -Isrc -ferror-limit=0 \
	    -fsyntax-only $$f || exit 1; \
	done
	@echo "safe-c-check: OK"

# Compiling runs the ownership checks too, which -fsyntax-only does not.
$(BUILD)/safec/%.o: src/%.c $(HEADERS)
	@mkdir -p $(BUILD)/safec
	$(SAFECC) -std=c11 -Wall -Wextra -Werror -I. -Isrc -O2 -g -c $< -o $@

$(BUILD)/libnanojpxl-safec.a: $(SAFE_OBJS)
	$(AR) rcs $@ $^

safe-c-lib: $(BUILD)/libnanojpxl-safec.a

# The unit, EXR and lossy suites against the strict archive (a span violation
# traps).
safe-c-test: $(BUILD)/libnanojpxl-safec.a
	$(SAFE_TEST) -DNANOJPXL_WITH_LIBJXL test/test_nanojpxl.c \
	  $(BUILD)/libnanojpxl-safec.a -ljxl -o $(BUILD)/test_nanojpxl_safec
	./$(BUILD)/test_nanojpxl_safec
	$(SAFE_TEST) test/test_exr.c $(BUILD)/libnanojpxl-safec.a \
	  -o $(BUILD)/test_exr_safec
	./$(BUILD)/test_exr_safec
	$(SAFE_TEST) test/test_lossy.c $(BUILD)/libnanojpxl-safec.a -ljxl \
	  -o $(BUILD)/test_lossy_safec
	./$(BUILD)/test_lossy_safec $(LOSSY_FILES)

# The regression inputs against the strict objects built with UBSan, which
# found the EPF ring pointer below its buffer (lossy_epf_ring_bias.jxl). The
# Safe C toolchain has no sanitizer runtimes, so the system clang links.
SAFE_UBSAN_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/safec-ubsan/%.o)
$(BUILD)/safec-ubsan/%.o: src/%.c $(HEADERS)
	@mkdir -p $(BUILD)/safec-ubsan
	$(SAFECC) -std=c11 -Wall -Wextra -Werror -I. -Isrc -O1 -g \
	  -fsanitize=undefined -fno-sanitize-recover=all -c $< -o $@

safe-c-regress: $(SAFE_UBSAN_OBJS)
	$(CLANG) -O1 -g -std=c11 -fsanitize=undefined -fno-sanitize-recover=all \
	  -I. -Isrc -Itest test/test_regress.c $(SAFE_UBSAN_OBJS) \
	  -o $(BUILD)/test_regress_safec
	./$(BUILD)/test_regress_safec $(REGRESS)

clean:
	rm -rf $(BUILD)

.PHONY: all test test-exr test-lossy fuzz-lossy c11-gate freestanding-gate fuzz fuzz-diff lean-check lean-diff lean-vectors clean bench bench-corpus FORCE \
        safe-c-check safe-c-lib safe-c-test safe-c-regress test-regress
