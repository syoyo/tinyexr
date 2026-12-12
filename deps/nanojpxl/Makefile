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
            src/nanojpxl_decode.c src/nanojpxl_encode.c src/nanojpxl_exr.c
LIB_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/%.o)
HEADERS := nanojpxl.h nanojpxl_exr.h src/nanojpxl_internal.h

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

# Lean 4 model (standalone package, no Mathlib).
lean-check:
	cd lean && lake build

# Differential vectors: Lean decoder and encoder model vs libjxl and the C codec.
lean-diff:
	cd lean && lake exe njcheck

$(BUILD)/gen_vectors: test/gen_vectors.c $(BUILD)/libnanojpxl.a | $(BUILD)
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libnanojpxl.a -ljxl -o $@

# Regenerate the Lean vector file from the C harness.
lean-vectors: $(BUILD)/gen_vectors
	./$(BUILD)/gen_vectors lean/NanoJpxl/Vectors.lean

clean:
	rm -rf $(BUILD)

.PHONY: all test test-exr c11-gate freestanding-gate fuzz lean-check lean-diff lean-vectors clean
