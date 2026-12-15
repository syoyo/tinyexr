# nanozstd - minimal Zstandard frame codec for OpenEXR.
#
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause

CC ?= cc
AR ?= ar
CFLAGS ?= -O2 -g -std=c11 -Wall -Wextra -Werror
LDFLAGS ?=

BUILD := build
LIB_SRCS := src/nanozstd_decode.c src/nanozstd_encode.c src/nanozstd_exr.c
LIB_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/%.o)
HEADERS := nanozstd.h nanozstd_exr.h src/nanozstd_internal.h

all: $(BUILD)/libnanozstd.a

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) -I. -Isrc -c $< -o $@

$(BUILD)/libnanozstd.a: $(LIB_OBJS)
	$(AR) rcs $@ $^

# The tests are built with ASan and UBSan.
SAN = -O1 -g -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
      -fno-sanitize-recover=all

test: | $(BUILD)
	$(CC) $(SAN) -I. -Isrc test/test_nanozstd.c $(LIB_SRCS) -lzstd -o $(BUILD)/test_nanozstd
	./$(BUILD)/test_nanozstd
	$(CC) $(SAN) -I. -Isrc test/test_tables.c src/nanozstd_encode.c -o $(BUILD)/test_tables
	./$(BUILD)/test_tables
	$(CC) $(SAN) -I. -Isrc test/test_etables.c src/nanozstd_decode.c -o $(BUILD)/test_etables
	./$(BUILD)/test_etables

test-exr: | $(BUILD)
	$(CC) $(SAN) -I. -Isrc test/test_exr.c $(LIB_SRCS) -lzstd -o $(BUILD)/test_exr
	./$(BUILD)/test_exr

# libFuzzer with ASan and UBSan (needs clang and libzstd).
CLANG ?= clang
FUZZ_SECONDS ?= 60
FUZZ_SAN = -O1 -g -std=c11 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all

fuzz: | $(BUILD)
	$(CC) $(CFLAGS) test/fuzz_seeds.c -lzstd -o $(BUILD)/fuzz_seeds
	$(CLANG) -O2 -g -w -DHUF_DISABLE_FAST_DECODE=1 -DHUF_FORCE_DECOMPRESS_X1 -fsanitize=address \
	  -c ../zstd/tinyexr_zstd.c -o $(BUILD)/reference_zstd.o
	$(CLANG) $(FUZZ_SAN) -I. -Isrc -I../zstd test/fuzz_decode.c $(LIB_SRCS) $(BUILD)/reference_zstd.o -o $(BUILD)/fuzz_decode
	mkdir -p $(BUILD)/decode-corpus
	./$(BUILD)/fuzz_seeds $(BUILD)/decode-corpus
	./$(BUILD)/fuzz_decode -max_total_time=$(FUZZ_SECONDS) -max_len=20000 -artifact_prefix=$(BUILD)/ $(BUILD)/decode-corpus

fuzz-roundtrip: | $(BUILD)
	$(CLANG) $(FUZZ_SAN) -I. -Isrc test/fuzz_roundtrip.c $(LIB_SRCS) -lzstd -o $(BUILD)/fuzz_roundtrip
	mkdir -p $(BUILD)/roundtrip-corpus
	./$(BUILD)/fuzz_roundtrip -max_total_time=$(FUZZ_SECONDS) -max_len=70000 -artifact_prefix=$(BUILD)/ $(BUILD)/roundtrip-corpus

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
	    -I. -Isrc -c $$f -o $$o || exit 1; \
	  if nm -u $$o | awk '{print $$NF}' | grep -vE '^(nanozstd_|nz_)' | grep .; then \
	    echo "freestanding-gate: $$f needs external symbols"; exit 1; \
	  fi; \
	done
	@echo "freestanding-gate: OK"

# Strict Safe C (safe-c-project/safe-c): every library source is checked with
# -fsafe-c; other compilers see the annotations as empty (src/nanozstd_safec.h).
SAFE_C_DIR ?= /mnt/data/local/safe-c-linux-x86_64
SAFECC ?= $(SAFE_C_DIR)/bin/safecc
SAFECLANG ?= $(SAFE_C_DIR)/bin/clang
SAFE_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/safec/%.o)

safe-c-check:
	@for f in $(LIB_SRCS); do \
	  echo "SAFE-C $$f"; \
	  $(SAFECC) -std=c11 -Wall -Wextra -Werror -I. -Isrc -ferror-limit=0 \
	    -fsyntax-only $$f || exit 1; \
	done
	@echo "safe-c-check: OK"

$(BUILD)/safec/%.o: src/%.c $(HEADERS) src/nanozstd_safec.h
	@mkdir -p $(BUILD)/safec
	$(SAFECC) -std=c11 -Wall -Wextra -Werror -I. -Isrc -O2 -g -c $< -o $@

$(BUILD)/libnanozstd-safec.a: $(SAFE_OBJS)
	$(AR) rcs $@ $^

safe-c-lib: $(BUILD)/libnanozstd-safec.a

# The unit and EXR suites against the strict archive (a span violation traps).
safe-c-test: $(BUILD)/libnanozstd-safec.a
	$(SAFECLANG) -O1 -g -std=c11 -Wall -Wextra -Werror -I. -Isrc \
	  test/test_nanozstd.c $(BUILD)/libnanozstd-safec.a -lzstd -o $(BUILD)/test_nanozstd_safec
	./$(BUILD)/test_nanozstd_safec
	$(SAFECLANG) -O1 -g -std=c11 -Wall -Wextra -Werror -I. -Isrc \
	  test/test_exr.c $(BUILD)/libnanozstd-safec.a -lzstd -o $(BUILD)/test_exr_safec
	./$(BUILD)/test_exr_safec

# Lean 4 model of the decoder (standalone package, no Mathlib).
lean-check:
	cd lean && lake build

# Differential vectors: Lean decoder model vs libzstd / C encoder frames.
lean-diff:
	cd lean && lake exe nzcheck

$(BUILD)/gen_vectors: test/gen_vectors.c $(BUILD)/libnanozstd.a | $(BUILD)
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libnanozstd.a -lzstd -o $@

# Regenerate the Lean vector file from the C harness.
lean-vectors: $(BUILD)/gen_vectors
	./$(BUILD)/gen_vectors lean/NanoZstd/Vectors.lean

clean:
	rm -rf $(BUILD)

.PHONY: all test test-exr fuzz fuzz-roundtrip c11-gate freestanding-gate lean-check lean-diff lean-vectors clean \
        safe-c-check safe-c-lib safe-c-test
